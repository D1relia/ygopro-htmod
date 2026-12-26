use chrono::{DateTime, Local};
use rusqlite::{Connection, OpenFlags};
use serde::{Deserialize, Serialize};
use std::collections::HashMap;
use std::fs;
use std::path::{Component, Path, PathBuf};
use walkdir::WalkDir;

#[derive(Debug, Clone, Serialize)]
pub struct DeckSummary {
    pub name: String,
    pub category: String,
    pub rel_path: String,
    pub main_count: usize,
    pub extra_count: usize,
    pub side_count: usize,
    pub modified_at: String,
}

#[derive(Debug, Clone, Serialize)]
pub struct DeckCardEntry {
    pub id: u32,
    pub name: String,
    pub count: usize,
}

#[derive(Debug, Clone, Serialize)]
pub struct DeckCardsDetail {
    pub rel_path: String,
    pub main_count: usize,
    pub extra_count: usize,
    pub side_count: usize,
    pub main_cards: Vec<DeckCardEntry>,
}

#[derive(Debug, Clone)]
pub struct Banlist {
    pub title: String,
    pub limits: HashMap<u32, u8>,
}

#[derive(Debug, Clone, Serialize)]
pub struct DeckValidationIssue {
    pub card_id: Option<u32>,
    pub card_name: Option<String>,
    pub count: Option<usize>,
    pub limit: Option<u8>,
    pub message: String,
}

#[derive(Debug, Clone, Serialize)]
pub struct DeckValidationResult {
    pub valid: bool,
    pub lflist_title: String,
    pub available_lflists: Vec<String>,
    pub main_count: usize,
    pub extra_count: usize,
    pub side_count: usize,
    pub issues: Vec<DeckValidationIssue>,
}

pub const MYCARD_REPLAY_CATEGORY: &str = "MyCard匹配";

#[derive(Debug, Clone, Serialize)]
pub struct ReplaySummary {
    pub name: String,
    pub file_name: String,
    pub category: String,
    pub rel_path: String,
    pub size_bytes: u64,
    pub modified_ms: u64,
    pub modified_at: String,
}

#[derive(Debug, Clone, Deserialize)]
pub struct SrvproRoomOptions {
    pub mode: String, // "M" | "S" | "T"
    #[serde(default)]
    pub rule_ot: Option<String>, // "OCG" | "TCG" | "OT" | ""
    #[serde(default)]
    pub start_lp: Option<u32>,
    #[serde(default)]
    pub start_hand: Option<u8>,
    #[serde(default)]
    pub draw_count: Option<u8>,
    #[serde(default)]
    pub time_limit: Option<u16>,
    #[serde(default)]
    pub no_check_deck: bool,
    #[serde(default)]
    pub no_shuffle_deck: bool,
    #[serde(default)]
    pub no_watch: bool,
    #[serde(default)]
    pub no_banlist: bool,
    #[serde(default)]
    pub room_name: String,
    #[serde(default)]
    pub ai_bot: Option<String>,
}

fn is_safe_rel_file(rel: &str) -> bool {
    if rel.is_empty() || rel.contains('\0') || rel.contains(':') {
        return false;
    }
    let norm = rel.replace('\\', "/");
    if norm.starts_with('/') {
        return false;
    }
    let mut has_normal = false;
    for comp in Path::new(&norm).components() {
        match comp {
            Component::Normal(_) => has_normal = true,
            _ => return false,
        }
    }
    has_normal
}

fn parse_ydk_sections(content: &str) -> (Vec<u32>, Vec<u32>, Vec<u32>) {
    let mut main = Vec::new();
    let mut extra = Vec::new();
    let mut side = Vec::new();
    let mut section = 0u8; // 1=main, 2=extra, 3=side

    for raw in content.lines() {
        let line = raw.trim().trim_start_matches('\u{feff}');
        if line.is_empty() {
            continue;
        }
        if line.starts_with("#main") {
            section = 1;
            continue;
        }
        if line.starts_with("#extra") {
            section = 2;
            continue;
        }
        if line.starts_with("!side") {
            section = 3;
            continue;
        }
        if line.starts_with('#') || line.starts_with('!') {
            continue;
        }
        if let Ok(id) = line.parse::<u32>() {
            if id > 0 {
                match section {
                    1 => main.push(id),
                    2 => extra.push(id),
                    3 => side.push(id),
                    _ => {}
                }
            }
        }
    }
    (main, extra, side)
}

fn format_modified(meta: &fs::Metadata) -> (u64, String) {
    let Ok(sys) = meta.modified() else {
        return (0, String::new());
    };
    let ms = sys
        .duration_since(std::time::UNIX_EPOCH)
        .map(|d| d.as_millis() as u64)
        .unwrap_or(0);
    let dt: DateTime<Local> = sys.into();
    (ms, dt.format("%Y-%m-%d %H:%M").to_string())
}

