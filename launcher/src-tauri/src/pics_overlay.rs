use crate::config::write_atomic_json;
use crate::logger::AppLogger;
use crate::sc_overlay::OverlayProgressEvent;
use chrono::Local;
use image::codecs::jpeg::JpegEncoder;
use image::imageops::FilterType;
use reqwest::{Client, StatusCode};
use rusqlite::{Connection, OpenFlags};
use serde::{Deserialize, Serialize};
use std::collections::{HashMap, HashSet};
use std::fs::{self, File};
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicBool, AtomicUsize, Ordering};
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};
use tauri::{AppHandle, Emitter};
use tokio::sync::Semaphore;
use walkdir::WalkDir;
use zip::write::SimpleFileOptions;
use zip::{CompressionMethod, ZipArchive, ZipWriter};

const CDN_BASE: &str = "https://cdn.233.momobako.com/ygoimg";
const MAX_CONCURRENCY: usize = 8;
const MAX_WIDTH: u32 = 400;
const JPEG_QUALITY: u8 = 85;
const INITIAL_QPS: f64 = 12.0;
const MIN_QPS: f64 = 3.0;

#[derive(Debug, Clone, Serialize)]
pub struct PicsOverlayStatus {
    pub lang: String,
    pub ypk_exists: bool,
    pub pic_count: usize,
    pub updated_at: Option<String>,
}

#[derive(Debug, Clone, Serialize)]
pub struct PicsSyncReport {
    pub lang: String,
    pub scope: String,
    pub requested: usize,
    pub downloaded: usize,
    pub failed: usize,
    pub not_found: usize,
    pub cancelled: bool,
    pub total_in_ypk: usize,
}

#[derive(Debug, Default, Serialize, Deserialize)]
struct PicsStateFile {
    #[serde(default)]
    sigs: HashMap<String, String>,
    #[serde(default)]
    updated_at: Option<String>,
}

struct RateLimiterInner {
    interval: Duration,
    base_interval: Duration,
    max_interval: Duration,
    next_slot: Instant,
    cooldown_until: Instant,
    consec_ok: u32,
}

struct AdaptiveRateLimiter {
    inner: Mutex<RateLimiterInner>,
}

impl AdaptiveRateLimiter {
    fn new(initial_qps: f64, min_qps: f64) -> Self {
        let now = Instant::now();
        let base_interval = Duration::from_secs_f64(1.0 / initial_qps.max(0.5));
        let max_interval = Duration::from_secs_f64(1.0 / min_qps.max(0.2));
        Self {
            inner: Mutex::new(RateLimiterInner {
                interval: base_interval,
                base_interval,
                max_interval,
                next_slot: now,
                cooldown_until: now,
                consec_ok: 0,
            }),
        }
    }

    fn current_qps(&self) -> f64 {
        let Ok(g) = self.inner.lock() else {
            return INITIAL_QPS;
        };
        1.0 / g.interval.as_secs_f64().max(0.001)
    }

    async fn wait(&self, cancel: &AtomicBool) -> bool {
        loop {
            if cancel.load(Ordering::Relaxed) {
                return false;
            }
            let sleep_for = {
                let Ok(mut g) = self.inner.lock() else {
                    return true;
                };
                let now = Instant::now();
                if now < g.cooldown_until {
                    Some(g.cooldown_until - now)
                } else if now < g.next_slot {
                    Some(g.next_slot - now)
                } else {
                    g.next_slot = now + g.interval;
                    None
                }
            };
            match sleep_for {
                None => return true,
                Some(d) => tokio::time::sleep(d.min(Duration::from_millis(200))).await,
            }
        }
    }

    fn on_success(&self) {
        if let Ok(mut g) = self.inner.lock() {
            g.consec_ok += 1;
            if g.consec_ok >= 12 && g.interval > g.base_interval {
                let next = g.interval.mul_f64(0.85);
                g.interval = next.max(g.base_interval);
                g.consec_ok = 0;
            }
        }
    }

