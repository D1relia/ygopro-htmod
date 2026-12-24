use crate::config::write_atomic_json;
use crate::logger::AppLogger;
use chrono::Local;
use futures_util::StreamExt;
use quick_xml::events::Event;
use quick_xml::Reader;
use reqwest::header::{RANGE, CONTENT_LENGTH};
use reqwest::{Client, StatusCode};
use serde::{Deserialize, Serialize};
use sha2::{Digest, Sha256};
use std::collections::{BTreeMap, HashMap, HashSet};
use std::fs::{self, File, OpenOptions};
use std::io::{self, Read, Write};
use std::path::{Component, Path, PathBuf};
use std::sync::atomic::{AtomicUsize, Ordering};
use std::sync::Mutex;
use std::time::{Duration, Instant};
use tar::{Archive, EntryType};
use tauri::{AppHandle, Emitter};
use zstd::stream::read::Decoder as ZstdDecoder;

const APPS_JSON_URLS: &[&str] = &[
    "https://sapi.moecube.com:444/apps.json",
    "https://api.moecube.com/apps.json",
    "https://cdn02.moecube.com:444/apps.json",
];
const RELEASE_UPDATE_BASE: &str = "https://sapi.moecube.com:444/release/update";

const OFFICIAL_WHITELIST_FILES: &[&str] = &["cards.cdb", "lflist.conf", "strings.conf"];
const OFFICIAL_WHITELIST_DIRS: &[&str] = &[
    "pics/",
    "script/",
    "sound/",
    "textures/",
    "fonts/",
    "pack/",
    "single/",
    "expansions/",
];
const BLOCKED_EXTENSIONS: &[&str] = &[
    ".exe", ".dll", ".so", ".dylib", ".bat", ".cmd", ".sh", ".ps1", ".command", ".app",
];
const BLOCKED_FILENAMES: &[&str] = &[
    "system.conf",
    "system_user.conf",
    "load-once.conf",
    "bot.conf",
    "ygopro.exe",
    "bot.exe",
];

#[derive(Debug, Clone, Serialize, Deserialize, Default)]
pub struct ActiveResourcesPointer {
    pub official_version: Option<String>,
    pub official_snapshot: Option<String>,
    pub prerelease_version: Option<String>,
    pub prerelease_snapshot: Option<String>,
    pub previous_official_snapshot: Option<String>,
    pub previous_prerelease_snapshot: Option<String>,
    pub updated_at: Option<String>,
}

#[derive(Debug, Clone, Serialize)]
pub struct UpdateCheckResult {
    pub official_local: Option<String>,
    pub official_remote: String,
    pub official_needs_update: bool,
    pub prerelease_local: Option<String>,
    pub prerelease_remote: Option<String>,
    pub prerelease_needs_update: bool,
}