pub fn list_local_decks(userdata_dir: &Path) -> Vec<DeckSummary> {
    let deck_root = userdata_dir.join("deck");
    if !deck_root.is_dir() {
        return Vec::new();
    }
    let mut decks = Vec::new();
    for entry in WalkDir::new(&deck_root).into_iter().flatten() {
        if !entry.file_type().is_file() {
            continue;
        }
        let path = entry.path();
        let is_ydk = path
            .extension()
            .and_then(|e| e.to_str())
            .map(|e| e.eq_ignore_ascii_case("ydk"))
            .unwrap_or(false);
        if !is_ydk {
            continue;
        }
        let Ok(rel) = path.strip_prefix(&deck_root) else {
            continue;
        };
        let rel_str = rel.to_string_lossy().replace('\\', "/");
        let (category, file_name) = match rel_str.rsplit_once('/') {
            Some((cat, fname)) => (cat.to_string(), fname.to_string()),
            None => (String::new(), rel_str.clone()),
        };
        let name = file_name
            .strip_suffix(".ydk")
            .or_else(|| file_name.strip_suffix(".YDK"))
            .unwrap_or(&file_name)
            .to_string();

        let (main, extra, side) = fs::read_to_string(path)
            .map(|t| parse_ydk_sections(&t))
            .unwrap_or_default();
        let (_, modified_at) = entry
            .metadata()
            .map(|m| format_modified(&m))
            .unwrap_or((0, String::new()));

        decks.push(DeckSummary {
            name,
            category,
            rel_path: rel_str,
            main_count: main.len(),
            extra_count: extra.len(),
            side_count: side.len(),
            modified_at,
        });
    }
    decks.sort_by(|a, b| {
        a.category
            .to_lowercase()
            .cmp(&b.category.to_lowercase())
            .then_with(|| a.name.to_lowercase().cmp(&b.name.to_lowercase()))
    });
    decks
}

pub fn parse_lflist_conf(text: &str) -> Vec<Banlist> {
    let mut lists: Vec<Banlist> = Vec::new();
    for raw in text.lines() {
        let line = raw.trim().trim_start_matches('\u{feff}');
        if line.is_empty() || line.starts_with('#') || line.starts_with('$') {
            continue;
        }
        if let Some(title) = line.strip_prefix('!') {
            let trimmed = title.trim();
            if !trimmed.is_empty() {
                lists.push(Banlist {
                    title: trimmed.to_string(),
                    limits: HashMap::new(),
                });
            }
            continue;
        }
        let Some(current) = lists.last_mut() else {
            continue;
        };
        let mut parts = line.split_whitespace();
        let (Some(id_s), Some(lim_s)) = (parts.next(), parts.next()) else {
            continue;
        };
        if let (Ok(id), Ok(lim)) = (id_s.parse::<u32>(), lim_s.parse::<u8>()) {
            if lim <= 3 {
                current.limits.insert(id, lim);
            }
        }
    }
    lists
}

fn load_card_alias_and_names(
    cdb_paths: &[PathBuf],
) -> (HashMap<u32, u32>, HashMap<u32, String>) {
    let mut aliases: HashMap<u32, u32> = HashMap::new();
    let mut names: HashMap<u32, String> = HashMap::new();
    for path in cdb_paths {
        if !path.is_file() {
            continue;
        }
        let Ok(conn) = Connection::open_with_flags(path, OpenFlags::SQLITE_OPEN_READ_ONLY) else {
            continue;
        };
        if let Ok(mut stmt) = conn.prepare("SELECT id, alias FROM datas") {
            if let Ok(rows) = stmt.query_map([], |r| Ok((r.get::<_, i64>(0)?, r.get::<_, i64>(1)?))) {
                for row in rows.flatten() {
                    if row.0 > 0 {
                        if row.1 > 0 {
                            aliases.insert(row.0 as u32, row.1 as u32);
                        } else {
                            aliases.remove(&(row.0 as u32));
                        }
                    }
                }
            }
        }
        if let Ok(mut stmt) = conn.prepare("SELECT id, name FROM texts") {
            if let Ok(rows) = stmt.query_map([], |r| Ok((r.get::<_, i64>(0)?, r.get::<_, Option<String>>(1)?))) {
                for row in rows.flatten() {
                    if row.0 > 0 {
                        if let Some(n) = row.1 {
                            if !n.trim().is_empty() {
                                names.insert(row.0 as u32, n.trim().to_string());
                            }
                        }
                    }
                }
            }
        };
    }
    (aliases, names)
}

#[allow(clippy::too_many_arguments)]
pub fn validate_deck_legality(
    userdata_dir: &Path,
    official_snapshot: &Path,
    prerelease_snapshot: Option<&Path>,
    overlays_dir: &Path,
    enable_sc_official: bool,
    rel_path: &str,
    lflist_title: Option<&str>,
) -> Result<DeckValidationResult, String> {
    if !is_safe_rel_file(rel_path) {
        return Err("非法的卡组路径。".to_string());
    }
    let deck_path = userdata_dir.join("deck").join(rel_path);
    let content = fs::read_to_string(&deck_path)
        .map_err(|e| format!("读取卡组文件失败 {}: {e}", deck_path.display()))?;
    let (main, extra, side) = parse_ydk_sections(&content);

    let lflist_text = fs::read_to_string(official_snapshot.join("lflist.conf")).unwrap_or_default();
    let lists = parse_lflist_conf(&lflist_text);
    let available_lflists: Vec<String> = lists.iter().map(|l| l.title.clone()).collect();
    let selected = lflist_title
        .and_then(|t| lists.iter().find(|l| l.title == t))
        .or_else(|| lists.first());

    let mut cdb_paths = vec![official_snapshot.join("cards.cdb")];
    if let Some(pre) = prerelease_snapshot {
        if pre.is_dir() {
            for e in fs::read_dir(pre).into_iter().flatten().flatten() {
                let p = e.path();
                if p.extension()
                    .and_then(|x| x.to_str())
                    .map(|x| x.eq_ignore_ascii_case("cdb"))
                    .unwrap_or(false)
                {
                    cdb_paths.push(p);
                }
            }
        }
    }
    if enable_sc_official {
        let sc = overlays_dir.join("sc_official").join("sc_official.cdb");
        if sc.is_file() {
            cdb_paths.push(sc);
        }
    }
    let (aliases, names) = load_card_alias_and_names(&cdb_paths);

    validate_parsed_deck(
        &main,
        &extra,
        &side,
        selected,
        available_lflists,
        &aliases,
        &names,
    )
}