    fn on_throttle(&self, severe: bool) {
        if let Ok(mut g) = self.inner.lock() {
            let now = Instant::now();
            if now < g.cooldown_until {
                return;
            }
            g.consec_ok = 0;
            let mult = if severe { 1.35 } else { 1.15 };
            g.interval = g.interval.mul_f64(mult).min(g.max_interval);
            let cool = if severe {
                Duration::from_secs(2)
            } else {
                Duration::from_millis(900)
            };
            g.cooldown_until = now + cool;
        }
    }
}

fn lang_dir_and_ypk(overlays_dir: &Path, lang: &str) -> Result<(PathBuf, PathBuf, Vec<&'static str>), String> {
    match lang {
        "jp" => {
            let d = overlays_dir.join("pics_jp");
            Ok((d.clone(), d.join("jp_pics.ypk"), vec!["jp"]))
        }
        "sc" => {
            let d = overlays_dir.join("pics_sc");
            Ok((d.clone(), d.join("sc_pics.ypk"), vec!["sc", "ygopro"]))
        }
        other => Err(format!("不支持的卡图语言: {other}")),
    }
}

pub fn parse_cdn_metadata(text: &str) -> HashMap<u32, String> {
    let mut map = HashMap::new();
    for raw_line in text.lines() {
        let line = raw_line.trim();
        let Some((fname, rest)) = line.split_once(':') else {
            continue;
        };
        let fname_lower = fname.trim().to_ascii_lowercase();
        let Some(stem) = fname_lower.strip_suffix(".webp") else {
            continue;
        };
        let Ok(cid) = stem.parse::<u32>() else {
            continue;
        };
        let parts: Vec<&str> = rest.split(',').map(str::trim).collect();
        let sig = if parts.len() >= 3 && !parts[2].is_empty() {
            parts[2]
        } else {
            rest.trim()
        };
        map.insert(cid, sig.to_string());
    }
    map
}

pub fn collect_deck_ydk_ids(deck_dir: &Path) -> HashSet<u32> {
    let mut ids = HashSet::new();
    if !deck_dir.is_dir() {
        return ids;
    }
    for entry in WalkDir::new(deck_dir).into_iter().flatten() {
        if !entry.file_type().is_file() {
            continue;
        }
        let is_ydk = entry
            .path()
            .extension()
            .and_then(|e| e.to_str())
            .map(|e| e.eq_ignore_ascii_case("ydk"))
            .unwrap_or(false);
        if !is_ydk {
            continue;
        }
        if let Ok(raw) = fs::read_to_string(entry.path()) {
            for line in raw.lines() {
                let s = line.trim().trim_start_matches('\u{feff}');
                if let Ok(id) = s.parse::<u32>() {
                    if id > 0 {
                        ids.insert(id);
                    }
                }
            }
        }
    }
    ids
}

fn collect_cdb_ids(cdb_path: &Path) -> HashSet<u32> {
    let mut ids = HashSet::new();
    let Ok(conn) = Connection::open_with_flags(cdb_path, OpenFlags::SQLITE_OPEN_READ_ONLY) else {
        return ids;
    };
    if let Ok(mut stmt) = conn.prepare("SELECT id FROM datas WHERE id > 0") {
        if let Ok(rows) = stmt.query_map([], |r| r.get::<_, i64>(0)) {
            for id in rows.flatten() {
                if id > 0 {
                    ids.insert(id as u32);
                }
            }
        }
    }
    ids
}

fn collect_existing_ypk_ids(ypk_path: &Path) -> HashSet<u32> {
    let mut existing = HashSet::new();
    let Ok(file) = File::open(ypk_path) else {
        return existing;
    };
    let Ok(mut zf) = ZipArchive::new(file) else {
        return existing;
    };
    for i in 0..zf.len() {
        if let Ok(entry) = zf.by_index(i) {
            let name = entry.name().to_ascii_lowercase();
            if let Some(rest) = name.strip_prefix("pics/") {
                if let Some(stem) = rest.strip_suffix(".jpg") {
                    if let Ok(id) = stem.parse::<u32>() {
                        existing.insert(id);
                    }
                }
            }
        }
    }
    existing
}