#[derive(Debug, Clone, Serialize)]
pub struct SyncProgressEvent {
    pub stage: String,
    pub message: String,
    pub current: usize,
    pub total: usize,
    pub bytes_downloaded: u64,
    pub bytes_total: u64,
    pub speed_bps: u64,
    pub mirror: String,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct ChecksumEntry {
    pub sha256: String,
    pub rel_path: String,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct MetalinkFile {
    pub name: String,
    pub size: u64,
    pub sha256: String,
    pub urls: Vec<String>,
}

#[derive(Debug, Deserialize)]
struct AppEntry {
    id: String,
    version: Option<AppVersions>,
}

#[derive(Debug, Deserialize)]
struct AppVersions {
    win32: Option<String>,
    darwin: Option<String>,
    linux: Option<String>,
}

pub fn load_active_resources(resources_dir: &Path) -> ActiveResourcesPointer {
    let path = resources_dir.join("active.json");
    let Ok(raw) = fs::read_to_string(path) else {
        return ActiveResourcesPointer::default();
    };
    serde_json::from_str(&raw).unwrap_or_default()
}

pub fn sanitize_id(raw: &str) -> String {
    raw.chars()
        .map(|c| {
            if c.is_ascii_alphanumeric() || c == '.' || c == '_' || c == '-' {
                c
            } else {
                '_'
            }
        })
        .collect()
}

pub fn is_safe_rel_path(raw: &str) -> bool {
    if raw.is_empty() || raw.contains('\0') || raw.contains(':') {
        return false;
    }
    let normalized = raw.replace('\\', "/");
    if normalized.starts_with('/') {
        return false;
    }
    let path = Path::new(&normalized);
    let mut has_normal = false;
    for comp in path.components() {
        match comp {
            Component::Normal(_) => has_normal = true,
            _ => return false,
        }
    }
    has_normal
}

fn is_blocked_path(normalized_lower: &str) -> bool {
    if normalized_lower.contains(".app/") || normalized_lower.ends_with(".app") {
        return true;
    }
    if normalized_lower.starts_with("windbot/")
        || normalized_lower.starts_with("deck/")
        || normalized_lower.starts_with("replay/")
    {
        return true;
    }
    let file_name = normalized_lower.rsplit('/').next().unwrap_or(normalized_lower);
    if BLOCKED_FILENAMES.contains(&file_name) {
        return true;
    }
    BLOCKED_EXTENSIONS.iter().any(|ext| file_name.ends_with(ext))
}

pub fn is_whitelisted_official(rel_path: &str) -> bool {
    if !is_safe_rel_path(rel_path) {
        return false;
    }
    let lower = rel_path.replace('\\', "/").to_ascii_lowercase();
    if is_blocked_path(&lower) {
        return false;
    }
    if OFFICIAL_WHITELIST_FILES.contains(&lower.as_str()) {
        return true;
    }
    OFFICIAL_WHITELIST_DIRS
        .iter()
        .any(|prefix| lower.starts_with(prefix))
}

/// Prerelease packages store entries under `expansions/...`.
/// Returns the target relative path inside the prerelease snapshot (prefix stripped).
pub fn map_prerelease_target(rel_path: &str) -> Option<String> {
    if !is_safe_rel_path(rel_path) {
        return None;
    }
    let normalized = rel_path.replace('\\', "/");
    let lower = normalized.to_ascii_lowercase();
    if is_blocked_path(&lower) {
        return None;
    }
    if let Some(rest) = normalized.strip_prefix("expansions/") {
        if is_safe_rel_path(rest) {
            return Some(rest.to_string());
        }
    }
    None
}

pub fn parse_checksums(content: &str) -> Vec<ChecksumEntry> {
    let mut entries = Vec::new();
    for raw_line in content.lines() {
        let line = raw_line.trim_end_matches('\r').trim_start();
        if line.len() < 67 {
            continue;
        }
        let hash_part = &line[..64];
        if !hash_part.bytes().all(|b| b.is_ascii_hexdigit()) {
            continue;
        }
        let rest = &line[64..];
        if !rest.starts_with("  ") {
            continue;
        }
        let rel_path = rest.trim_start().replace('\\', "/");
        let rel_path = rel_path
            .strip_prefix("./")
            .unwrap_or(&rel_path)
            .to_string();
        if is_safe_rel_path(&rel_path) {
            entries.push(ChecksumEntry {
                sha256: hash_part.to_ascii_lowercase(),
                rel_path,
            });
        }
    }
    entries
}

pub fn parse_metalink_xml(xml: &str) -> Result<Vec<MetalinkFile>, String> {
    let mut reader = Reader::from_str(xml);
    reader.config_mut().trim_text(true);

    let mut files: Vec<MetalinkFile> = Vec::new();
    let mut cur_name: Option<String> = None;
    let mut cur_size: u64 = 0;
    let mut cur_sha256 = String::new();
    let mut cur_urls: Vec<(u32, String)> = Vec::new();

    let mut in_size = false;
    let mut in_hash_sha256 = false;
    let mut cur_url_priority: Option<u32> = None;

    loop {
        match reader.read_event() {
            Ok(Event::Start(e)) => match e.name().as_ref() {
                b"file" => {
                    cur_name = None;
                    cur_size = 0;
                    cur_sha256.clear();
                    cur_urls.clear();
                    for attr in e.attributes().flatten() {
                        if attr.key.as_ref() == b"name" {
                            if let Ok(val) = attr.unescape_value() {
                                cur_name = Some(val.into_owned());
                            }
                        }
                    }
                }
                b"size" => in_size = true,
                b"hash" => {
                    in_hash_sha256 = false;
                    for attr in e.attributes().flatten() {
                        if attr.key.as_ref() == b"type" {
                            if let Ok(val) = attr.unescape_value() {
                                let lower = val.to_ascii_lowercase();
                                if lower == "sha-256" || lower == "sha256" {
                                    in_hash_sha256 = true;
                                }
                            }
                        }
                    }
                }
                b"url" => {
                    let mut prio = 100u32;
                    for attr in e.attributes().flatten() {
                        if attr.key.as_ref() == b"priority" {
                            if let Ok(val) = attr.unescape_value() {
                                prio = val.parse::<u32>().unwrap_or(100);
                            }
                        }
                    }
                    cur_url_priority = Some(prio);
                }
                _ => {}
            },
            Ok(Event::Text(e)) => {
                let text = e
                    .unescape()
                    .map_err(|err| format!("XML 实体解码失败: {err}"))?
                    .into_owned();
                if in_size {
                    cur_size = text.trim().parse::<u64>().unwrap_or(0);
                } else if in_hash_sha256 {
                    cur_sha256 = text.trim().to_ascii_lowercase();
                } else if let Some(prio) = cur_url_priority {
                    let url = text.trim().to_string();
                    if url.starts_with("https://") || url.starts_with("http://") {
                        cur_urls.push((prio, url));
                    }
                }
            }
            Ok(Event::End(e)) => match e.name().as_ref() {
                b"size" => in_size = false,
                b"hash" => in_hash_sha256 = false,
                b"url" => cur_url_priority = None,
                b"file" => {
                    if let Some(name) = cur_name.take() {
                        cur_urls.sort_by_key(|(p, _)| *p);
                        let urls = cur_urls.drain(..).map(|(_, u)| u).collect();
                        files.push(MetalinkFile {
                            name,
                            size: cur_size,
                            sha256: std::mem::take(&mut cur_sha256),
                            urls,
                        });
                    }
                }
                _ => {}
            },
            Ok(Event::Eof) => break,
            Err(err) => return Err(format!("解析 Metalink XML 失败: {err}")),
            _ => {}
        }
    }
    Ok(files)
}

fn sha256_file(path: &Path) -> Result<String, String> {
    let mut file = File::open(path).map_err(|e| format!("打开文件失败 {}: {e}", path.display()))?;
    let mut hasher = Sha256::new();
    let mut buf = [0u8; 64 * 1024];
    loop {
        let n = file
            .read(&mut buf)
            .map_err(|e| format!("读取文件失败 {}: {e}", path.display()))?;
        if n == 0 {
            break;
        }
        hasher.update(&buf[..n]);
    }
    Ok(hex::encode(hasher.finalize()))
}

fn link_or_copy(src: &Path, dst: &Path) -> Result<(), String> {
    if let Some(parent) = dst.parent() {
        fs::create_dir_all(parent)
            .map_err(|e| format!("创建目录失败 {}: {e}", parent.display()))?;
    }
    if dst.exists() {
        let _ = fs::remove_file(dst);
    }
    if fs::hard_link(src, dst).is_ok() {
        return Ok(());
    }
    fs::copy(src, dst)
        .map(|_| ())
        .map_err(|e| format!("复制文件失败 {} -> {}: {e}", src.display(), dst.display()))
}

const SINGLE_READ_VERIFY_LIMIT: u64 = 4 * 1024 * 1024;

fn read_verify_and_write(src: &Path, dst: &Path, expected_sha: &str) -> bool {
    let Ok(meta) = fs::metadata(src) else {
        return false;
    };
    if !meta.is_file() {
        return false;
    }
    if meta.len() <= SINGLE_READ_VERIFY_LIMIT {
        let Ok(bytes) = fs::read(src) else {
            return false;
        };
        let actual = hex::encode(Sha256::digest(&bytes));
        if actual != expected_sha {
            return false;
        }
        fs::write(dst, &bytes).is_ok()
    } else {
        let Ok(actual) = sha256_file(src) else {
            return false;
        };
        if actual != expected_sha {
            return false;
        }
        fs::copy(src, dst).is_ok()
    }
}

pub fn extract_tar_zst_whitelisted(
    archive_path: &Path,
    staging_dir: &Path,
    needed_targets: &HashMap<String, String>,
    is_prerelease: bool,
) -> Result<usize, String> {
    let file = File::open(archive_path)
        .map_err(|e| format!("打开压缩包失败 {}: {e}", archive_path.display()))?;
    let decoder = ZstdDecoder::new(file)
        .map_err(|e| format!("初始化 Zstd 解压失败 {}: {e}", archive_path.display()))?;
    let mut archive = Archive::new(decoder);

    let mut extracted = 0usize;
    let entries = archive
        .entries()
        .map_err(|e| format!("读取 tar 条目失败: {e}"))?;

    for entry_res in entries {
        let mut entry = entry_res.map_err(|e| format!("读取 tar 文件头失败: {e}"))?;
        let entry_type = entry.header().entry_type();
        match entry_type {
            EntryType::Regular => {}
            EntryType::Directory => continue,
            EntryType::Symlink | EntryType::Link | EntryType::Char | EntryType::Block | EntryType::Fifo => {
                return Err(format!("安全拦截：压缩包包含非法链接或特殊设备条目 ({entry_type:?})"));
            }
            _ => continue,
        }

        let raw_path = entry
            .path()
            .map_err(|e| format!("读取 tar 路径失败: {e}"))?
            .to_string_lossy()
            .replace('\\', "/");
        let clean_path = raw_path.strip_prefix("./").unwrap_or(&raw_path);
        if !is_safe_rel_path(clean_path) {
            return Err(format!("安全拦截：压缩包包含不安全路径 {raw_path}"));
        }

        let target_rel = if is_prerelease {
            match map_prerelease_target(clean_path) {
                Some(t) => t,
                None => continue,
            }
        } else {
            if !is_whitelisted_official(clean_path) {
                continue;
            }
            clean_path.to_string()
        };

        let Some(expected_hash) = needed_targets.get(&target_rel) else {
            continue;
        };

        let dst_path = staging_dir.join(&target_rel);
        if let Some(parent) = dst_path.parent() {
            fs::create_dir_all(parent)
                .map_err(|e| format!("创建目标目录失败 {}: {e}", parent.display()))?;
        }

        let mut out = File::create(&dst_path)
            .map_err(|e| format!("创建解压文件失败 {}: {e}", dst_path.display()))?;
        let mut hasher = Sha256::new();
        let mut buf = [0u8; 64 * 1024];
        loop {
            let n = entry
                .read(&mut buf)
                .map_err(|e| format!("解压条目读取失败 {clean_path}: {e}"))?;
            if n == 0 {
                break;
            }
            hasher.update(&buf[..n]);
            out.write_all(&buf[..n])
                .map_err(|e| format!("写入解压文件失败 {}: {e}", dst_path.display()))?;
        }
        out.flush()
            .map_err(|e| format!("刷新解压文件失败 {}: {e}", dst_path.display()))?;

        let actual_hash = hex::encode(hasher.finalize());
        if &actual_hash != expected_hash {
            let _ = fs::remove_file(&dst_path);
            return Err(format!(
                "文件 SHA-256 校验失败 {target_rel}: 期望 {expected_hash}，实际 {actual_hash}"
            ));
        }
        extracted += 1;
    }

    Ok(extracted)
}

fn emit_progress(app: &AppHandle, evt: SyncProgressEvent) {
    let _ = app.emit("sync-progress", evt);
}

fn build_http_client(read_timeout_secs: u64) -> Result<Client, String> {
    Client::builder()
        .connect_timeout(Duration::from_secs(15))
        .read_timeout(Duration::from_secs(read_timeout_secs))
        .user_agent("YGOPro-HTmod-Launcher/0.1")
        .build()
        .map_err(|e| format!("初始化 HTTP 客户端失败: {e}"))
}

async fn fetch_remote_versions(client: &Client) -> Result<(String, Option<String>), String> {
    let mut last_err = String::new();
    for url in APPS_JSON_URLS {
        match client.get(*url).send().await {
            Ok(resp) if resp.status().is_success() => {
                let apps: Vec<AppEntry> = resp
                    .json()
                    .await
                    .map_err(|e| format!("解析 {url} JSON 失败: {e}"))?;
                let official = apps
                    .iter()
                    .find(|a| a.id == "ygopro")
                    .and_then(|a| a.version.as_ref())
                    .and_then(|v| v.win32.clone().or(v.darwin.clone()).or(v.linux.clone()))
                    .ok_or_else(|| "apps.json 中未找到 ygopro 版本信息".to_string())?;
                let prerelease = apps
                    .iter()
                    .find(|a| a.id == "ygopro-super-pre")
                    .and_then(|a| a.version.as_ref())
                    .and_then(|v| v.win32.clone().or(v.darwin.clone()).or(v.linux.clone()));
                return Ok((official, prerelease));
            }
            Ok(resp) => {
                last_err = format!("{url} 返回 HTTP {}", resp.status());
            }
            Err(e) => {
                last_err = format!("{url} 请求失败: {e}");
            }
        }
    }
    Err(format!("所有 MyCard 版本接口均不可用：{last_err}"))
}

pub async fn check_updates(
    resources_dir: &Path,
    enable_prerelease: bool,
) -> Result<UpdateCheckResult, String> {
    let client = build_http_client(20)?;
    let (official_remote, prerelease_remote) = fetch_remote_versions(&client).await?;
    let active = load_active_resources(resources_dir);
    let official_needs_update = active.official_version.as_deref() != Some(official_remote.as_str())
        || active
            .official_snapshot
            .as_ref()
            .map(|s| !resources_dir.join("snapshots").join(s).is_dir())
            .unwrap_or(true);
    let prerelease_needs_update = if enable_prerelease {
        match &prerelease_remote {
            Some(remote) => {
                active.prerelease_version.as_deref() != Some(remote.as_str())
                    || active
                        .prerelease_snapshot
                        .as_ref()
                        .map(|s| !resources_dir.join("snapshots").join(s).is_dir())
                        .unwrap_or(true)
            }
            None => false,
        }
    } else {
        false
    };

    Ok(UpdateCheckResult {
        official_local: active.official_version,
        official_remote,
        official_needs_update,
        prerelease_local: active.prerelease_version,
        prerelease_remote,
        prerelease_needs_update,
    })
}

async fn download_with_resume(
    client: &Client,
    meta: &MetalinkFile,
    dest_dir: &Path,
    app: &AppHandle,
    stage: &str,
    label: &str,
    chunk_idx: usize,
    chunk_total: usize,
) -> Result<PathBuf, String> {
    if meta.urls.is_empty() {
        return Err(format!("Metalink 未提供任何下载镜像: {}", meta.name));
    }
    fs::create_dir_all(dest_dir)
        .map_err(|e| format!("创建下载缓存目录失败: {e}"))?;

    let safe_name = sanitize_id(&meta.name);
    let part_path = dest_dir.join(format!("{safe_name}.part"));
    let final_path = dest_dir.join(&safe_name);

    // Reuse completed cache if hash matches
    if final_path.is_file() {
        let fp = final_path.clone();
        if let Ok(Ok(h)) = tokio::task::spawn_blocking(move || sha256_file(&fp)).await {
            if !meta.sha256.is_empty() && h == meta.sha256 {
                return Ok(final_path);
            }
        }
        let _ = fs::remove_file(&final_path);
    }

    let mut last_err = String::new();
    for round in 0..3 {
        for url in &meta.urls {
            let mirror = url
                .split("://")
                .nth(1)
                .and_then(|s| s.split('/').next())
                .unwrap_or("cdn")
                .to_string();

            let existing_len = fs::metadata(&part_path).map(|m| m.len()).unwrap_or(0);
            if meta.size > 0 && existing_len == meta.size {
                let pp = part_path.clone();
                if let Ok(Ok(h)) = tokio::task::spawn_blocking(move || sha256_file(&pp)).await {
                    if meta.sha256.is_empty() || h == meta.sha256 {
                        fs::rename(&part_path, &final_path)
                            .map_err(|e| format!("重命名缓存包失败: {e}"))?;
                        return Ok(final_path);
                    }
                }
                let _ = fs::remove_file(&part_path);
            }

            let mut req = client.get(url);
            let resuming = existing_len > 0 && (meta.size == 0 || existing_len < meta.size);
            if resuming {
                req = req.header(RANGE, format!("bytes={existing_len}-"));
            }

            let resp = match req.send().await {
                Ok(r) => r,
                Err(e) => {
                    last_err = format!("{mirror} 连接失败: {e}");
                    continue;
                }
            };

            let status = resp.status();
            let (mut file, mut downloaded, total_bytes) = if status == StatusCode::PARTIAL_CONTENT && resuming {
                let f = match OpenOptions::new().append(true).open(&part_path) {
                    Ok(f) => f,
                    Err(e) => {
                        last_err = format!("打开续传文件失败: {e}");
                        continue;
                    }
                };
                let remain = resp
                    .headers()
                    .get(CONTENT_LENGTH)
                    .and_then(|v| v.to_str().ok())
                    .and_then(|v| v.parse::<u64>().ok())
                    .unwrap_or(0);
                let total = if meta.size > 0 { meta.size } else { existing_len + remain };
                (f, existing_len, total)
            } else if status.is_success() {
                let f = match File::create(&part_path) {
                    Ok(f) => f,
                    Err(e) => {
                        last_err = format!("创建下载文件失败: {e}");
                        continue;
                    }
                };
                let cl = resp
                    .headers()
                    .get(CONTENT_LENGTH)
                    .and_then(|v| v.to_str().ok())
                    .and_then(|v| v.parse::<u64>().ok())
                    .unwrap_or(0);
                let total = if meta.size > 0 { meta.size } else { cl };
                (f, 0u64, total)
            } else if status == StatusCode::RANGE_NOT_SATISFIABLE {
                let _ = fs::remove_file(&part_path);
                last_err = format!("{mirror} 返回 416，已重置断点文件");
                continue;
            } else {
                last_err = format!("{mirror} 返回 HTTP {status}");
                continue;
            };

            let start_bytes = downloaded;
            let start_time = Instant::now();
            let mut last_emit = Instant::now();
            let mut stream = resp.bytes_stream();
            let mut stream_ok = true;

            while let Some(item) = stream.next().await {
                match item {
                    Ok(chunk) => {
                        if let Err(e) = file.write_all(&chunk) {
                            last_err = format!("写入缓存包失败: {e}");
                            stream_ok = false;
                            break;
                        }
                        downloaded = downloaded.saturating_add(chunk.len() as u64);
                        if last_emit.elapsed() >= Duration::from_millis(120) {
                            let elapsed = start_time.elapsed().as_secs_f64().max(0.001);
                            let speed = ((downloaded.saturating_sub(start_bytes)) as f64 / elapsed) as u64;
                            emit_progress(
                                app,
                                SyncProgressEvent {
                                    stage: stage.to_string(),
                                    message: format!("下载{label}分包 ({chunk_idx}/{chunk_total})"),
                                    current: chunk_idx,
                                    total: chunk_total,
                                    bytes_downloaded: downloaded,
                                    bytes_total: total_bytes,
                                    speed_bps: speed,
                                    mirror: mirror.clone(),
                                },
                            );
                            last_emit = Instant::now();
                        }
                    }
                    Err(e) => {
                        last_err = format!("{mirror} 下载中断: {e}");
                        stream_ok = false;
                        break;
                    }
                }
            }
            let _ = file.flush();
            drop(file);

            if !stream_ok {
                continue;
            }

            if !meta.sha256.is_empty() {
                emit_progress(
                    app,
                    SyncProgressEvent {
                        stage: "verifying".to_string(),
                        message: format!("校验{label}分包完整性 ({chunk_idx}/{chunk_total})"),
                        current: chunk_idx,
                        total: chunk_total,
                        bytes_downloaded: downloaded,
                        bytes_total: total_bytes,
                        speed_bps: 0,
                        mirror: mirror.clone(),
                    },
                );
                let pp = part_path.clone();
                let actual = tokio::task::spawn_blocking(move || sha256_file(&pp))
                    .await
                    .map_err(|e| format!("校验线程异常: {e}"))??;
                if actual != meta.sha256 {
                    let _ = fs::remove_file(&part_path);
                    last_err = format!("{mirror} 分包 SHA-256 不匹配（期望 {}，实际 {actual}）", meta.sha256);
                    continue;
                }
            }

            fs::rename(&part_path, &final_path)
                .map_err(|e| format!("提交下载包失败: {e}"))?;
            return Ok(final_path);
        }
        if round < 2 {
            tokio::time::sleep(Duration::from_millis(800 * (round + 1) as u64)).await;
        }
    }

    Err(format!("下载{label}分包失败（保留断点缓存供重试）: {last_err}"))
}

fn short_manifest_hash(entries: &[(String, String)]) -> String {
    let mut hasher = Sha256::new();
    for (rel, sha) in entries {
        hasher.update(rel.as_bytes());
        hasher.update(b":");
        hasher.update(sha.as_bytes());
        hasher.update(b"\n");
    }
    hex::encode(hasher.finalize())[..10].to_string()
}

fn gc_old_snapshots(snapshots_dir: &Path, active: &ActiveResourcesPointer, logger: &AppLogger) {
    let mut keep: HashSet<&str> = HashSet::new();
    for opt in [
        active.official_snapshot.as_deref(),
        active.previous_official_snapshot.as_deref(),
        active.prerelease_snapshot.as_deref(),
        active.previous_prerelease_snapshot.as_deref(),
    ] {
        if let Some(name) = opt {
            keep.insert(name);
        }
    }
    let Ok(rd) = fs::read_dir(snapshots_dir) else {
        return;
    };
    for entry in rd.flatten() {
        let name = entry.file_name().to_string_lossy().to_string();
        if !keep.contains(name.as_str()) {
            let path = entry.path();
            if path.is_dir() {
                if let Err(e) = fs::remove_dir_all(&path) {
                    logger.warn(format!("清理旧快照失败 {}: {e}", path.display()));
                } else {
                    logger.info(format!("已清理过期快照: {name}"));
                }
            }
        }
    }
}

#[allow(clippy::too_many_arguments)]
async fn sync_single_package(
    client: &Client,
    app_id: &str,
    version: &str,
    label: &str,
    is_prerelease: bool,
    resources_dir: &Path,
    prev_snapshot_name: Option<&str>,
    seed_mycard_dir: Option<&Path>,
    app: &AppHandle,
    logger: &AppLogger,
) -> Result<String, String> {
    let query = if is_prerelease {
        String::new()
    } else {
        "?platform=win32&locale=zh-CN".to_string()
    };
    let checksums_url = format!("{RELEASE_UPDATE_BASE}/checksums/{app_id}/{version}{query}");
    let update_url = format!("{RELEASE_UPDATE_BASE}/update/{app_id}/{version}{query}");

    emit_progress(
        app,
        SyncProgressEvent {
            stage: "manifest".to_string(),
            message: format!("正在获取{label}校验清单 (v{version})…"),
            current: 0,
            total: 0,
            bytes_downloaded: 0,
            bytes_total: 0,
            speed_bps: 0,
            mirror: "sapi.moecube.com".to_string(),
        },
    );

    let resp = client
        .get(&checksums_url)
        .send()
        .await
        .map_err(|e| format!("拉取{label}校验清单失败: {e}"))?;
    if !resp.status().is_success() {
        return Err(format!("{label}校验清单接口返回 HTTP {}", resp.status()));
    }
    let manifest_text = resp
        .text()
        .await
        .map_err(|e| format!("读取{label}校验清单文本失败: {e}"))?;

    let raw_entries = parse_checksums(&manifest_text);
    // BTreeMap guarantees deterministic ordering for snapshot hash calculation.
    // Tuple: (target_rel_path -> (remote_rel_path, expected_sha256))
    let mut targets: BTreeMap<String, (String, String)> = BTreeMap::new();
    for entry in raw_entries {
        if is_prerelease {
            if let Some(target_rel) = map_prerelease_target(&entry.rel_path) {
                targets.insert(target_rel, (entry.rel_path, entry.sha256));
            }
        } else if is_whitelisted_official(&entry.rel_path) {
            targets.insert(entry.rel_path.clone(), (entry.rel_path, entry.sha256));
        }
    }

    if targets.is_empty() {
        return Err(format!("{label}校验清单经过白名单过滤后为空，已中止同步。"));
    }

    let hash_pairs: Vec<(String, String)> = targets
        .iter()
        .map(|(k, (_, sha))| (k.clone(), sha.clone()))
        .collect();
    let short_hash = short_manifest_hash(&hash_pairs);
    let snapshot_name = format!("{}_{}_{}", sanitize_id(app_id), sanitize_id(version), short_hash);
    let snapshots_dir = resources_dir.join("snapshots");
    let final_dir = snapshots_dir.join(&snapshot_name);
    if final_dir.is_dir() {
        logger.info(format!("{label}快照已存在且哈希匹配: {snapshot_name}"));
        return Ok(snapshot_name);
    }

    let staging_dir = snapshots_dir.join(format!("{snapshot_name}_staging"));
    let _ = fs::remove_dir_all(&staging_dir);
    fs::create_dir_all(&staging_dir)
        .map_err(|e| format!("创建暂存快照目录失败: {e}"))?;

    let prev_dir = prev_snapshot_name.map(|n| snapshots_dir.join(n)).filter(|p| p.is_dir());
    let seed_dir = seed_mycard_dir.map(|p| p.to_path_buf()).filter(|p| p.is_dir());

    // Pre-create all unique parent directories once instead of 29k+ create_dir_all calls.
    let mut unique_parents: HashSet<PathBuf> = HashSet::new();
    for target_rel in targets.keys() {
        let dst = staging_dir.join(target_rel);
        if let Some(parent) = dst.parent() {
            unique_parents.insert(parent.to_path_buf());
        }
    }
    for parent in unique_parents {
        fs::create_dir_all(&parent)
            .map_err(|e| format!("创建暂存子目录失败 {}: {e}", parent.display()))?;
    }

    let total_targets = targets.len();
    emit_progress(
        app,
        SyncProgressEvent {
            stage: "reusing".to_string(),
            message: format!("正在比对并复用本地{label}文件 (0/{total_targets}，已复用 0)…"),
            current: 0,
            total: total_targets,
            bytes_downloaded: 0,
            bytes_total: 0,
            speed_bps: 0,
            mirror: "local".to_string(),
        },
    );

    let items: Vec<(String, String, String)> = targets
        .iter()
        .map(|(target_rel, (remote_rel, expected_sha))| {
            (target_rel.clone(), remote_rel.clone(), expected_sha.clone())
        })
        .collect();
    let staging_clone = staging_dir.clone();
    let app_clone = app.clone();
    let label_owned = label.to_string();

    let (missing, reused_prev, seeded_local) = tokio::task::spawn_blocking(move || {
        let worker_count = std::thread::available_parallelism()
            .map(|n| n.get().clamp(2, 8))
            .unwrap_or(4);
        let next_idx = AtomicUsize::new(0);
        let processed = AtomicUsize::new(0);
        let reused_prev = AtomicUsize::new(0);
        let seeded_local = AtomicUsize::new(0);
        let missing_list: Mutex<Vec<(String, String, String)>> = Mutex::new(Vec::new());
        let last_emit = Mutex::new(Instant::now());

        std::thread::scope(|scope| {
            for _ in 0..worker_count {
                let items_ref = &items;
                let staging_ref = &staging_clone;
                let prev_ref = &prev_dir;
                let seed_ref = &seed_dir;
                let next_idx_ref = &next_idx;
                let processed_ref = &processed;
                let reused_prev_ref = &reused_prev;
                let seeded_local_ref = &seeded_local;
                let missing_ref = &missing_list;
                let last_emit_ref = &last_emit;
                let app_ref = &app_clone;
                let label_ref = &label_owned;

                scope.spawn(move || loop {
                    let idx = next_idx_ref.fetch_add(1, Ordering::Relaxed);
                    if idx >= items_ref.len() {
                        break;
                    }
                    let (target_rel, remote_rel, expected_sha) = &items_ref[idx];
                    let dst = staging_ref.join(target_rel);
                    let mut matched = false;

                    // Step A: hard-link/copy from our own previous snapshot
                    if let Some(prev) = prev_ref {
                        let candidate = prev.join(target_rel);
                        if candidate.is_file() {
                            if let Ok(actual) = sha256_file(&candidate) {
                                if &actual == expected_sha && link_or_copy(&candidate, &dst).is_ok() {
                                    reused_prev_ref.fetch_add(1, Ordering::Relaxed);
                                    matched = true;
                                }
                            }
                        }
                    }

                    // Step B: read-only single-pass seed from local MyCard directory (NEVER hardlink!)
                    if !matched {
                        if let Some(seed) = seed_ref {
                            let candidate = if is_prerelease {
                                seed.join(remote_rel)
                            } else {
                                seed.join(target_rel)
                            };
                            if read_verify_and_write(&candidate, &dst, expected_sha) {
                                seeded_local_ref.fetch_add(1, Ordering::Relaxed);
                                matched = true;
                            }
                        }
                    }

                    if !matched {
                        if let Ok(mut guard) = missing_ref.lock() {
                            guard.push((remote_rel.clone(), target_rel.clone(), expected_sha.clone()));
                        }
                    }

                    let done = processed_ref.fetch_add(1, Ordering::Relaxed) + 1;
                    let should_emit = if done == total_targets {
                        true
                    } else if let Ok(mut ts) = last_emit_ref.try_lock() {
                        if ts.elapsed() >= Duration::from_millis(100) {
                            *ts = Instant::now();
                            true
                        } else {
                            false
                        }
                    } else {
                        false
                    };
                    if should_emit {
                        let reused_total = reused_prev_ref.load(Ordering::Relaxed)
                            + seeded_local_ref.load(Ordering::Relaxed);
                        emit_progress(
                            app_ref,
                            SyncProgressEvent {
                                stage: "reusing".to_string(),
                                message: format!(
                                    "正在比对并复用本地{label_ref}文件 ({done}/{total_targets}，已复用 {reused_total})…"
                                ),
                                current: done,
                                total: total_targets,
                                bytes_downloaded: 0,
                                bytes_total: 0,
                                speed_bps: 0,
                                mirror: "local".to_string(),
                            },
                        );
                    }
                });
            }
        });

        let reused_prev_val = reused_prev.into_inner();
        let seeded_local_val = seeded_local.into_inner();
        let reused_total = reused_prev_val + seeded_local_val;
        emit_progress(
            &app_clone,
            SyncProgressEvent {
                stage: "reusing".to_string(),
                message: format!(
                    "本地{label_owned}文件比对完成 ({total_targets}/{total_targets}，已复用 {reused_total})"
                ),
                current: total_targets,
                total: total_targets,
                bytes_downloaded: 0,
                bytes_total: 0,
                speed_bps: 0,
                mirror: "local".to_string(),
            },
        );

        let missing_final = missing_list.into_inner().unwrap_or_default();
        (missing_final, reused_prev_val, seeded_local_val)
    })
    .await
    .map_err(|e| format!("本地比对任务异常: {e}"))?;

    logger.info(format!(
        "{label} v{version}: 清单 {} 项，复用旧快照 {reused_prev} 项，本地萌卡复用 {seeded_local} 项，需下载 {} 项",
        targets.len(),
        missing.len()
    ));

    // Step C: request all missing files in a single POST so MyCard's set-cover packager
    // avoids returning overlapping pre-packed .tar.zst archives across chunks.
    let cache_dir = resources_dir.join("cache").join("downloads");
    let mut downloaded_archives: Vec<PathBuf> = Vec::new();
    if !missing.is_empty() {
        let remote_paths: Vec<&str> = missing.iter().map(|(r, _, _)| r.as_str()).collect();
        let needed_map: HashMap<String, String> = missing
            .iter()
            .map(|(_, target, sha)| (target.clone(), sha.clone()))
            .collect();

        emit_progress(
            app,
            SyncProgressEvent {
                stage: "requesting".to_string(),
                message: format!(
                    "正在向 MyCard 请求{label}增量包（共 {} 个文件）…",
                    missing.len()
                ),
                current: 0,
                total: 1,
                bytes_downloaded: 0,
                bytes_total: 0,
                speed_bps: 0,
                mirror: "sapi.moecube.com".to_string(),
            },
        );

        let update_resp = client
            .post(&update_url)
            .json(&remote_paths)
            .send()
            .await
            .map_err(|e| format!("请求{label}增量包失败: {e}"))?;
        if !update_resp.status().is_success() {
            return Err(format!("{label}增量包接口返回 HTTP {}", update_resp.status()));
        }
        let xml = update_resp
            .text()
            .await
            .map_err(|e| format!("读取 Metalink 响应失败: {e}"))?;
        let raw_metalink_files = parse_metalink_xml(&xml)?;
        if raw_metalink_files.is_empty() {
            return Err(format!("{label} Metalink 响应中不包含任何可下载文件。"));
        }

        let mut seen_archives: HashSet<(String, String)> = HashSet::new();
        let mut metalink_files: Vec<MetalinkFile> = Vec::new();
        for mfile in raw_metalink_files {
            if seen_archives.insert((mfile.name.clone(), mfile.sha256.clone())) {
                metalink_files.push(mfile);
            }
        }
        let archive_total = metalink_files.len();

        for (idx, mfile) in metalink_files.into_iter().enumerate() {
            let archive_no = idx + 1;
            let archive_path = download_with_resume(
                client,
                &mfile,
                &cache_dir,
                app,
                "downloading",
                label,
                archive_no,
                archive_total,
            )
            .await?;

            emit_progress(
                app,
                SyncProgressEvent {
                    stage: "extracting".to_string(),
                    message: format!("正在安全解压{label}资源 ({archive_no}/{archive_total})…"),
                    current: archive_no,
                    total: archive_total,
                    bytes_downloaded: mfile.size,
                    bytes_total: mfile.size,
                    speed_bps: 0,
                    mirror: "local".to_string(),
                },
            );

            let ap = archive_path.clone();
            let sd = staging_dir.clone();
            let nm = needed_map.clone();
            let count = tokio::task::spawn_blocking(move || {
                extract_tar_zst_whitelisted(&ap, &sd, &nm, is_prerelease)
            })
            .await
            .map_err(|e| format!("解压线程异常: {e}"))??;
            logger.info(format!("已从 {} 安全提取 {count} 个{label}文件", mfile.name));
            downloaded_archives.push(archive_path);
        }
    }

    // Step D: verify 100% presence in staging
    let missing_after: Vec<String> = targets
        .keys()
        .filter(|rel| !staging_dir.join(rel).is_file())
        .cloned()
        .collect();
    if !missing_after.is_empty() {
        let sample = missing_after.iter().take(5).cloned().collect::<Vec<_>>().join(", ");
        return Err(format!(
            "{label}同步校验未通过：仍有 {} 个文件缺失（示例: {sample}）",
            missing_after.len()
        ));
    }

    fs::rename(&staging_dir, &final_dir)
        .map_err(|e| format!("原子切换{label}快照目录失败: {e}"))?;

    for p in downloaded_archives {
        let _ = fs::remove_file(p);
    }

    Ok(snapshot_name)
}

pub async fn sync_all_resources(
    resources_dir: &Path,
    enable_prerelease: bool,
    seed_mycard_dir: Option<PathBuf>,
    app: &AppHandle,
    logger: &AppLogger,
) -> Result<ActiveResourcesPointer, String> {
    fs::create_dir_all(resources_dir.join("snapshots"))
        .map_err(|e| format!("创建快照根目录失败: {e}"))?;

    let client = build_http_client(90)?;
    let (official_ver, prerelease_ver) = fetch_remote_versions(&client).await?;
    let mut active = load_active_resources(resources_dir);

    let new_official = sync_single_package(
        &client,
        "ygopro",
        &official_ver,
        "官方正式资源",
        false,
        resources_dir,
        active.official_snapshot.as_deref(),
        seed_mycard_dir.as_deref(),
        app,
        logger,
    )
    .await?;

    if active.official_snapshot.as_deref() != Some(new_official.as_str()) {
        active.previous_official_snapshot = active.official_snapshot.take();
    }
    active.official_version = Some(official_ver);
    active.official_snapshot = Some(new_official);

    if enable_prerelease {
        if let Some(pre_ver) = prerelease_ver {
            let new_pre = sync_single_package(
                &client,
                "ygopro-super-pre",
                &pre_ver,
                "超先行卡",
                true,
                resources_dir,
                active.prerelease_snapshot.as_deref(),
                seed_mycard_dir.as_deref(),
                app,
                logger,
            )
            .await?;
            if active.prerelease_snapshot.as_deref() != Some(new_pre.as_str()) {
                active.previous_prerelease_snapshot = active.prerelease_snapshot.take();
            }
            active.prerelease_version = Some(pre_ver);
            active.prerelease_snapshot = Some(new_pre);
        }
    }

    active.updated_at = Some(Local::now().to_rfc3339());
    write_atomic_json(&resources_dir.join("active.json"), &active)?;

    gc_old_snapshots(&resources_dir.join("snapshots"), &active, logger);

    emit_progress(
        app,
        SyncProgressEvent {
            stage: "done".to_string(),
            message: "资源同步与校验完成！".to_string(),
            current: 1,
            total: 1,
            bytes_downloaded: 0,
            bytes_total: 0,
            speed_bps: 0,
            mirror: String::new(),
        },
    );

    let _ = io::stdout().flush();
    Ok(active)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn parse_checksums_handles_leading_spaces() {
        let sample = "\
    .
    expansions
  ca0cbfef6fc01a928344522b47ae7dbf45ea59e853b7939052356a295e6d6c2a  expansions/version.txt
07b691bae213db9ed64bb84e7f80ada6f288947b1550112548255fbce3d5c032  cards.cdb
161299d723d2a1bdd9bea0f65c62a80882dcd5c9242b8b68b0dbffbfd33a8be3  ygopro.exe
0a5facf186e82b2ae1fcb696d5874f4e385bc5f535b833ea809e9d493827b1e1  pics/483.jpg
";
        let entries = parse_checksums(sample);
        assert_eq!(entries.len(), 4);
        assert_eq!(entries[0].rel_path, "expansions/version.txt");
        assert_eq!(entries[1].rel_path, "cards.cdb");
        assert!(is_whitelisted_official(&entries[1].rel_path));
        assert!(!is_whitelisted_official(&entries[2].rel_path));
        assert!(is_whitelisted_official(&entries[3].rel_path));
        assert_eq!(
            map_prerelease_target(&entries[0].rel_path),
            Some("version.txt".to_string())
        );
    }

    #[test]
    fn whitelist_blocks_dangerous_paths() {
        assert!(!is_whitelisted_official("ygopro.exe"));
        assert!(!is_whitelisted_official("Bot.exe"));
        assert!(!is_whitelisted_official("WindBot/Decks/test.ydk"));
        assert!(!is_whitelisted_official("system.conf"));
        assert!(!is_whitelisted_official("deck/blueeyes.ydk"));
        assert!(!is_whitelisted_official("replay/match.yrp"));
        assert!(!is_whitelisted_official("../evil.cdb"));
        assert!(!is_whitelisted_official("expansions/bad.dll"));
        assert!(!is_whitelisted_official("pics/../../etc/passwd"));
        assert!(!is_whitelisted_official("ygopro.app/Contents/MacOS/ygopro"));
        assert!(is_whitelisted_official("cards.cdb"));
        assert!(is_whitelisted_official("lflist.conf"));
        assert!(is_whitelisted_official("strings.conf"));
        assert!(is_whitelisted_official("sound/duel.wav"));
        assert!(is_whitelisted_official("script/c89631139.lua"));
        assert!(is_whitelisted_official("textures/cover.jpg"));
    }

    #[test]
    fn parse_real_metalink_xml_unescapes_urls() {
        let xml = r#"<?xml version="1.0" encoding="UTF-8"?>
<metalink xmlns="urn:ietf:params:xml:ns:metalink">
    <file name="3feb5584.tar.zst">
      <size>55439</size>
      <hash type="sha-256">59f9aad9946e9b464e84447f8ac802417962f15296ba716c20d29ac06a421fe4</hash>
      <url priority="3">https:&#x2F;&#x2F;cdncf.moecube.com&#x2F;apprelease&#x2F;packages&#x2F;3feb5584.tar.zst</url>
      <url priority="2">https:&#x2F;&#x2F;resumestory-07.moenext.com&#x2F;apprelease&#x2F;packages&#x2F;3feb5584.tar.zst</url>
    </file>
</metalink>"#;
        let files = parse_metalink_xml(xml).unwrap();
        assert_eq!(files.len(), 1);
        assert_eq!(files[0].name, "3feb5584.tar.zst");
        assert_eq!(files[0].size, 55439);
        assert_eq!(
            files[0].sha256,
            "59f9aad9946e9b464e84447f8ac802417962f15296ba716c20d29ac06a421fe4"
        );
        assert_eq!(
            files[0].urls[0],
            "https://resumestory-07.moenext.com/apprelease/packages/3feb5584.tar.zst"
        );
        assert_eq!(
            files[0].urls[1],
            "https://cdncf.moecube.com/apprelease/packages/3feb5584.tar.zst"
        );
    }

    #[test]
    fn extract_tar_zst_blocks_traversal_and_symlinks() {
        let base = std::env::temp_dir().join(format!("htmod_tar_test_{}", std::process::id()));
        let _ = fs::remove_dir_all(&base);
        fs::create_dir_all(&base).unwrap();

        // Build a malicious tar.zst with a symlink
        let archive_path = base.join("evil.tar.zst");
        {
            let file = File::create(&archive_path).unwrap();
            let encoder = zstd::stream::write::Encoder::new(file, 1).unwrap().auto_finish();
            let mut builder = tar::Builder::new(encoder);
            let mut header = tar::Header::new_gnu();
            header.set_entry_type(EntryType::Symlink);
            header.set_size(0);
            header.set_cksum();
            builder
                .append_link(&mut header, "pics/link.jpg", "/etc/passwd")
                .unwrap();
            builder.finish().unwrap();
        }
        let needed = HashMap::new();
        let res = extract_tar_zst_whitelisted(&archive_path, &base.join("out"), &needed, false);
        assert!(res.is_err());

        // Build a valid tar.zst containing whitelisted + blocked file
        let ok_archive = base.join("ok.tar.zst");
        let payload = b"hello strings";
        let payload_sha = hex::encode(Sha256::digest(payload));
        {
            let file = File::create(&ok_archive).unwrap();
            let encoder = zstd::stream::write::Encoder::new(file, 1).unwrap().auto_finish();
            let mut builder = tar::Builder::new(encoder);

            let mut h1 = tar::Header::new_gnu();
            h1.set_size(payload.len() as u64);
            h1.set_mode(0o644);
            h1.set_cksum();
            builder
                .append_data(&mut h1, "strings.conf", &payload[..])
                .unwrap();

            let evil_bin = b"MZfake";
            let mut h2 = tar::Header::new_gnu();
            h2.set_size(evil_bin.len() as u64);
            h2.set_mode(0o755);
            h2.set_cksum();
            builder
                .append_data(&mut h2, "ygopro.exe", &evil_bin[..])
                .unwrap();
            builder.finish().unwrap();
        }

        let mut needed_ok = HashMap::new();
        needed_ok.insert("strings.conf".to_string(), payload_sha);
        let out_dir = base.join("out_ok");
        let count = extract_tar_zst_whitelisted(&ok_archive, &out_dir, &needed_ok, false).unwrap();
        assert_eq!(count, 1);
        assert_eq!(fs::read(out_dir.join("strings.conf")).unwrap(), payload);
        assert!(!out_dir.join("ygopro.exe").exists());

        let _ = fs::remove_dir_all(&base);
    }

    #[test]
    fn read_verify_and_write_checks_hash() {
        let base = std::env::temp_dir().join(format!("htmod_rvw_test_{}", std::process::id()));
        let _ = fs::remove_dir_all(&base);
        fs::create_dir_all(&base).unwrap();
        let src = base.join("src.bin");
        let dst = base.join("dst.bin");
        let data = b"single-pass-seed-data";
        let good_sha = hex::encode(Sha256::digest(data));
        let bad_sha = "0".repeat(64);
        fs::write(&src, data).unwrap();

        assert!(!read_verify_and_write(&src, &dst, &bad_sha));
        assert!(!dst.exists());
        assert!(read_verify_and_write(&src, &dst, &good_sha));
        assert_eq!(fs::read(&dst).unwrap(), data);

        let _ = fs::remove_dir_all(&base);
    }
}
