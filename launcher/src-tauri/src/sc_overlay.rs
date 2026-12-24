use crate::config::write_atomic_bytes;
use crate::logger::AppLogger;
use chrono::Local;
use regex::Regex;
use reqwest::Client;
use rusqlite::types::Value;
use rusqlite::{params, params_from_iter, Connection, OpenFlags};
use serde::{Deserialize, Serialize};
use std::collections::{HashMap, HashSet};
use std::fs::{self, File};
use std::io::{Cursor, Read};
use std::path::{Path, PathBuf};
use std::time::{Duration, SystemTime};
use tauri::{AppHandle, Emitter};
use zip::ZipArchive;

const BUILTIN_SETNAME_TEXT: &str = include_str!("../data/curated_setnames.txt");
const YGOCDB_ZIP_URL: &str = "https://ygocdb.com/api/v0/cards.zip";
const YGOCDB_MD5_URL: &str = "https://ygocdb.com/api/v0/cards.zip.md5";
const SKIP_EXPANSION_CDBS: &[&str] = &["sc_official.cdb", "zzz_sc_official.cdb"];
const SKIP_EXPANSION_ARCHIVES: &[&str] = &["jp_pics.ypk", "sc_pics.ypk", "cards.zip"];

#[derive(Debug, Clone, Serialize)]
pub struct OverlayProgressEvent {
    pub kind: String,
    pub stage: String,
    pub message: String,
    pub current: usize,
    pub total: usize,
    pub qps: f64,
}

#[derive(Debug, Clone, Serialize)]
pub struct ScOverlayReport {
    pub merged_sources: usize,
    pub name_changed: usize,
    pub desc_changed: usize,
    pub updated_at: String,
}

#[derive(Debug, Default)]
struct YgocdbMapping {
    id_to_sc: HashMap<i64, String>,
    id_to_md: HashMap<i64, String>,
    cn_to_sc: HashMap<String, String>,
    cn_to_md: HashMap<String, String>,
}

#[derive(Debug, Deserialize)]
struct YgocdbItem {
    id: Option<i64>,
    sc_name: Option<String>,
    md_name: Option<String>,
    cn_name: Option<String>,
    text: Option<YgocdbText>,
}

#[derive(Debug, Deserialize)]
struct YgocdbText {
    sc_name: Option<String>,
    md_name: Option<String>,
    cn_name: Option<String>,
}

fn emit_overlay(app: Option<&AppHandle>, stage: &str, message: impl Into<String>, current: usize, total: usize) {
    if let Some(handle) = app {
        let _ = handle.emit(
            "overlay-progress",
            OverlayProgressEvent {
                kind: "sc".to_string(),
                stage: stage.to_string(),
                message: message.into(),
                current,
                total,
                qps: 0.0,
            },
        );
    }
}

pub fn normalize_dots(text: &str) -> String {
    if text.is_empty() {
        return String::new();
    }
    text.replace('\u{30fb}', "\u{00b7}")
        .replace('\u{2027}', "\u{00b7}")
        .replace('\u{ff65}', "\u{00b7}")
}

pub fn normalize_setname_file_text(text: &str) -> String {
    let mut out = Vec::new();
    for line in text.lines() {
        if line.trim_start().starts_with("!setname") {
            let unescaped = line.replace("\\t", "\t");
            if let Some((main_part, comment)) = unescaped.split_once('\t') {
                out.push(format!("{}\t{comment}", normalize_dots(main_part)));
            } else {
                out.push(normalize_dots(&unescaped));
            }
        } else {
            out.push(line.to_string());
        }
    }
    let mut joined = out.join("\n");
    joined.push('\n');
    joined
}

pub fn parse_setname_line(line: &str) -> Option<(u32, String)> {
    let stripped = line.trim();
    if !stripped.starts_with("!setname") {
        return None;
    }
    let main_part = stripped
        .split('\t')
        .next()?
        .split("\\t")
        .next()?
        .trim();
    let mut parts = main_part.split_whitespace();
    let _tag = parts.next()?;
    let hex_code = parts.next()?;
    let code = u32::from_str_radix(hex_code.trim_start_matches("0x").trim_start_matches("0X"), 16).ok()?;
    let rest_start = main_part.find(hex_code)? + hex_code.len();
    let raw_name = main_part[rest_start..].trim();
    let clean_name = raw_name.split('|').next()?.trim();
    if clean_name.is_empty() {
        return None;
    }
    Some((code, clean_name.to_string()))
}

fn load_curated_setnames() -> HashMap<u32, String> {
    let mut map = HashMap::new();
    for line in BUILTIN_SETNAME_TEXT.lines() {
        if let Some((code, clean)) = parse_setname_line(line) {
            map.insert(code, normalize_dots(&clean));
        }
    }
    map
}

fn build_old_to_new_setname(source_strings_path: Option<&Path>) -> HashMap<String, String> {
    let curated = load_curated_setnames();
    let mut diff = HashMap::new();
    let Some(path) = source_strings_path else {
        return diff;
    };
    let Ok(raw) = fs::read_to_string(path) else {
        return diff;
    };
    let raw = raw.strip_prefix('\u{feff}').unwrap_or(&raw);
    for line in raw.lines() {
        if let Some((code, old_clean)) = parse_setname_line(line) {
            if let Some(new_clean) = curated.get(&code) {
                if &old_clean != new_clean {
                    diff.insert(old_clean, new_clean.clone());
                }
            }
        }
    }
    diff
}