pub fn get_deck_cards(
    userdata_dir: &Path,
    official_snapshot: &Path,
    prerelease_snapshot: Option<&Path>,
    overlays_dir: &Path,
    enable_sc_official: bool,
    rel_path: &str,
) -> Result<DeckCardsDetail, String> {
    if !is_safe_rel_file(rel_path) {
        return Err("非法的卡组路径。".to_string());
    }
    let deck_path = userdata_dir.join("deck").join(rel_path);
    let content = fs::read_to_string(&deck_path)
        .map_err(|e| format!("读取卡组文件失败 {}: {e}", deck_path.display()))?;
    let (main, extra, side) = parse_ydk_sections(&content);

    let mut cdb_paths = vec![official_snapshot.join("cards.cdb")];
    if let Some(pre) = prerelease_snapshot {
        if pre.is_dir() {
            for e in fs::read_dir(pre).into_iter().flatten().flatten() {
                let p = e.path();
                if p.extension()
                    .and_then(|x| x.to_str())
                    .map(|x| x.eq_ignore_ascii_case("cdb"))
                    .unwrap_or(false)
                {
                    cdb_paths.push(p);
                }
            }
        }
    }
    if enable_sc_official {
        let sc = overlays_dir.join("sc_official").join("sc_official.cdb");
        if sc.is_file() {
            cdb_paths.push(sc);
        }
    }
    let (_aliases, names) = load_card_alias_and_names(&cdb_paths);

    let mut order: Vec<u32> = Vec::new();
    let mut counts: HashMap<u32, usize> = HashMap::new();
    for &id in &main {
        let entry = counts.entry(id).or_insert_with(|| {
            order.push(id);
            0
        });
        *entry += 1;
    }
    let main_cards = order
        .into_iter()
        .map(|id| DeckCardEntry {
            id,
            name: names
                .get(&id)
                .cloned()
                .unwrap_or_else(|| format!("#{id}")),
            count: *counts.get(&id).unwrap_or(&1),
        })
        .collect();

    Ok(DeckCardsDetail {
        rel_path: rel_path.to_string(),
        main_count: main.len(),
        extra_count: extra.len(),
        side_count: side.len(),
        main_cards,
    })
}

fn validate_parsed_deck(
    main: &[u32],
    extra: &[u32],
    side: &[u32],
    banlist: Option<&Banlist>,
    available_lflists: Vec<String>,
    aliases: &HashMap<u32, u32>,
    names: &HashMap<u32, String>,
) -> Result<DeckValidationResult, String> {
    let mut issues = Vec::new();
    if main.len() < 40 || main.len() > 60 {
        issues.push(DeckValidationIssue {
            card_id: None,
            card_name: None,
            count: Some(main.len()),
            limit: None,
            message: format!("主卡组数量需在 40–60 张之间（当前 {} 张）", main.len()),
        });
    }
    if extra.len() > 15 {
        issues.push(DeckValidationIssue {
            card_id: None,
            card_name: None,
            count: Some(extra.len()),
            limit: Some(15),
            message: format!("额外卡组不能超过 15 张（当前 {} 张）", extra.len()),
        });
    }
    if side.len() > 15 {
        issues.push(DeckValidationIssue {
            card_id: None,
            card_name: None,
            count: Some(side.len()),
            limit: Some(15),
            message: format!("副卡组不能超过 15 张（当前 {} 张）", side.len()),
        });
    }

    let mut counts: HashMap<u32, (usize, u32)> = HashMap::new();
    for &cid in main.iter().chain(extra.iter()).chain(side.iter()) {
        let canonical = aliases.get(&cid).copied().filter(|&a| a != 0).unwrap_or(cid);
        let entry = counts.entry(canonical).or_insert((0, cid));
        entry.0 += 1;
    }

    let mut keys: Vec<u32> = counts.keys().copied().collect();
    keys.sort_unstable();

    for canonical in keys {
        let (cnt, sample_id) = counts[&canonical];
        let mut limit: u8 = 3;
        if let Some(bl) = banlist {
            if let Some(&l) = bl.limits.get(&canonical) {
                limit = limit.min(l);
            }
            if let Some(&l) = bl.limits.get(&sample_id) {
                limit = limit.min(l);
            }
        }
        if cnt > limit as usize {
            let cname = names
                .get(&canonical)
                .or_else(|| names.get(&sample_id))
                .cloned()
                .unwrap_or_else(|| format!("#{canonical}"));
            let label = match limit {
                0 => "禁止卡",
                1 => "限制卡",
                2 => "准限制卡",
                _ => "同名上限",
            };
            issues.push(DeckValidationIssue {
                card_id: Some(canonical),
                card_name: Some(cname.clone()),
                count: Some(cnt),
                limit: Some(limit),
                message: format!("{cname}（{label}）：限制 {limit} 张，当前 {cnt} 张"),
            });
        }
    }

    Ok(DeckValidationResult {
        valid: issues.is_empty(),
        lflist_title: banlist.map(|b| b.title.clone()).unwrap_or_else(|| "无禁卡表".to_string()),
        available_lflists,
        main_count: main.len(),
        extra_count: extra.len(),
        side_count: side.len(),
        issues,
    })
}