fn collect_existing_cache_ids(cache_dir: &Path) -> HashSet<u32> {
    let mut existing = HashSet::new();
    let Ok(entries) = fs::read_dir(cache_dir) else {
        return existing;
    };
    for entry in entries.flatten() {
        let p = entry.path();
        if !p.is_file() {
            continue;
        }
        let Some(fname) = p.file_name().and_then(|n| n.to_str()) else {
            continue;
        };
        let lower = fname.to_ascii_lowercase();
        if let Some(stem) = lower.strip_suffix(".jpg") {
            if let Ok(id) = stem.parse::<u32>() {
                if id > 0 {
                    existing.insert(id);
                }
            }
        }
    }
    existing
}

fn should_skip_existing_pic(
    cid: u32,
    existing_ids: &HashSet<u32>,
    saved_sig: Option<&str>,
    sig_key: &str,
) -> (bool, bool) {
    if !existing_ids.contains(&cid) {
        return (false, false);
    }
    if saved_sig == Some(sig_key) {
        return (true, false);
    }
    if cid < 100_000_000 && saved_sig.map(|s| s.ends_with(":direct")).unwrap_or(true) {
        return (true, true);
    }
    (false, false)
}

fn load_pics_state(path: &Path) -> PicsStateFile {
    fs::read_to_string(path)
        .ok()
        .and_then(|s| serde_json::from_str(&s).ok())
        .unwrap_or_default()
}

pub fn get_pics_overlay_status(overlays_dir: &Path, lang: &str) -> PicsOverlayStatus {
    let Ok((dir, ypk, _)) = lang_dir_and_ypk(overlays_dir, lang) else {
        return PicsOverlayStatus {
            lang: lang.to_string(),
            ypk_exists: false,
            pic_count: 0,
            updated_at: None,
        };
    };
    let state = load_pics_state(&dir.join("_state.json"));
    let count = if ypk.is_file() {
        collect_existing_ypk_ids(&ypk).len()
    } else {
        0
    };
    PicsOverlayStatus {
        lang: lang.to_string(),
        ypk_exists: ypk.is_file(),
        pic_count: count,
        updated_at: state.updated_at,
    }
}

fn decode_resize_encode_jpg(webp_bytes: &[u8]) -> Result<Vec<u8>, String> {
    let img = image::load_from_memory(webp_bytes).map_err(|e| format!("解码卡图失败: {e}"))?;
    let resized = if img.width() > MAX_WIDTH {
        let new_h = ((img.height() as f64) * (MAX_WIDTH as f64 / img.width() as f64))
            .round()
            .max(1.0) as u32;
        img.resize_exact(MAX_WIDTH, new_h, FilterType::Lanczos3)
    } else {
        img
    };
    let rgb = resized.to_rgb8();
    let mut out = Vec::new();
    let mut encoder = JpegEncoder::new_with_quality(&mut out, JPEG_QUALITY);
    encoder
        .encode_image(&rgb)
        .map_err(|e| format!("编码 JPEG 失败: {e}"))?;
    Ok(out)
}