fn is_valid_cards_zip(bytes: &[u8]) -> bool {
    let reader = Cursor::new(bytes);
    let Ok(mut archive) = ZipArchive::new(reader) else {
        return false;
    };
    let has_cards = archive.by_name("cards.json").is_ok();
    has_cards
}

fn format_reqwest_error(err: &reqwest::Error) -> String {
    let mut parts = vec![err.to_string()];
    let mut cur: Option<&(dyn std::error::Error + 'static)> = std::error::Error::source(err);
    while let Some(src) = cur {
        let s = src.to_string();
        if !parts.last().map(|p| p == &s).unwrap_or(false) {
            parts.push(s);
        }
        cur = src.source();
    }
    parts.join(" <- ")
}

fn build_ygocdb_client(connect_secs: u64, read_secs: u64, fresh_conn: bool) -> Result<Client, String> {
    let mut builder = Client::builder()
        .connect_timeout(Duration::from_secs(connect_secs))
        .read_timeout(Duration::from_secs(read_secs))
        .user_agent("Mozilla/5.0 (Windows NT 10.0; Win64; x64)");
    if fresh_conn {
        builder = builder.pool_max_idle_per_host(0);
    }
    builder
        .build()
        .map_err(|e| format!("初始化 HTTP 客户端失败: {e}"))
}

struct LocalCardsZip {
    bytes: Vec<u8>,
    md5: String,
    source_label: String,
    from_cache: bool,
    modified: Option<SystemTime>,
}

fn infer_fallback_label(path: &Path) -> String {
    let raw = path.to_string_lossy();
    if raw.contains("MyCardLibrary") {
        "本机萌卡扩展目录".to_string()
    } else if raw.contains("bundled") || raw.contains("assets") {
        "安装包内置离线库".to_string()
    } else {
        "本地离线库".to_string()
    }
}

fn select_best_local_cards_zip(
    overlays_dir: &Path,
    extra_fallbacks: &[PathBuf],
    remote_md5: Option<&str>,
) -> Option<LocalCardsZip> {
    let cache_zip = overlays_dir.join("cache").join("cards.zip");
    let mut candidates: Vec<(PathBuf, bool, String)> = vec![(cache_zip, true, "本地缓存".to_string())];
    for p in extra_fallbacks {
        if !candidates.iter().any(|(existing, _, _)| existing == p) {
            candidates.push((p.clone(), false, infer_fallback_label(p)));
        }
    }

    let mut best_fallback: Option<LocalCardsZip> = None;
    for (path, from_cache, source_label) in candidates {
        if !path.is_file() {
            continue;
        }
        let Ok(bytes) = fs::read(&path) else {
            continue;
        };
        if !is_valid_cards_zip(&bytes) {
            continue;
        }
        let md5 = format!("{:x}", md5::compute(&bytes));
        let modified = fs::metadata(&path).ok().and_then(|m| m.modified().ok());
        let item = LocalCardsZip {
            bytes,
            md5,
            source_label,
            from_cache,
            modified,
        };
        if let Some(rm) = remote_md5 {
            if item.md5 == rm {
                return Some(item);
            }
        }
        let replace = match &best_fallback {
            None => true,
            Some(prev) => match (item.modified, prev.modified) {
                (Some(a), Some(b)) => a > b || (a == b && item.from_cache && !prev.from_cache),
                (Some(_), None) => true,
                (None, Some(_)) => false,
                (None, None) => item.from_cache && !prev.from_cache,
            },
        };
        if replace {
            best_fallback = Some(item);
        }
    }
    best_fallback
}

async fn fetch_cards_zip_cached(
    overlays_dir: &Path,
    extra_fallbacks: &[PathBuf],
    app: Option<&AppHandle>,
    logger: &AppLogger,
) -> Result<Vec<u8>, String> {
    let cache_dir = overlays_dir.join("cache");
    let _ = fs::create_dir_all(&cache_dir);
    let zip_path = cache_dir.join("cards.zip");
    let md5_path = cache_dir.join("cards.zip.md5");

    emit_overlay(app, "downloading", "正在检查百鸽 (YGOCDB) 卡库更新…", 0, 100);
    let mut remote_md5: Option<String> = None;
    for attempt in 1..=2 {
        if attempt > 1 {
            tokio::time::sleep(Duration::from_millis(400)).await;
        }
        let Ok(client) = build_ygocdb_client(8, 10, attempt > 1) else {
            break;
        };
        match client.get(YGOCDB_MD5_URL).send().await {
            Ok(r) if r.status().is_success() => {
                remote_md5 = r.text().await.ok().and_then(|t| {
                    t.split_whitespace()
                        .next()
                        .map(|s| s.trim().trim_matches('"').trim_matches('\'').to_ascii_lowercase())
                        .filter(|s| !s.is_empty())
                });
                if remote_md5.is_some() {
                    break;
                }
            }
            Ok(r) => logger.warn(format!("百鸽 MD5 探测返回 HTTP {} (第 {attempt}/2 次)", r.status())),
            Err(err) => logger.warn(format!(
                "百鸽 MD5 探测失败 (第 {attempt}/2 次): {}",
                format_reqwest_error(&err)
            )),
        }
    }

    let best_local = select_best_local_cards_zip(overlays_dir, extra_fallbacks, remote_md5.as_deref());
    if let (Some(cand), Some(rm)) = (&best_local, &remote_md5) {
        if &cand.md5 == rm {
            if !cand.from_cache {
                let _ = write_atomic_bytes(&zip_path, &cand.bytes);
                let _ = write_atomic_bytes(&md5_path, cand.md5.as_bytes());
            }
            logger.info(format!(
                "复用{}百鸽 cards.zip (已是最新, md5={rm})",
                cand.source_label
            ));
            return Ok(cand.bytes.clone());
        }
    }

    let delays_ms: [u64; 3] = [0, 600, 1500];
    let mut last_err = String::new();
    for (idx, delay) in delays_ms.iter().enumerate() {
        let attempt = idx + 1;
        if *delay > 0 {
            emit_overlay(
                app,
                "downloading",
                format!("百鸽连接波动，正在第 {attempt}/3 次重试下载 cards.zip…"),
                20,
                100,
            );
            tokio::time::sleep(Duration::from_millis(*delay)).await;
        } else {
            emit_overlay(app, "downloading", "正在下载百鸽 cards.zip…", 20, 100);
        }

        let client = build_ygocdb_client(12, 45, attempt > 1)?;
        match client.get(YGOCDB_ZIP_URL).send().await {
            Ok(resp) if resp.status().is_success() => match resp.bytes().await {
                Ok(raw) => {
                    let bytes = raw.to_vec();
                    if !is_valid_cards_zip(&bytes) {
                        last_err = "响应不是有效的 cards.zip（缺少 cards.json）".to_string();
                        logger.warn(format!("百鸽 cards.zip 校验失败 (第 {attempt}/3 次): {last_err}"));
                        continue;
                    }
                    let actual_md5 = format!("{:x}", md5::compute(&bytes));
                    let _ = write_atomic_bytes(&zip_path, &bytes);
                    let _ = write_atomic_bytes(&md5_path, actual_md5.as_bytes());
                    logger.info(format!(
                        "已更新百鸽 cards.zip ({} 字节, md5={actual_md5})",
                        bytes.len()
                    ));
                    return Ok(bytes);
                }
                Err(err) => {
                    last_err = format!("读取 cards.zip 响应失败: {}", format_reqwest_error(&err));
                    logger.warn(format!("百鸽 cards.zip 读取失败 (第 {attempt}/3 次): {last_err}"));
                }
            },
            Ok(resp) => {
                last_err = format!("HTTP {}", resp.status());
                logger.warn(format!("百鸽 cards.zip 下载返回 {last_err} (第 {attempt}/3 次)"));
            }
            Err(err) => {
                last_err = format_reqwest_error(&err);
                logger.warn(format!("百鸽 cards.zip 网络异常 (第 {attempt}/3 次): {last_err}"));
            }
        }
    }

    if let Some(cand) = best_local {
        if !cand.from_cache {
            let _ = write_atomic_bytes(&zip_path, &cand.bytes);
            let _ = write_atomic_bytes(&md5_path, cand.md5.as_bytes());
        }
        emit_overlay(
            app,
            "downloading",
            format!("百鸽直连受阻，已自动回退使用{}生成简中官译…", cand.source_label),
            35,
            100,
        );
        logger.warn(format!(
            "百鸽 cards.zip 3 次下载均失败 ({last_err})，已回退使用{} (md5={})",
            cand.source_label, cand.md5
        ));
        return Ok(cand.bytes);
    }

    Err(format!(
        "下载百鸽 cards.zip 失败（已重试 3 次，且未找到本地/内置离线库）: {last_err}"
    ))
}

fn parse_ygocdb_zip(zip_bytes: &[u8]) -> Result<YgocdbMapping, String> {
    let reader = Cursor::new(zip_bytes);
    let mut archive = ZipArchive::new(reader).map_err(|e| format!("解析 cards.zip 失败: {e}"))?;
    let mut json_file = archive
        .by_name("cards.json")
        .map_err(|e| format!("cards.zip 中缺少 cards.json: {e}"))?;
    let mut json_raw = String::new();
    json_file
        .read_to_string(&mut json_raw)
        .map_err(|e| format!("读取 cards.json 失败: {e}"))?;

    let items: HashMap<String, YgocdbItem> =
        serde_json::from_str(&json_raw).map_err(|e| format!("解析 cards.json 失败: {e}"))?;

    let mut mapping = YgocdbMapping::default();
    for item in items.into_values() {
        let sc_raw = item
            .sc_name
            .or_else(|| item.text.as_ref().and_then(|t| t.sc_name.clone()))
            .unwrap_or_default();
        let md_raw = item
            .md_name
            .or_else(|| item.text.as_ref().and_then(|t| t.md_name.clone()))
            .unwrap_or_default();
        let cn_raw = item
            .cn_name
            .or_else(|| item.text.as_ref().and_then(|t| t.cn_name.clone()))
            .unwrap_or_default();

        let sc_val = normalize_dots(sc_raw.trim());
        let md_val = normalize_dots(md_raw.trim());
        let cn_val = cn_raw.trim().to_string();

        if let Some(cid) = item.id {
            if !sc_val.is_empty() {
                mapping.id_to_sc.insert(cid, sc_val.clone());
            }
            if !md_val.is_empty() {
                mapping.id_to_md.insert(cid, md_val.clone());
            }
        }
        if !cn_val.is_empty() {
            if !sc_val.is_empty() && sc_val != cn_val {
                mapping.cn_to_sc.insert(cn_val.clone(), sc_val);
            }
            if !md_val.is_empty() && md_val != cn_val {
                mapping.cn_to_md.insert(cn_val, md_val);
            }
        }
    }
    Ok(mapping)
}

#[derive(Debug, Clone)]
struct CardRow {
    id: i64,
    alias: i64,
    ctype: i64,
    atk: i64,
    def: i64,
    level: i64,
    race: i64,
    attribute: i64,
    name: String,
    desc: String,
}

fn is_same_card_variant(base: &CardRow, var: &CardRow) -> bool {
    if base.ctype != var.ctype
        || base.atk != var.atk
        || base.def != var.def
        || base.level != var.level
        || base.race != var.race
        || base.attribute != var.attribute
    {
        return false;
    }
    if var.desc.contains("规则上") && !base.desc.contains("规则上") {
        return false;
    }
    true
}

fn table_columns(conn: &Connection, table: &str) -> Result<Vec<String>, String> {
    let mut stmt = conn
        .prepare(&format!("PRAGMA table_info({table})"))
        .map_err(|e| format!("查询表结构失败 {table}: {e}"))?;
    let cols = stmt
        .query_map([], |row| row.get::<_, String>(1))
        .map_err(|e| format!("读取表列失败 {table}: {e}"))?
        .filter_map(Result::ok)
        .collect();
    Ok(cols)
}

fn merge_cdb_into(target: &mut Connection, src_path: &Path) -> Result<(), String> {
    let src = Connection::open_with_flags(src_path, OpenFlags::SQLITE_OPEN_READ_ONLY)
        .map_err(|e| format!("打开扩展库失败 {}: {e}", src_path.display()))?;
    let tx = target
        .transaction()
        .map_err(|e| format!("开启合并事务失败: {e}"))?;

    for table in ["datas", "texts"] {
        let target_cols = table_columns(&tx, table)?;
        let src_cols: HashSet<String> = table_columns(&src, table)?.into_iter().collect();
        let common: Vec<String> = target_cols
            .into_iter()
            .filter(|c| src_cols.contains(c))
            .collect();
        if !common.iter().any(|c| c == "id") {
            continue;
        }
        let col_list = common
            .iter()
            .map(|c| format!("\"{c}\""))
            .collect::<Vec<_>>()
            .join(", ");
        let placeholders = vec!["?"; common.len()].join(", ");
        let select_sql = format!("SELECT {col_list} FROM {table}");
        let insert_sql = format!("INSERT OR REPLACE INTO {table} ({col_list}) VALUES ({placeholders})");

        let mut select_stmt = src
            .prepare(&select_sql)
            .map_err(|e| format!("准备查询失败 {table}: {e}"))?;
        let mut insert_stmt = tx
            .prepare(&insert_sql)
            .map_err(|e| format!("准备写入失败 {table}: {e}"))?;

        let mut rows = select_stmt
            .query([])
            .map_err(|e| format!("执行查询失败 {table}: {e}"))?;
        while let Some(row) = rows.next().map_err(|e| format!("读取行失败: {e}"))? {
            let mut vals: Vec<Value> = Vec::with_capacity(common.len());
            for idx in 0..common.len() {
                vals.push(row.get::<_, Value>(idx).unwrap_or(Value::Null));
            }
            insert_stmt
                .execute(params_from_iter(vals))
                .map_err(|e| format!("合并写入失败 {table}: {e}"))?;
        }
    }

    tx.commit()
        .map_err(|e| format!("提交合并事务失败: {e}"))?;
    Ok(())
}

fn merge_expansion_dir(target: &mut Connection, dir: &Path, tmp_root: &Path, counter: &mut usize) -> usize {
    if !dir.is_dir() {
        return 0;
    }
    let mut entries: Vec<_> = fs::read_dir(dir)
        .into_iter()
        .flatten()
        .flatten()
        .map(|e| e.path())
        .filter(|p| p.is_file())
        .collect();
    entries.sort_by_key(|p| {
        p.file_name()
            .map(|n| n.to_string_lossy().to_ascii_lowercase())
            .unwrap_or_default()
    });

    let mut merged = 0usize;
    for path in entries {
        let Some(fname) = path.file_name().map(|n| n.to_string_lossy().to_ascii_lowercase()) else {
            continue;
        };
        if fname.ends_with(".cdb") {
            if SKIP_EXPANSION_CDBS.contains(&fname.as_str()) {
                continue;
            }
            if merge_cdb_into(target, &path).is_ok() {
                merged += 1;
            }
        } else if fname.ends_with(".ypk") || fname.ends_with(".zip") {
            if SKIP_EXPANSION_ARCHIVES.contains(&fname.as_str()) {
                continue;
            }
            let Ok(file) = File::open(&path) else {
                continue;
            };
            let Ok(mut zf) = ZipArchive::new(file) else {
                continue;
            };
            for i in 0..zf.len() {
                let Ok(mut entry) = zf.by_index(i) else {
                    continue;
                };
                if entry.is_dir() || !entry.name().to_ascii_lowercase().ends_with(".cdb") {
                    continue;
                }
                let mut raw = Vec::new();
                if entry.read_to_end(&mut raw).is_err() {
                    continue;
                }
                // Switch WAL mode flag in SQLite header to rollback journal so read-only open succeeds.
                if raw.len() >= 20 && raw[18] == 0x02 {
                    raw[18] = 0x01;
                    raw[19] = 0x01;
                }
                *counter += 1;
                let tmp_cdb = tmp_root.join(format!("ext_{counter}.cdb"));
                if fs::write(&tmp_cdb, &raw).is_ok() && merge_cdb_into(target, &tmp_cdb).is_ok() {
                    merged += 1;
                }
            }
        }
    }
    merged
}

fn apply_sc_translation(
    cdb_path: &Path,
    mapping: &YgocdbMapping,
    old_to_new_setname: &HashMap<String, String>,
) -> Result<(usize, usize), String> {
    let mut conn =
        Connection::open(cdb_path).map_err(|e| format!("打开数据库失败 {}: {e}", cdb_path.display()))?;

    let rows: Vec<CardRow> = {
        let mut stmt = conn
            .prepare(
                "SELECT d.id, d.alias, d.type, d.atk, d.def, d.level, d.race, d.attribute, t.name, t.desc
                 FROM datas d JOIN texts t ON d.id = t.id",
            )
            .map_err(|e| format!("查询卡片列表失败: {e}"))?;
        let iter = stmt
            .query_map([], |row| {
                Ok(CardRow {
                    id: row.get::<_, i64>(0).unwrap_or(0),
                    alias: row.get::<_, i64>(1).unwrap_or(0),
                    ctype: row.get::<_, i64>(2).unwrap_or(0),
                    atk: row.get::<_, i64>(3).unwrap_or(0),
                    def: row.get::<_, i64>(4).unwrap_or(0),
                    level: row.get::<_, i64>(5).unwrap_or(0),
                    race: row.get::<_, i64>(6).unwrap_or(0),
                    attribute: row.get::<_, i64>(7).unwrap_or(0),
                    name: row.get::<_, Option<String>>(8).unwrap_or(None).unwrap_or_default(),
                    desc: row.get::<_, Option<String>>(9).unwrap_or(None).unwrap_or_default(),
                })
            })
            .map_err(|e| format!("迭代卡片失败: {e}"))?;
        iter.filter_map(Result::ok).collect()
    };

    let row_by_id: HashMap<i64, &CardRow> = rows.iter().map(|r| (r.id, r)).collect();
    let orig_name: HashMap<i64, String> = rows
        .iter()
        .map(|r| (r.id, r.name.trim().to_string()))
        .collect();

    let mut groups: HashMap<i64, Vec<i64>> = HashMap::new();
    for r in &rows {
        let root_id = if r.alias != 0 {
            match row_by_id.get(&r.alias) {
                Some(base) if is_same_card_variant(base, r) => r.alias,
                _ => r.id,
            }
        } else {
            r.id
        };
        let list = groups.entry(root_id).or_default();
        if !list.contains(&root_id) {
            list.insert(0, root_id);
        }
        if !list.contains(&r.id) {
            list.push(r.id);
        }
    }

    let mut old_to_new_card: HashMap<String, String> = HashMap::new();
    for (k, v) in &mapping.cn_to_md {
        old_to_new_card.insert(k.clone(), v.clone());
    }
    for (k, v) in &mapping.cn_to_sc {
        old_to_new_card.insert(k.clone(), v.clone());
    }

    let mut resolved_names: HashMap<i64, String> = HashMap::new();
    for (root_id, members) in &groups {
        let base_old = orig_name.get(root_id).map(String::as_str).unwrap_or("");
        let mut chosen: Option<String> = None;

        // Tier 1: SC official name
        for m in members {
            let m_old = orig_name.get(m).map(String::as_str).unwrap_or("");
            if let Some(sc) = mapping.id_to_sc.get(m) {
                chosen = Some(sc.clone());
                break;
            }
            if !m_old.is_empty() {
                if let Some(sc) = mapping.cn_to_sc.get(m_old) {
                    chosen = Some(sc.clone());
                    break;
                }
            }
        }

        // Tier 2: Variant card already carrying a newer translated name
        if chosen.is_none() && members.len() > 1 {
            for m in members {
                if m != root_id {
                    let var_name = orig_name.get(m).map(String::as_str).unwrap_or("");
                    if !var_name.is_empty() && var_name != base_old {
                        chosen = Some(var_name.to_string());
                        break;
                    }
                }
            }
        }

        // Tier 3: Master Duel official name
        if chosen.is_none() {
            for m in members {
                let m_old = orig_name.get(m).map(String::as_str).unwrap_or("");
                if let Some(md) = mapping.id_to_md.get(m) {
                    chosen = Some(md.clone());
                    break;
                }
                if !m_old.is_empty() {
                    if let Some(md) = mapping.cn_to_md.get(m_old) {
                        chosen = Some(md.clone());
                        break;
                    }
                }
            }
        }

        if let Some(name) = chosen {
            let norm = normalize_dots(&name);
            for m in members {
                resolved_names.insert(*m, norm.clone());
                if let Some(m_old) = orig_name.get(m) {
                    if !m_old.is_empty() && m_old != &norm {
                        old_to_new_card.insert(m_old.clone(), norm.clone());
                    }
                }
            }
        }
    }

    for r in &rows {
        if !resolved_names.contains_key(&r.id) {
            if let Some(m_old) = orig_name.get(&r.id) {
                if let Some(mapped) = old_to_new_card.get(m_old) {
                    resolved_names.insert(r.id, mapped.clone());
                }
            }
        }
    }

    let mut quote_map = old_to_new_card;
    for (k, v) in old_to_new_setname {
        quote_map.insert(k.clone(), v.clone());
    }
    let quote_re = Regex::new(r"「([^」]+)」").map_err(|e| format!("正则编译失败: {e}"))?;

    let mut name_changed = 0usize;
    let mut desc_changed = 0usize;
    let mut updates: Vec<(String, String, i64)> = Vec::new();

    for r in &rows {
        let target_name = normalize_dots(resolved_names.get(&r.id).unwrap_or(&r.name));
        let mut target_desc = r.desc.clone();
        if target_desc.contains('「') {
            target_desc = quote_re
                .replace_all(&target_desc, |caps: &regex::Captures| {
                    let inner = &caps[1];
                    if let Some(rep) = quote_map.get(inner) {
                        format!("「{rep}」")
                    } else {
                        caps[0].to_string()
                    }
                })
                .into_owned();
        }
        target_desc = normalize_dots(&target_desc);

        let n_diff = target_name != r.name;
        let d_diff = target_desc != r.desc;
        if n_diff {
            name_changed += 1;
        }
        if d_diff {
            desc_changed += 1;
        }
        if n_diff || d_diff {
            updates.push((target_name, target_desc, r.id));
        }
    }

    let tx = conn.transaction().map_err(|e| format!("开启更新事务失败: {e}"))?;
    {
        let mut stmt = tx
            .prepare("UPDATE texts SET name = ?1, desc = ?2 WHERE id = ?3")
            .map_err(|e| format!("准备更新语句失败: {e}"))?;
        for (n, d, id) in updates {
            stmt.execute(params![n, d, id])
                .map_err(|e| format!("更新卡片 {id} 失败: {e}"))?;
        }
    }
    tx.commit().map_err(|e| format!("提交简中译名事务失败: {e}"))?;
    Ok((name_changed, desc_changed))
}

pub fn sc_overlay_is_ready(overlays_dir: &Path) -> bool {
    overlays_dir.join("sc_official").join("sc_official.cdb").is_file()
}

/// Self-heal any previously generated `sc_official/strings.conf` and `sc_official.cdb`
/// that contained literal `\t` suffixes from the old escaped setnames table.
pub fn repair_polluted_sc_overlay_if_needed(overlays_dir: &Path, logger: &AppLogger) {
    let out_dir = overlays_dir.join("sc_official");
    let strings_path = out_dir.join("strings.conf");
    let needs_strings_fix = fs::read_to_string(&strings_path)
        .map(|s| s.contains("\\t"))
        .unwrap_or(false);
    if needs_strings_fix {
        let fixed = normalize_setname_file_text(BUILTIN_SETNAME_TEXT);
        if write_atomic_bytes(&strings_path, fixed.as_bytes()).is_ok() {
            logger.info("已自动修复简中覆写层 strings.conf 中的字面量 \\t 字段注释");
        }
    }

    let cdb_path = out_dir.join("sc_official.cdb");
    if !cdb_path.is_file() {
        return;
    }
    let Ok(mut conn) = Connection::open(&cdb_path) else {
        return;
    };
    let polluted_rows: Vec<(i64, String)> = {
        let Ok(mut stmt) = conn.prepare("SELECT id, desc FROM texts WHERE desc LIKE '%\\t%'") else {
            return;
        };
        let Ok(iter) = stmt.query_map([], |r| Ok((r.get::<_, i64>(0)?, r.get::<_, String>(1)?))) else {
            return;
        };
        iter.flatten().collect()
    };
    if polluted_rows.is_empty() {
        return;
    }
    let Ok(re) = Regex::new(r"「([^」\r\n]+?)\\t[^」\r\n]*」") else {
        return;
    };
    let mut updates = Vec::new();
    for (id, desc) in polluted_rows {
        let cleaned = re.replace_all(&desc, "「$1」").into_owned();
        if cleaned != desc {
            updates.push((cleaned, id));
        }
    }
    if updates.is_empty() {
        return;
    }
    if let Ok(tx) = conn.transaction() {
        let count = updates.len();
        {
            if let Ok(mut stmt) = tx.prepare("UPDATE texts SET desc = ?1 WHERE id = ?2") {
                for (desc, id) in updates {
                    let _ = stmt.execute(params![desc, id]);
                }
            }
        }
        if tx.commit().is_ok() {
            logger.info(format!(
                "已自动清理 sc_official.cdb 中 {count} 条含 \\t 残留的卡片文本"
            ));
        }
    };
}

pub async fn update_sc_overlay(
    official_snapshot: &Path,
    prerelease_snapshot: Option<&Path>,
    overlays_dir: &Path,
    extra_fallbacks: &[PathBuf],
    app: Option<&AppHandle>,
    logger: &AppLogger,
) -> Result<ScOverlayReport, String> {
    let source_cdb = official_snapshot.join("cards.cdb");
    if !source_cdb.is_file() {
        return Err("尚未找到官方 cards.cdb，请先同步 MyCard 游戏资源。".to_string());
    }

    let zip_bytes = fetch_cards_zip_cached(overlays_dir, extra_fallbacks, app, logger).await?;
    let out_dir = overlays_dir.join("sc_official");
    fs::create_dir_all(&out_dir).map_err(|e| format!("创建简中覆写目录失败: {e}"))?;

    emit_overlay(app, "parsing", "正在解析百鸽简中/MD 官方译名映射…", 45, 100);
    let mapping = tokio::task::spawn_blocking(move || parse_ygocdb_zip(&zip_bytes))
        .await
        .map_err(|e| format!("解析线程异常: {e}"))??;

    let strings_src = official_snapshot.join("strings.conf");
    let old_to_new_setname = build_old_to_new_setname(if strings_src.is_file() {
        Some(&strings_src)
    } else {
        None
    });

    let out_strings = normalize_setname_file_text(BUILTIN_SETNAME_TEXT);
    write_atomic_bytes(&out_dir.join("strings.conf"), out_strings.as_bytes())?;

    emit_overlay(app, "merging", "正在合并扩展库并同步简中官方译名…", 70, 100);
    let tmp_cdb = out_dir.join("sc_official.cdb.tmp");
    let final_cdb = out_dir.join("sc_official.cdb");
    let official_exp = official_snapshot.join("expansions");
    let pre_dir = prerelease_snapshot.map(|p| p.to_path_buf());
    let tmp_root = overlays_dir.join("cache").join("sc_merge_tmp");

    let (merged_sources, name_changed, desc_changed) = tokio::task::spawn_blocking(move || {
        fs::copy(&source_cdb, &tmp_cdb)
            .map_err(|e| format!("复制 cards.cdb 至暂存库失败: {e}"))?;
        let _ = fs::remove_dir_all(&tmp_root);
        let _ = fs::create_dir_all(&tmp_root);

        let mut counter = 0usize;
        let mut merged = 0usize;
        {
            let mut conn = Connection::open(&tmp_cdb)
                .map_err(|e| format!("打开暂存数据库失败: {e}"))?;
            merged += merge_expansion_dir(&mut conn, &official_exp, &tmp_root, &mut counter);
            if let Some(pre) = &pre_dir {
                merged += merge_expansion_dir(&mut conn, pre, &tmp_root, &mut counter);
            }
        }
        let _ = fs::remove_dir_all(&tmp_root);

        let (nc, dc) = apply_sc_translation(&tmp_cdb, &mapping, &old_to_new_setname)?;
        #[cfg(windows)]
        {
            if final_cdb.exists() {
                let _ = fs::remove_file(&final_cdb);
            }
        }
        fs::rename(&tmp_cdb, &final_cdb)
            .map_err(|e| format!("原子提交 sc_official.cdb 失败: {e}"))?;
        Ok::<(usize, usize, usize), String>((merged, nc, dc))
    })
    .await
    .map_err(|e| format!("生成简中译名库异常: {e}"))??;

    let report = ScOverlayReport {
        merged_sources,
        name_changed,
        desc_changed,
        updated_at: Local::now().to_rfc3339(),
    };
    logger.info(format!(
        "简中官译覆写更新完成: 合并 {merged_sources} 个扩展库, 卡名更新 {name_changed}, 文本更新 {desc_changed}"
    ));
    emit_overlay(
        app,
        "done",
        format!("简中官译已更新（卡名 +{name_changed}，文本 +{desc_changed}）"),
        100,
        100,
    );
    Ok(report)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn normalize_dots_and_setname_parsing() {
        assert_eq!(normalize_dots("E・HERO ･ test‧x"), "E·HERO · test·x");
        assert_eq!(
            parse_setname_line("!setname 0x3008 元素－英雄\tE・HERO"),
            Some((0x3008, "元素－英雄".to_string()))
        );
        let text = normalize_setname_file_text("!setname 0x1 正义盟军・测试\tA・O・J");
        assert!(text.contains("正义盟军·测试\tA・O・J"));
    }

    #[test]
    fn sc_overlay_three_tier_and_quote_replacement() {
        let dir = std::env::temp_dir().join(format!("htmod_sc_test_{}", std::process::id()));
        let _ = fs::remove_dir_all(&dir);
        fs::create_dir_all(&dir).unwrap();
        let cdb = dir.join("test.cdb");
        let conn = Connection::open(&cdb).unwrap();
        conn.execute_batch(
            "CREATE TABLE datas (id INTEGER PRIMARY KEY, alias INTEGER, type INTEGER, atk INTEGER, def INTEGER, level INTEGER, race INTEGER, attribute INTEGER);
             CREATE TABLE texts (id INTEGER PRIMARY KEY, name TEXT, desc TEXT);
             INSERT INTO datas VALUES (100, 0, 17, 3000, 2500, 8, 8192, 16);
             INSERT INTO datas VALUES (101, 100, 17, 3000, 2500, 8, 8192, 16);
             INSERT INTO datas VALUES (200, 0, 2, 0, 0, 0, 0, 0);
             INSERT INTO texts VALUES (100, '旧青眼', '召唤「旧青眼」。');
             INSERT INTO texts VALUES (101, '旧青眼', '异画');
             INSERT INTO texts VALUES (200, '旧魔法', '配合「旧字段」使用');",
        )
        .unwrap();
        drop(conn);

        let mut mapping = YgocdbMapping::default();
        mapping.id_to_sc.insert(101, "青眼・白龙".to_string());
        mapping.id_to_md.insert(100, "错误MD覆盖".to_string());
        let mut setmap = HashMap::new();
        setmap.insert("旧字段".to_string(), "新字段".to_string());

        let (nc, dc) = apply_sc_translation(&cdb, &mapping, &setmap).unwrap();
        assert_eq!(nc, 2);
        assert_eq!(dc, 2);

        let conn = Connection::open(&cdb).unwrap();
        let n100: String = conn.query_row("SELECT name FROM texts WHERE id = 100", [], |r| r.get(0)).unwrap();
        let d100: String = conn.query_row("SELECT desc FROM texts WHERE id = 100", [], |r| r.get(0)).unwrap();
        let d200: String = conn.query_row("SELECT desc FROM texts WHERE id = 200", [], |r| r.get(0)).unwrap();
        assert_eq!(n100, "青眼·白龙");
        assert_eq!(d100, "召唤「青眼·白龙」。");
        assert_eq!(d200, "配合「新字段」使用");

        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn cards_zip_validation_and_fallback_selection() {
        use std::io::Write;
        use zip::write::SimpleFileOptions;
        use zip::ZipWriter;

        fn make_zip(payload: &str) -> Vec<u8> {
            let mut buf = Vec::new();
            {
                let mut zw = ZipWriter::new(Cursor::new(&mut buf));
                zw.start_file("cards.json", SimpleFileOptions::default()).unwrap();
                zw.write_all(payload.as_bytes()).unwrap();
                zw.finish().unwrap();
            }
            buf
        }

        let dir = std::env::temp_dir().join(format!("htmod_cards_zip_fb_test_{}", std::process::id()));
        let _ = fs::remove_dir_all(&dir);
        let overlays = dir.join("overlays");
        let cache_dir = overlays.join("cache");
        let bundled_assets = dir.join("bundled").join("assets");
        let mycard_exp = dir.join("MyCardLibrary").join("ygopro").join("expansions");
        fs::create_dir_all(&cache_dir).unwrap();
        fs::create_dir_all(&bundled_assets).unwrap();
        fs::create_dir_all(&mycard_exp).unwrap();

        // Corrupt cache should be skipped in favor of valid fallback.
        fs::write(cache_dir.join("cards.zip"), b"not-a-zip").unwrap();
        let bundled_bytes = make_zip(r#"{"1":{"id":1,"sc_name":"A"}}"#);
        let bundled_md5 = format!("{:x}", md5::compute(&bundled_bytes));
        let bundled_path = bundled_assets.join("cards.zip");
        fs::write(&bundled_path, &bundled_bytes).unwrap();

        let mycard_bytes = make_zip(r#"{"2":{"id":2,"sc_name":"B"}}"#);
        let mycard_md5 = format!("{:x}", md5::compute(&mycard_bytes));
        let mycard_path = mycard_exp.join("cards.zip");
        fs::write(&mycard_path, &mycard_bytes).unwrap();

        let fallbacks = vec![bundled_path, mycard_path];

        // Exact remote_md5 match wins even if not first candidate.
        let picked_match = select_best_local_cards_zip(&overlays, &fallbacks, Some(&mycard_md5)).unwrap();
        assert_eq!(picked_match.md5, mycard_md5);
        assert!(!picked_match.from_cache);
        assert_eq!(picked_match.source_label, "本机萌卡扩展目录");

        // Without remote_md5, returns a valid fallback and skips the corrupt cache.
        let picked_any = select_best_local_cards_zip(&overlays, &fallbacks, None).unwrap();
        assert!(picked_any.md5 == bundled_md5 || picked_any.md5 == mycard_md5);
        assert!(is_valid_cards_zip(&picked_any.bytes));
        assert!(!is_valid_cards_zip(b"not-a-zip"));

        let _ = fs::remove_dir_all(&dir);
    }
}