pub fn list_local_replays(userdata_dir: &Path) -> Vec<ReplaySummary> {
    let replay_dir = userdata_dir.join("replay");
    if !replay_dir.is_dir() {
        return Vec::new();
    }
    let mut list = Vec::new();
    for entry in WalkDir::new(&replay_dir).max_depth(2).into_iter().flatten() {
        if !entry.file_type().is_file() {
            continue;
        }
        let path = entry.path();
        let ext = path
            .extension()
            .and_then(|e| e.to_str())
            .map(|e| e.to_ascii_lowercase())
            .unwrap_or_default();
        if ext != "yrp" && ext != "yrp2" {
            continue;
        }
        let Ok(rel) = path.strip_prefix(&replay_dir) else {
            continue;
        };
        let rel_path = rel.to_string_lossy().replace('\\', "/");
        let category = rel
            .parent()
            .and_then(|p| {
                let s = p.to_string_lossy().replace('\\', "/");
                if s.is_empty() {
                    None
                } else {
                    Some(s)
                }
            })
            .unwrap_or_default();
        let file_name = entry.file_name().to_string_lossy().to_string();
        let name = path
            .file_stem()
            .map(|s| s.to_string_lossy().to_string())
            .unwrap_or_else(|| file_name.clone());
        let meta = entry.metadata().ok();
        let size_bytes = meta.as_ref().map(|m| m.len()).unwrap_or(0);
        let (modified_ms, modified_at) = meta
            .as_ref()
            .map(format_modified)
            .unwrap_or((0, String::new()));

        list.push(ReplaySummary {
            name,
            file_name,
            category,
            rel_path,
            size_bytes,
            modified_ms,
            modified_at,
        });
    }
    list.sort_by(|a, b| b.modified_ms.cmp(&a.modified_ms));
    list
}

pub fn delete_local_decks(userdata_dir: &Path, rel_paths: &[String]) -> Result<usize, String> {
    let deck_root = userdata_dir.join("deck");
    let mut deleted = 0usize;
    for rel in rel_paths {
        if !is_safe_rel_file(rel) {
            return Err(format!("非法的卡组路径: {rel}"));
        }
        let path = deck_root.join(rel);
        let is_ydk = path
            .extension()
            .and_then(|e| e.to_str())
            .map(|e| e.eq_ignore_ascii_case("ydk"))
            .unwrap_or(false);
        if !is_ydk {
            return Err(format!("仅允许删除 .ydk 卡组文件: {rel}"));
        }
        if path.is_file() {
            fs::remove_file(&path)
                .map_err(|e| format!("删除卡组失败 {rel}: {e}"))?;
            deleted += 1;
        }
    }
    Ok(deleted)
}

pub fn delete_local_replays(userdata_dir: &Path, rel_paths: &[String]) -> Result<usize, String> {
    let replay_root = userdata_dir.join("replay");
    let mut deleted = 0usize;
    for rel in rel_paths {
        if !is_safe_rel_file(rel) {
            return Err(format!("非法的录像路径: {rel}"));
        }
        let path = replay_root.join(rel);
        let ext = path
            .extension()
            .and_then(|e| e.to_str())
            .map(|e| e.to_ascii_lowercase())
            .unwrap_or_default();
        if ext != "yrp" && ext != "yrp2" {
            return Err(format!("仅允许删除 .yrp/.yrp2 录像文件: {rel}"));
        }
        if path.is_file() {
            fs::remove_file(&path).map_err(|e| format!("删除录像失败 {rel}: {e}"))?;
            deleted += 1;
        }
    }
    Ok(deleted)
}

fn validate_category_name(raw: &str) -> Result<String, String> {
    let name = raw.trim().trim_end_matches('.');
    if name.is_empty() {
        return Err("分类名称不能为空。".to_string());
    }
    if name == "." || name == ".." {
        return Err("非法的分类名称。".to_string());
    }
    if name.chars().any(|c| {
        matches!(c, '/' | '\\' | ':' | '*' | '?' | '"' | '<' | '>' | '|') || c.is_control()
    }) {
        return Err("分类名称不能包含 / \\ : * ? \" < > | 等特殊字符。".to_string());
    }
    Ok(name.to_string())
}

pub fn list_deck_categories(userdata_dir: &Path) -> Vec<String> {
    let deck_root = userdata_dir.join("deck");
    if !deck_root.is_dir() {
        return Vec::new();
    }
    let mut cats = Vec::new();
    for entry in fs::read_dir(&deck_root).into_iter().flatten().flatten() {
        if entry.path().is_dir() {
            let name = entry.file_name().to_string_lossy().to_string();
            if !name.is_empty() {
                cats.push(name);
            }
        }
    }
    cats.sort_by_key(|a| a.to_lowercase());
    cats
}