pub fn merge_cache_into_ypk(cache_dir: &Path, ypk_path: &Path) -> Result<usize, String> {
    let mut cached: Vec<(String, PathBuf)> = Vec::new();
    if cache_dir.is_dir() {
        for entry in fs::read_dir(cache_dir).into_iter().flatten().flatten() {
            let p = entry.path();
            if !p.is_file() {
                continue;
            }
            let Some(fname) = p.file_name().and_then(|n| n.to_str()) else {
                continue;
            };
            let lower = fname.to_ascii_lowercase();
            if let Some(stem) = lower.strip_suffix(".jpg") {
                if stem.parse::<u32>().is_ok() {
                    cached.push((format!("pics/{lower}"), p));
                }
            }
        }
    }

    if cached.is_empty() {
        return Ok(if ypk_path.is_file() {
            collect_existing_ypk_ids(ypk_path).len()
        } else {
            0
        });
    }

    if let Some(parent) = ypk_path.parent() {
        fs::create_dir_all(parent).map_err(|e| format!("创建卡图目录失败: {e}"))?;
    }
    let tmp_ypk = ypk_path.with_extension("ypk.tmp");
    let new_names: HashSet<String> = cached.iter().map(|(n, _)| n.clone()).collect();

    let out_file = File::create(&tmp_ypk).map_err(|e| format!("创建临时 ypk 失败: {e}"))?;
    let mut writer = ZipWriter::new(out_file);
    let stored_opts = SimpleFileOptions::default().compression_method(CompressionMethod::Stored);

    let mut total_count = 0usize;
    if ypk_path.is_file() {
        if let Ok(old_file) = File::open(ypk_path) {
            if let Ok(mut old_zip) = ZipArchive::new(old_file) {
                for i in 0..old_zip.len() {
                    let Ok(entry) = old_zip.by_index(i) else {
                        continue;
                    };
                    if entry.is_dir() || new_names.contains(entry.name()) {
                        continue;
                    }
                    if writer.raw_copy_file(entry).is_ok() {
                        total_count += 1;
                    }
                }
            }
        }
    }

    for (entry_name, src_path) in &cached {
        let data = fs::read(src_path).map_err(|e| format!("读取缓存卡图失败: {e}"))?;
        writer
            .start_file(entry_name, stored_opts)
            .map_err(|e| format!("写入 ypk 条目失败: {e}"))?;
        std::io::Write::write_all(&mut writer, &data)
            .map_err(|e| format!("写入 ypk 数据失败: {e}"))?;
        total_count += 1;
    }

    writer
        .finish()
        .map_err(|e| format!("封装 ypk 失败: {e}"))?;

    #[cfg(windows)]
    {
        if ypk_path.exists() {
            let _ = fs::remove_file(ypk_path);
        }
    }
    fs::rename(&tmp_ypk, ypk_path).map_err(|e| format!("提交卡图包失败: {e}"))?;

    for (_, src_path) in cached {
        let _ = fs::remove_file(src_path);
    }
    Ok(total_count)
}

fn emit_pics(
    app: Option<&AppHandle>,
    stage: &str,
    message: impl Into<String>,
    current: usize,
    total: usize,
    qps: f64,
) {
    if let Some(handle) = app {
        let _ = handle.emit(
            "overlay-progress",
            OverlayProgressEvent {
                kind: "pics".to_string(),
                stage: stage.to_string(),
                message: message.into(),
                current,
                total,
                qps,
            },
        );
    }
}