pub fn create_deck_category(userdata_dir: &Path, raw_name: &str) -> Result<String, String> {
    let name = validate_category_name(raw_name)?;
    let dir = userdata_dir.join("deck").join(&name);
    fs::create_dir_all(&dir).map_err(|e| format!("创建分类目录失败: {e}"))?;
    Ok(name)
}

pub fn rename_deck_category(
    userdata_dir: &Path,
    old_name: &str,
    new_raw_name: &str,
) -> Result<String, String> {
    let old_clean = validate_category_name(old_name)?;
    let new_clean = validate_category_name(new_raw_name)?;
    if old_clean == new_clean {
        return Ok(new_clean);
    }
    let deck_root = userdata_dir.join("deck");
    let src = deck_root.join(&old_clean);
    let dst = deck_root.join(&new_clean);
    if !src.is_dir() {
        return Err(format!("分类不存在: {old_clean}"));
    }
    if dst.exists() {
        return Err(format!("目标分类已存在: {new_clean}"));
    }
    fs::rename(&src, &dst).map_err(|e| format!("重命名分类失败: {e}"))?;
    Ok(new_clean)
}

fn unique_ydk_dest(dest_dir: &Path, file_name: &str) -> PathBuf {
    let candidate = dest_dir.join(file_name);
    if !candidate.exists() {
        return candidate;
    }
    let stem = Path::new(file_name)
        .file_stem()
        .map(|s| s.to_string_lossy().to_string())
        .unwrap_or_else(|| "deck".to_string());
    let ext = Path::new(file_name)
        .extension()
        .map(|s| s.to_string_lossy().to_string())
        .unwrap_or_else(|| "ydk".to_string());
    let mut i = 2usize;
    loop {
        let next = dest_dir.join(format!("{stem}_{i}.{ext}"));
        if !next.exists() {
            return next;
        }
        i += 1;
    }
}

/// Removes a category folder. Any .ydk decks inside are safely moved to root (未分类).
pub fn delete_deck_category(userdata_dir: &Path, raw_name: &str) -> Result<usize, String> {
    let name = validate_category_name(raw_name)?;
    let deck_root = userdata_dir.join("deck");
    let dir = deck_root.join(&name);
    if !dir.is_dir() {
        return Err(format!("分类不存在: {name}"));
    }
    let mut moved = 0usize;
    for entry in WalkDir::new(&dir).into_iter().flatten() {
        if !entry.file_type().is_file() {
            continue;
        }
        let p = entry.path();
        let is_ydk = p
            .extension()
            .and_then(|e| e.to_str())
            .map(|e| e.eq_ignore_ascii_case("ydk"))
            .unwrap_or(false);
        if is_ydk {
            let fname = entry.file_name().to_string_lossy().to_string();
            let dst = unique_ydk_dest(&deck_root, &fname);
            fs::rename(p, &dst).map_err(|e| format!("迁出卡组失败 {fname}: {e}"))?;
            moved += 1;
        }
    }
    fs::remove_dir_all(&dir).map_err(|e| format!("删除分类目录失败 {name}: {e}"))?;
    Ok(moved)
}

pub fn move_decks_to_category(
    userdata_dir: &Path,
    rel_paths: &[String],
    target_category: Option<&str>,
) -> Result<usize, String> {
    let deck_root = userdata_dir.join("deck");
    let target_dir = match target_category.map(str::trim).filter(|s| !s.is_empty()) {
        Some(cat) => {
            let clean = validate_category_name(cat)?;
            let dir = deck_root.join(&clean);
            fs::create_dir_all(&dir).map_err(|e| format!("创建目标分类失败: {e}"))?;
            dir
        }
        None => deck_root.clone(),
    };

    let mut moved = 0usize;
    for rel in rel_paths {
        if !is_safe_rel_file(rel) {
            return Err(format!("非法的卡组路径: {rel}"));
        }
        let src = deck_root.join(rel);
        let is_ydk = src
            .extension()
            .and_then(|e| e.to_str())
            .map(|e| e.eq_ignore_ascii_case("ydk"))
            .unwrap_or(false);
        if !is_ydk || !src.is_file() {
            continue;
        }
        if src.parent() == Some(target_dir.as_path()) {
            continue;
        }
        let fname = src
            .file_name()
            .map(|n| n.to_string_lossy().to_string())
            .unwrap_or_default();
        let dst = unique_ydk_dest(&target_dir, &fname);
        fs::rename(&src, &dst).map_err(|e| format!("移动卡组失败 {rel}: {e}"))?;
        moved += 1;
    }
    Ok(moved)
}

fn is_replay_ext(path: &Path) -> bool {
    path.extension()
        .and_then(|e| e.to_str())
        .map(|e| e.eq_ignore_ascii_case("yrp") || e.eq_ignore_ascii_case("yrp2"))
        .unwrap_or(false)
}

fn is_last_replay_name(name: &str) -> bool {
    name.eq_ignore_ascii_case("_LastReplay.yrp") || name.eq_ignore_ascii_case("_LastReplay.yrp2")
}