#[allow(clippy::too_many_arguments)]
pub async fn sync_pics_overlay(
    lang: &str,
    scope: &str,
    official_snapshot: &Path,
    prerelease_snapshot: Option<&Path>,
    userdata_dir: &Path,
    overlays_dir: &Path,
    cancel_flag: Arc<AtomicBool>,
    app: Option<&AppHandle>,
    logger: &AppLogger,
) -> Result<PicsSyncReport, String> {
    let (lang_dir, ypk_path, sources) = lang_dir_and_ypk(overlays_dir, lang)?;
    let cache_dir = lang_dir.join("_cache");
    let state_path = lang_dir.join("_state.json");
    fs::create_dir_all(&cache_dir).map_err(|e| format!("创建卡图缓存目录失败: {e}"))?;

    cancel_flag.store(false, Ordering::Relaxed);
    emit_pics(app, "metadata", "正在获取卡图索引与本地卡池…", 0, 0, 0.0);

    let mut target_ids = collect_deck_ydk_ids(&userdata_dir.join("deck"));
    if scope == "all" {
        target_ids.extend(collect_cdb_ids(&official_snapshot.join("cards.cdb")));
        if let Some(pre) = prerelease_snapshot {
            for entry in fs::read_dir(pre).into_iter().flatten().flatten() {
                let p = entry.path();
                if p.extension()
                    .and_then(|e| e.to_str())
                    .map(|e| e.eq_ignore_ascii_case("cdb"))
                    .unwrap_or(false)
                {
                    target_ids.extend(collect_cdb_ids(&p));
                }
            }
        }
    }

    if target_ids.is_empty() {
        return Err(if scope == "decks" {
            "userdata/deck/ 中未找到任何卡密，请先导入或创建卡组。".to_string()
        } else {
            "未找到可用的 cards.cdb 卡池。".to_string()
        });
    }

    let client = Client::builder()
        .connect_timeout(Duration::from_secs(10))
        .read_timeout(Duration::from_secs(20))
        .user_agent("Mozilla/5.0 YGOPro-HTmod-Launcher/0.2")
        .build()
        .map_err(|e| format!("初始化 HTTP 客户端失败: {e}"))?;

    let mut meta_by_source: Vec<(&'static str, HashMap<u32, String>)> = Vec::new();
    for src in &sources {
        let url = format!("{CDN_BASE}/{src}/metadata");
        if let Ok(resp) = client.get(&url).send().await {
            if resp.status().is_success() {
                if let Ok(text) = resp.text().await {
                    let parsed = parse_cdn_metadata(&text);
                    logger.info(format!("卡图索引 {src}: {} 条", parsed.len()));
                    meta_by_source.push((*src, parsed));
                }
            }
        }
    }

    let all_meta_ok = meta_by_source.len() == sources.len();
    let existing_in_ypk = collect_existing_ypk_ids(&ypk_path);
    let existing_in_cache = collect_existing_cache_ids(&cache_dir);
    let mut existing_ids = existing_in_ypk.clone();
    existing_ids.extend(&existing_in_cache);
    let mut state = load_pics_state(&state_path);
    let mut state_dirty = false;
    let mut skipped_uptodate = 0usize;
    let mut skipped_no_art = 0usize;

    let mut jobs: Vec<(u32, String, String)> = Vec::new();
    for cid in &target_ids {
        let mut chosen_sig: Option<(String, String)> = None;
        for (src, meta) in &meta_by_source {
            if let Some(sig) = meta.get(cid) {
                chosen_sig = Some(((*src).to_string(), format!("{src}:{sig}")));
                break;
            }
        }
        let (preferred_src, sig_key) = match chosen_sig {
            Some(pair) => pair,
            None => {
                if existing_ids.contains(cid) || all_meta_ok {
                    skipped_no_art += 1;
                    continue;
                }
                (sources[0].to_string(), format!("{}:{cid}:direct", sources[0]))
            }
        };
        let key_str = cid.to_string();
        let saved_sig = state.sigs.get(&key_str).map(String::as_str);
        let (skip, backfill) = should_skip_existing_pic(*cid, &existing_ids, saved_sig, &sig_key);
        if skip {
            if backfill {
                state.sigs.insert(key_str, sig_key);
                state_dirty = true;
            }
            skipped_uptodate += 1;
            continue;
        }
        jobs.push((*cid, preferred_src, sig_key));
    }
    jobs.sort_by_key(|(cid, _, _)| *cid);

    if state_dirty {
        state.updated_at = Some(Local::now().to_rfc3339());
        let _ = write_atomic_json(&state_path, &state);
    }

    let total_jobs = jobs.len();
    logger.info(format!(
        "卡图扫描完成 ({lang}/{scope}): 目标 {}，已跳过 {skipped_uptodate}（含缓存 {}），索引无图 {skipped_no_art}，待下载 {total_jobs}",
        target_ids.len(),
        existing_in_cache.len()
    ));

    if total_jobs == 0 {
        let total_in_ypk = if !existing_in_cache.is_empty() {
            let cache_clone = cache_dir.clone();
            let ypk_clone = ypk_path.clone();
            tokio::task::spawn_blocking(move || merge_cache_into_ypk(&cache_clone, &ypk_clone))
                .await
                .map_err(|e| format!("打包线程异常: {e}"))??
        } else {
            existing_in_ypk.len()
        };
        emit_pics(
            app,
            "done",
            format!("{lang} 高清卡图已是最新（已跳过 {skipped_uptodate} 张，包内共 {total_in_ypk} 张）"),
            1,
            1,
            0.0,
        );
        return Ok(PicsSyncReport {
            lang: lang.to_string(),
            scope: scope.to_string(),
            requested: 0,
            downloaded: 0,
            failed: 0,
            not_found: skipped_no_art,
            cancelled: false,
            total_in_ypk,
        });
    }

    emit_pics(
        app,
        "downloading",
        if skipped_uptodate > 0 {
            format!("已跳过 {skipped_uptodate} 张，正在续传剩余 {total_jobs} 张…")
        } else {
            format!("正在同步高清卡图 (0/{total_jobs})…")
        },
        0,
        total_jobs,
        INITIAL_QPS,
    );

    let limiter = Arc::new(AdaptiveRateLimiter::new(INITIAL_QPS, MIN_QPS));
    let sem = Arc::new(Semaphore::new(MAX_CONCURRENCY));
    let done_count = Arc::new(AtomicUsize::new(0));
    let ok_count = Arc::new(AtomicUsize::new(0));
    let fail_count = Arc::new(AtomicUsize::new(0));
    let nf_count = Arc::new(AtomicUsize::new(0));
    let new_sigs: Arc<Mutex<Vec<(String, String)>>> = Arc::new(Mutex::new(Vec::new()));
    let last_emit = Arc::new(Mutex::new(Instant::now()));

    let mut handles = Vec::with_capacity(total_jobs);
    for (cid, preferred_src, sig_key) in jobs {
        let permit_sem = Arc::clone(&sem);
        let client_c = client.clone();
        let limiter_c = Arc::clone(&limiter);
        let cancel_c = Arc::clone(&cancel_flag);
        let cache_c = cache_dir.clone();
        let done_c = Arc::clone(&done_count);
        let ok_c = Arc::clone(&ok_count);
        let fail_c = Arc::clone(&fail_count);
        let nf_c = Arc::clone(&nf_count);
        let sigs_c = Arc::clone(&new_sigs);
        let emit_c = Arc::clone(&last_emit);
        let app_opt = app.cloned();
        let sources_vec: Vec<&'static str> = {
            let mut v = vec![];
            for s in &sources {
                if *s == preferred_src {
                    v.insert(0, *s);
                } else {
                    v.push(*s);
                }
            }
            v
        };

        handles.push(tokio::spawn(async move {
            let Ok(_permit) = permit_sem.acquire_owned().await else {
                return;
            };
            if cancel_c.load(Ordering::Relaxed) {
                return;
            }

            let mut outcome = "404";
            for src in sources_vec {
                let url = format!("{CDN_BASE}/{src}/{cid}.webp");
                let mut got_404 = false;
                for _attempt in 0..3 {
                    if !limiter_c.wait(&cancel_c).await {
                        return;
                    }
                    match client_c.get(&url).send().await {
                        Ok(resp) => {
                            let status = resp.status();
                            if status == StatusCode::NOT_FOUND {
                                got_404 = true;
                                break;
                            }
                            if status == StatusCode::TOO_MANY_REQUESTS
                                || status == StatusCode::FORBIDDEN
                                || status.is_server_error()
                            {
                                outcome = "err";
                                limiter_c.on_throttle(
                                    status == StatusCode::TOO_MANY_REQUESTS
                                        || status == StatusCode::FORBIDDEN,
                                );
                                continue;
                            }
                            if !status.is_success() {
                                outcome = "err";
                                continue;
                            }
                            let Ok(bytes) = resp.bytes().await else {
                                outcome = "err";
                                limiter_c.on_throttle(false);
                                continue;
                            };
                            let raw = bytes.to_vec();
                            let jpg_res = tokio::task::spawn_blocking(move || decode_resize_encode_jpg(&raw)).await;
                            match jpg_res {
                                Ok(Ok(jpg)) => {
                                    let out_path = cache_c.join(format!("{cid}.jpg"));
                                    if fs::write(&out_path, &jpg).is_ok() {
                                        limiter_c.on_success();
                                        outcome = "ok";
                                        break;
                                    }
                                    outcome = "err";
                                }
                                _ => {
                                    outcome = "err";
                                }
                            }
                        }
                        Err(_) => {
                            outcome = "err";
                            limiter_c.on_throttle(false);
                        }
                    }
                }
                if outcome == "ok" {
                    break;
                }
                if !got_404 {
                    continue;
                }
            }

            match outcome {
                "ok" => {
                    ok_c.fetch_add(1, Ordering::Relaxed);
                    if let Ok(mut g) = sigs_c.lock() {
                        g.push((cid.to_string(), sig_key));
                    }
                }
                "404" => {
                    nf_c.fetch_add(1, Ordering::Relaxed);
                }
                _ => {
                    fail_c.fetch_add(1, Ordering::Relaxed);
                }
            }

            let done = done_c.fetch_add(1, Ordering::Relaxed) + 1;
            let should_emit = if done == total_jobs {
                true
            } else if let Ok(mut ts) = emit_c.try_lock() {
                if ts.elapsed() >= Duration::from_millis(150) {
                    *ts = Instant::now();
                    true
                } else {
                    false
                }
            } else {
                false
            };
            if should_emit {
                let ok_now = ok_c.load(Ordering::Relaxed);
                let prefix = if skipped_uptodate > 0 {
                    format!("已跳过 {skipped_uptodate} 张 · ")
                } else {
                    String::new()
                };
                emit_pics(
                    app_opt.as_ref(),
                    "downloading",
                    format!("{prefix}正在同步高清卡图 ({done}/{total_jobs}，成功 {ok_now})…"),
                    done,
                    total_jobs,
                    limiter_c.current_qps(),
                );
            }
        }));
    }

    for h in handles {
        let _ = h.await;
    }

    let cancelled = cancel_flag.load(Ordering::Relaxed);
    let downloaded = ok_count.load(Ordering::Relaxed);
    let failed = fail_count.load(Ordering::Relaxed);
    let not_found = nf_count.load(Ordering::Relaxed) + skipped_no_art;

    emit_pics(app, "packing", "正在封装卡图至 .ypk 覆写包…", total_jobs, total_jobs, 0.0);
    let cache_clone = cache_dir.clone();
    let ypk_clone = ypk_path.clone();
    let total_in_ypk = tokio::task::spawn_blocking(move || merge_cache_into_ypk(&cache_clone, &ypk_clone))
        .await
        .map_err(|e| format!("打包线程异常: {e}"))??;

    if let Ok(mut g) = new_sigs.lock() {
        for (k, v) in g.drain(..) {
            state.sigs.insert(k, v);
        }
    }
    state.updated_at = Some(Local::now().to_rfc3339());
    let _ = write_atomic_json(&state_path, &state);

    let msg = if cancelled {
        format!("已取消卡图同步，已保存本次下载的 {downloaded} 张（累计已跳过 {skipped_uptodate} 张，包内共 {total_in_ypk} 张）")
    } else {
        format!("卡图同步完成：新增/更新 {downloaded} 张，已跳过 {skipped_uptodate} 张，无图/缺失 {not_found} 张，失败 {failed} 张（包内共 {total_in_ypk} 张）")
    };
    logger.info(&msg);
    emit_pics(app, "done", msg, total_jobs, total_jobs, 0.0);

    Ok(PicsSyncReport {
        lang: lang.to_string(),
        scope: scope.to_string(),
        requested: total_jobs,
        downloaded,
        failed,
        not_found,
        cancelled,
        total_in_ypk,
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn parse_cdn_metadata_lines() {
        let sample = "\
89631139.webp: 12345, 2026-01-01, abcdef123
46986414.webp: 6789, 2026-01-02, xyz999
readme.txt: 100
bad.webp: 10
";
        let meta = parse_cdn_metadata(sample);
        assert_eq!(meta.len(), 2);
        assert_eq!(meta.get(&89631139).map(String::as_str), Some("abcdef123"));
        assert_eq!(meta.get(&46986414).map(String::as_str), Some("xyz999"));
    }

    #[test]
    fn collect_ydk_ids_reads_subdirectories() {
        let base = std::env::temp_dir().join(format!("htmod_ydk_test_{}", std::process::id()));
        let _ = fs::remove_dir_all(&base);
        fs::create_dir_all(base.join("meta")).unwrap();
        fs::write(
            base.join("meta").join("be.ydk"),
            "#created by HTmod\n#main\n89631139\n89631139\n!side\n46986414\n",
        )
        .unwrap();
        let ids = collect_deck_ydk_ids(&base);
        assert_eq!(ids.len(), 2);
        assert!(ids.contains(&89631139));
        assert!(ids.contains(&46986414));
        let _ = fs::remove_dir_all(&base);
    }

    #[test]
    fn merge_cache_into_ypk_atomic_keeps_old_and_overwrites_new() {
        let base = std::env::temp_dir().join(format!("htmod_ypk_test_{}", std::process::id()));
        let _ = fs::remove_dir_all(&base);
        let cache = base.join("_cache");
        let ypk = base.join("jp_pics.ypk");
        fs::create_dir_all(&cache).unwrap();

        fs::write(cache.join("111.jpg"), b"img111").unwrap();
        assert_eq!(merge_cache_into_ypk(&cache, &ypk).unwrap(), 1);
        assert!(!cache.join("111.jpg").exists());

        fs::write(cache.join("222.jpg"), b"img222").unwrap();
        assert_eq!(merge_cache_into_ypk(&cache, &ypk).unwrap(), 2);
        let ids = collect_existing_ypk_ids(&ypk);
        assert!(ids.contains(&111) && ids.contains(&222));

        let _ = fs::remove_dir_all(&base);
    }

    #[test]
    fn collect_cache_ids_and_backfill_skip_logic() {
        let base = std::env::temp_dir().join(format!("htmod_cache_test_{}", std::process::id()));
        let _ = fs::remove_dir_all(&base);
        fs::create_dir_all(&base).unwrap();
        fs::write(base.join("89631139.jpg"), b"ok").unwrap();
        fs::write(base.join("not_a_card.jpg"), b"skip").unwrap();
        fs::write(base.join("46986414.txt"), b"skip").unwrap();
        let ids = collect_existing_cache_ids(&base);
        assert_eq!(ids.len(), 1);
        assert!(ids.contains(&89631139));
        let _ = fs::remove_dir_all(&base);

        let mut existing = HashSet::new();
        existing.insert(89631139);
        existing.insert(100000001);
        // 8-digit card missing state -> skip & backfill
        assert_eq!(
            should_skip_existing_pic(89631139, &existing, None, "sc:abc"),
            (true, true)
        );
        // 8-digit card with stale :direct sig -> skip & backfill
        assert_eq!(
            should_skip_existing_pic(89631139, &existing, Some("sc:89631139:direct"), "sc:abc"),
            (true, true)
        );
        // 8-digit card with matching sig -> skip without rewrite
        assert_eq!(
            should_skip_existing_pic(89631139, &existing, Some("sc:abc"), "sc:abc"),
            (true, false)
        );
        // 8-digit card with different real sig -> re-download
        assert_eq!(
            should_skip_existing_pic(89631139, &existing, Some("sc:old"), "sc:new"),
            (false, false)
        );
        // 9-digit pre-release card missing state -> still verify/upgrade
        assert_eq!(
            should_skip_existing_pic(100000001, &existing, None, "sc:pre"),
            (false, false)
        );
        // Card not in existing -> download
        assert_eq!(
            should_skip_existing_pic(12345678, &existing, None, "sc:new"),
            (false, false)
        );
    }
}