fn unique_replay_dest(dest_dir: &Path, file_name: &str) -> PathBuf {
    let candidate = dest_dir.join(file_name);
    if !candidate.exists() {
        return candidate;
    }
    let stem = Path::new(file_name)
        .file_stem()
        .map(|s| s.to_string_lossy().to_string())
        .unwrap_or_else(|| "replay".to_string());
    let ext = Path::new(file_name)
        .extension()
        .map(|s| s.to_string_lossy().to_string())
        .unwrap_or_else(|| "yrp".to_string());
    let mut i = 2usize;
    loop {
        let next = dest_dir.join(format!("{stem}_{i}.{ext}"));
        if !next.exists() {
            return next;
        }
        i += 1;
    }
}

pub fn list_replay_categories(userdata_dir: &Path) -> Vec<String> {
    let replay_root = userdata_dir.join("replay");
    if !replay_root.is_dir() {
        return Vec::new();
    }
    let mut cats = Vec::new();
    for entry in fs::read_dir(&replay_root).into_iter().flatten().flatten() {
        if entry.path().is_dir() {
            let name = entry.file_name().to_string_lossy().to_string();
            if !name.is_empty() {
                cats.push(name);
            }
        }
    }
    cats.sort_by_key(|a| a.to_lowercase());
    cats
}

pub fn create_replay_category(userdata_dir: &Path, raw_name: &str) -> Result<String, String> {
    let name = validate_category_name(raw_name)?;
    let dir = userdata_dir.join("replay").join(&name);
    fs::create_dir_all(&dir).map_err(|e| format!("创建录像分类目录失败: {e}"))?;
    Ok(name)
}

pub fn rename_replay_category(
    userdata_dir: &Path,
    old_name: &str,
    new_raw_name: &str,
) -> Result<String, String> {
    let old_clean = validate_category_name(old_name)?;
    let new_clean = validate_category_name(new_raw_name)?;
    if old_clean == new_clean {
        return Ok(new_clean);
    }
    let replay_root = userdata_dir.join("replay");
    let src = replay_root.join(&old_clean);
    let dst = replay_root.join(&new_clean);
    if !src.is_dir() {
        return Err(format!("录像分类不存在: {old_clean}"));
    }
    if dst.exists() {
        return Err(format!("目标录像分类已存在: {new_clean}"));
    }
    fs::rename(&src, &dst).map_err(|e| format!("重命名录像分类失败: {e}"))?;
    Ok(new_clean)
}

/// Removes a replay category folder. Any .yrp/.yrp2 files inside are safely moved to root (未分类).
pub fn delete_replay_category(userdata_dir: &Path, raw_name: &str) -> Result<usize, String> {
    let name = validate_category_name(raw_name)?;
    let replay_root = userdata_dir.join("replay");
    let dir = replay_root.join(&name);
    if !dir.is_dir() {
        return Err(format!("录像分类不存在: {name}"));
    }
    let mut moved = 0usize;
    for entry in WalkDir::new(&dir).into_iter().flatten() {
        if !entry.file_type().is_file() {
            continue;
        }
        let p = entry.path();
        if is_replay_ext(p) {
            let fname = entry.file_name().to_string_lossy().to_string();
            let dst = unique_replay_dest(&replay_root, &fname);
            fs::rename(p, &dst).map_err(|e| format!("迁出录像失败 {fname}: {e}"))?;
            moved += 1;
        }
    }
    fs::remove_dir_all(&dir).map_err(|e| format!("删除录像分类目录失败 {name}: {e}"))?;
    Ok(moved)
}

pub fn move_replays_to_category(
    userdata_dir: &Path,
    rel_paths: &[String],
    target_category: Option<&str>,
) -> Result<usize, String> {
    let replay_root = userdata_dir.join("replay");
    let target_dir = match target_category.map(str::trim).filter(|s| !s.is_empty()) {
        Some(cat) => {
            let clean = validate_category_name(cat)?;
            let dir = replay_root.join(&clean);
            fs::create_dir_all(&dir).map_err(|e| format!("创建目标录像分类失败: {e}"))?;
            dir
        }
        None => replay_root.clone(),
    };

    let mut moved = 0usize;
    for rel in rel_paths {
        if !is_safe_rel_file(rel) {
            return Err(format!("非法的录像路径: {rel}"));
        }
        let src = replay_root.join(rel);
        if !is_replay_ext(&src) || !src.is_file() {
            continue;
        }
        let fname = src
            .file_name()
            .map(|n| n.to_string_lossy().to_string())
            .unwrap_or_default();
        if is_last_replay_name(&fname) {
            continue;
        }
        if src.parent() == Some(target_dir.as_path()) {
            continue;
        }
        let dst = unique_replay_dest(&target_dir, &fname);
        fs::rename(&src, &dst).map_err(|e| format!("移动录像失败 {rel}: {e}"))?;
        moved += 1;
    }
    Ok(moved)
}

pub fn snapshot_root_replay_names(userdata_dir: &Path) -> std::collections::HashSet<String> {
    let replay_root = userdata_dir.join("replay");
    let mut set = std::collections::HashSet::new();
    for entry in fs::read_dir(&replay_root).into_iter().flatten().flatten() {
        let p = entry.path();
        if p.is_file() && is_replay_ext(&p) {
            set.insert(entry.file_name().to_string_lossy().to_ascii_lowercase());
        }
    }
    set
}

const MYCARD_DEFAULT_WINDBOTS: &[&str] = &[
    "琪露诺",
    "悠悠",
    "永远之魂",
    "艾克莉西娅",
    "谜之剑士LV4",
    "玻璃女巫",
    "MAX龍果",
    "幻煌果",
];

/// MyCard servers bypass auth ONLY when password starts with literal `"AI#"`
/// followed by a valid bot name (empty `"AI#"` triggers `windbot_deck_not_found`).
pub fn build_mycard_ai_password(raw_bot: &str) -> String {
    let bot = raw_bot.trim();
    if bot.is_empty() || bot.eq_ignore_ascii_case("random") {
        let secs = std::time::SystemTime::now()
            .duration_since(std::time::UNIX_EPOCH)
            .map(|d| d.as_secs() as usize)
            .unwrap_or(0);
        let picked = MYCARD_DEFAULT_WINDBOTS[secs % MYCARD_DEFAULT_WINDBOTS.len()];
        return format!("AI#{picked}");
    }
    format!("AI#{bot}")
}

pub fn build_srvpro_password(opts: &SrvproRoomOptions) -> String {
    let mut flags: Vec<String> = Vec::new();
    let ai_bot_opt = opts.ai_bot.as_deref().map(str::trim);
    if ai_bot_opt.is_some() {
        // Standard SRVPro checks `uname[0...2] == "AI"`, so AI must lead the flags list.
        flags.push("AI".to_string());
    }
    let mode = match opts.mode.to_ascii_uppercase().as_str() {
        "M" => "M",
        "T" => "T",
        _ => "S",
    };
    if mode != "S" {
        flags.push(mode.to_string());
    }
    if let Some(ot) = opts.rule_ot.as_deref() {
        let upper = ot.trim().to_ascii_uppercase();
        if matches!(upper.as_str(), "OCG" | "TCG" | "OT" | "SC") {
            flags.push(upper);
        }
    }
    if let Some(lp) = opts.start_lp {
        let default_lp = if mode == "T" { 16000 } else { 8000 };
        if lp != default_lp && lp > 0 {
            flags.push(format!("LP{lp}"));
        }
    }
    if let Some(st) = opts.start_hand {
        if st != 5 && st > 0 {
            flags.push(format!("ST{st}"));
        }
    }
    if let Some(dr) = opts.draw_count {
        if dr != 1 && dr > 0 {
            flags.push(format!("DR{dr}"));
        }
    }
    if let Some(tm) = opts.time_limit {
        if tm != 180 && tm > 0 {
            flags.push(format!("TM{tm}"));
        }
    }
    if opts.no_check_deck {
        flags.push("NC".to_string());
    }
    if opts.no_shuffle_deck {
        flags.push("NS".to_string());
    }
    if opts.no_watch {
        flags.push("NW".to_string());
    }
    if opts.no_banlist {
        flags.push("NF".to_string());
    }
    if let Some(bot) = ai_bot_opt {
        if bot.is_empty() || bot.eq_ignore_ascii_case("random") {
            return flags.join(",");
        }
        return format!("{}#{bot}", flags.join(","));
    }
    let room_name = opts.room_name.trim();
    if flags.is_empty() {
        room_name.to_string()
    } else if room_name.is_empty() {
        format!("{}#", flags.join(","))
    } else {
        format!("{}#{room_name}", flags.join(","))
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn parse_lflist_and_validate_deck_with_alias() {
        let lflist = "\
# comment
!2026.10 OCG
$whitelist
89631139 1
46986414 0
";
        let lists = parse_lflist_conf(lflist);
        assert_eq!(lists.len(), 1);
        assert_eq!(lists[0].title, "2026.10 OCG");

        let mut aliases = HashMap::new();
        aliases.insert(89631140, 89631139); // alt art alias
        let mut names = HashMap::new();
        names.insert(89631139, "青眼白龙".to_string());
        names.insert(46986414, "黑魔术师".to_string());

        let mut main = vec![89631139, 89631140, 46986414];
        while main.len() < 40 {
            main.push(10000 + main.len() as u32);
        }
        let res = validate_parsed_deck(
            &main,
            &[],
            &[],
            Some(&lists[0]),
            vec!["2026.10 OCG".to_string()],
            &aliases,
            &names,
        )
        .unwrap();
        assert!(!res.valid);
        assert!(res.issues.iter().any(|i| i.message.contains("青眼白龙") && i.message.contains("限制 1 张")));
        assert!(res.issues.iter().any(|i| i.message.contains("黑魔术师") && i.message.contains("禁止卡")));
    }

    #[test]
    fn build_srvpro_password_formats() {
        let pw = build_srvpro_password(&SrvproRoomOptions {
            mode: "M".to_string(),
            rule_ot: Some("OT".to_string()),
            start_lp: Some(8000),
            start_hand: Some(5),
            draw_count: Some(1),
            time_limit: Some(240),
            no_check_deck: true,
            no_shuffle_deck: false,
            no_watch: false,
            no_banlist: false,
            room_name: "htmod".to_string(),
            ai_bot: None,
        });
        assert_eq!(pw, "M,OT,TM240,NC#htmod");

        let nf_pw = build_srvpro_password(&SrvproRoomOptions {
            mode: "M".to_string(),
            rule_ot: None,
            start_lp: None,
            start_hand: None,
            draw_count: None,
            time_limit: None,
            no_check_deck: false,
            no_shuffle_deck: false,
            no_watch: false,
            no_banlist: true,
            room_name: "fun".to_string(),
            ai_bot: None,
        });
        assert_eq!(nf_pw, "M,NF#fun");

        let ai_pw = build_srvpro_password(&SrvproRoomOptions {
            mode: "S".to_string(),
            rule_ot: None,
            start_lp: None,
            start_hand: None,
            draw_count: None,
            time_limit: None,
            no_check_deck: false,
            no_shuffle_deck: false,
            no_watch: false,
            no_banlist: false,
            room_name: String::new(),
            ai_bot: Some("琪露诺".to_string()),
        });
        assert_eq!(ai_pw, "AI#琪露诺");

        let ai_combo_pw = build_srvpro_password(&SrvproRoomOptions {
            mode: "M".to_string(),
            rule_ot: None,
            start_lp: None,
            start_hand: None,
            draw_count: None,
            time_limit: None,
            no_check_deck: false,
            no_shuffle_deck: true,
            no_watch: false,
            no_banlist: false,
            room_name: String::new(),
            ai_bot: Some("琪露诺".to_string()),
        });
        assert_eq!(ai_combo_pw, "AI,M,NS#琪露诺");

        let ai_random_ns = build_srvpro_password(&SrvproRoomOptions {
            mode: "S".to_string(),
            rule_ot: None,
            start_lp: None,
            start_hand: None,
            draw_count: None,
            time_limit: None,
            no_check_deck: false,
            no_shuffle_deck: true,
            no_watch: false,
            no_banlist: false,
            room_name: String::new(),
            ai_bot: Some("random".to_string()),
        });
        assert_eq!(ai_random_ns, "AI,NS");

        let ai_empty = build_srvpro_password(&SrvproRoomOptions {
            mode: "S".to_string(),
            rule_ot: None,
            start_lp: None,
            start_hand: None,
            draw_count: None,
            time_limit: None,
            no_check_deck: false,
            no_shuffle_deck: false,
            no_watch: false,
            no_banlist: false,
            room_name: String::new(),
            ai_bot: Some(String::new()),
        });
        assert_eq!(ai_empty, "AI");

        let mc_ai = build_mycard_ai_password("random");
        assert!(mc_ai.starts_with("AI#") && mc_ai.len() > 3);
        assert_eq!(build_mycard_ai_password("琪露诺"), "AI#琪露诺");
    }

    #[test]
    fn list_replays_sorted_newest() {
        let base = std::env::temp_dir().join(format!("htmod_replay_test_{}", std::process::id()));
        let _ = fs::remove_dir_all(&base);
        let rdir = base.join("replay");
        fs::create_dir_all(&rdir).unwrap();
        fs::write(rdir.join("old.yrp"), b"1").unwrap();
        std::thread::sleep(std::time::Duration::from_millis(25));
        fs::write(rdir.join("new.yrp2"), b"22").unwrap();
        let list = list_local_replays(&base);
        assert_eq!(list.len(), 2);
        assert_eq!(list[0].file_name, "new.yrp2");
        assert_eq!(list[1].file_name, "old.yrp");
        let _ = fs::remove_dir_all(&base);
    }

    #[test]
    fn replay_category_crud_and_last_replay_protection() {
        let base = std::env::temp_dir().join(format!("htmod_replay_cat_test_{}", std::process::id()));
        let _ = fs::remove_dir_all(&base);
        let rdir = base.join("replay");
        fs::create_dir_all(&rdir).unwrap();
        fs::write(rdir.join("a.yrp"), b"aaa").unwrap();
        fs::write(rdir.join("_LastReplay.yrp"), b"last").unwrap();

        let created = create_replay_category(&base, MYCARD_REPLAY_CATEGORY).unwrap();
        assert_eq!(created, MYCARD_REPLAY_CATEGORY);
        assert_eq!(list_replay_categories(&base), vec![MYCARD_REPLAY_CATEGORY.to_string()]);

        let moved = move_replays_to_category(
            &base,
            &["a.yrp".to_string(), "_LastReplay.yrp".to_string()],
            Some(MYCARD_REPLAY_CATEGORY),
        )
        .unwrap();
        assert_eq!(moved, 1);
        assert!(rdir.join("_LastReplay.yrp").is_file());
        assert!(rdir.join(MYCARD_REPLAY_CATEGORY).join("a.yrp").is_file());

        let renamed = rename_replay_category(&base, MYCARD_REPLAY_CATEGORY, "精选复盘").unwrap();
        assert_eq!(renamed, "精选复盘");
        let list = list_local_replays(&base);
        let found = list.iter().find(|r| r.file_name == "a.yrp").unwrap();
        assert_eq!(found.category, "精选复盘");
        assert_eq!(found.rel_path, "精选复盘/a.yrp");

        let moved_back = delete_replay_category(&base, "精选复盘").unwrap();
        assert_eq!(moved_back, 1);
        assert!(rdir.join("a.yrp").is_file());
        assert!(list_replay_categories(&base).is_empty());

        let deleted = delete_local_replays(&base, &["a.yrp".to_string()]).unwrap();
        assert_eq!(deleted, 1);
        assert!(!rdir.join("a.yrp").exists());

        let _ = fs::remove_dir_all(&base);
    }
}
