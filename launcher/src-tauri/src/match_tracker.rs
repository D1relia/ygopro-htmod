use crate::config::write_atomic_json;
use crate::mycard_arena::{ArenaMatchRecord, ArenaProfile, ArenaStats, PtTrendPoint};
use base64::Engine;
use rusqlite::{Connection, OpenFlags};
use serde::{Deserialize, Serialize};
use std::collections::{HashMap, HashSet};
use std::fs::{self, File};
use std::io::{Cursor, Read};
use std::path::{Path, PathBuf};
use walkdir::WalkDir;
use zip::ZipArchive;

const CURATED_SETNAMES_TXT: &str = include_str!("../data/curated_setnames.txt");

const REPLAY_COMPRESSED: u32 = 0x1;
const REPLAY_TAG: u32 = 0x2;
const REPLAY_SINGLE_MODE: u32 = 0x8;
const REPLAY_UNIFORM: u32 = 0x10;
const REPLAY_ID_YRP1: u32 = 0x3170_7279;
const REPLAY_ID_YRP2: u32 = 0x3270_7279;
const DUEL_PSEUDO_SHUFFLE: u32 = 0x10;

/// Common handtraps / staples / generic extra-deck bosses excluded from archetype voting.
const STAPLE_CARD_IDS: &[u32] = &[
    14558127, // 灰流丽
    23434538, // 增殖的G
    10045474, // 无限泡影
    24224830, // 墓穴的指名者
    65681983, // 抹杀之指名者
    27204311, // 原始生命态 尼比鲁
    97268402, // 效果遮蒙者
    94145021, // 锁鸟
    73642296, // 屋敷童
    59438930, // 幽鬼兔
    52038441, // 朔夜时雨
    42141493, // 欢聚友伴·茸茸长尾山雀
    84192580, // 欢聚友伴·抖抖海月水母
    87126721, // 欢聚友伴·喵喵姆猫
    40366667, // 灵王的波动
    97045737, // 圣王的粉碎
    25311006, // 三战之才
    35269904, // 三战之号
    24299458, // 禁忌的一滴
    18144506, // 鹰身女妖的羽毛扫
    14532163, // 闪电风暴
    19613556, // 大风暴
    12580477, // 雷击
    8267140,  // 宇宙旋风
    54693926, // 冥王结界波
    91800273, // 次元吸引者
    15693423, // 颉颃胜负
    29301450, // S:P 小夜
    65741786, // I:P 莱娜
    86066372, // 访问码语者
    93039339, // 厄灾之星 提·丰
    90448279, // 天霆号 阿宙斯
    38342335, // 梦幻崩影·独角兽
    2857636,  // 梦幻崩影·凤凰
    75452921, // 梦幻崩影·地狱犬
    4280258,  // 召命之神弓-阿波罗萨
    50588353, // 水晶机巧-继承玻纤
    98127546, // 闭锁世界之冥神
    60303245, // 转生炎兽 独角兔
    41999284, // 链接栗子球
    70369116, // 成金哥布林
    35261759, // 强欲而贪欲之壶
    84211599, // 金满而谦虚之壶
    49238328, // 强欲而金满之壶
    73628505, // 星球改造
    32807846, // 增援
    81439173, // 愚蠢的埋葬
];

const NOISE_SETCODES: &[u16] = &[
    0x48,   // No.
    0x1048, // CNo.
    0x2048, // SNo.
    0x7a,   // 圣骑士 (too broad with noble arms)
    0x107a, // 圣剑
    0x4c,   // 落穴
    0x89,   // 洞
    0x13b,  // 禁忌的
    0x15b,  // 欢聚友伴
];

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct RawTelemetryRecord {
    pub match_id: String,
    pub game_index: usize,
    #[serde(default)]
    pub is_match: bool,
    #[serde(default)]
    pub start_time: i64,
    #[serde(default)]
    pub end_time: i64,
    #[serde(default)]
    pub host: String,
    #[serde(default)]
    pub port: u16,
    #[serde(default)]
    pub my_name: String,
    #[serde(default)]
    pub opp_name: String,
    #[serde(default)]
    pub my_deck_name: String,
    #[serde(default)]
    pub went_first: bool,
    #[serde(default)]
    pub result: String, // "win" | "lose" | "draw" | "unknown"
    #[serde(default)]
    pub win_reason: i32,
    #[serde(default)]
    pub my_hand: Vec<u32>,
    #[serde(default)]
    pub opp_hand: Vec<u32>,
    #[serde(default)]
    pub my_main: Vec<u32>,
    #[serde(default)]
    pub my_extra: Vec<u32>,
    #[serde(default)]
    pub opp_main: Vec<u32>,
    #[serde(default)]
    pub opp_extra: Vec<u32>,
    #[serde(default)]
    pub replay_file: String,
}

#[derive(Debug, Clone, Serialize, Deserialize, Default)]
pub struct MatchOverride {
    #[serde(default)]
    pub my_deck_name: Option<String>,
    #[serde(default)]
    pub opp_deck_name: Option<String>,
    #[serde(default)]
    pub game_results: Option<Vec<String>>, // e.g. ["win", "lose", "lose"]
    #[serde(default)]
    pub note: Option<String>,
    #[serde(default)]
    pub hidden: bool,
}

#[derive(Debug, Clone, Serialize, Deserialize, Default)]
struct MatchOverridesFile {
    #[serde(default)]
    overrides: HashMap<String, MatchOverride>,
}

#[derive(Debug, Clone, Serialize)]
pub struct MatchGameDetail {
    pub game_index: usize,
    pub went_first: bool,
    pub result: String, // "win" | "lose" | "draw" | "unknown"
    pub win_reason: i32,
    pub start_time: i64,
    pub my_hand: Vec<u32>,
    pub opp_hand: Vec<u32>,
    pub my_main: Vec<u32>,
    pub my_extra: Vec<u32>,
    pub opp_main: Vec<u32>,
    pub opp_extra: Vec<u32>,
    pub replay_file: Option<String>,
}

#[derive(Debug, Clone, Serialize)]
pub struct EnrichedMatchRecord {
    pub match_key: String,
    pub time: String,
    pub timestamp_ms: i64,
    pub end_timestamp_ms: i64,
    pub opponent: String,
    pub result: String, // "胜利" | "败北" | "平局" | "未知"
    pub my_score: Option<i64>,
    pub opp_score: Option<i64>,
    pub has_delta: bool,
    pub delta: f64,
    pub pt_after: Option<f64>,
    pub source: String, // "telemetry" | "replay" | "mycard_only"
    pub my_deck_name: String,
    pub opp_deck_name: String,
    pub note: Option<String>,
    pub games: Vec<MatchGameDetail>,
}

#[derive(Debug, Clone, Serialize)]
pub struct EnrichedArenaProfile {
    pub stats: ArenaStats,
    pub matches: Vec<EnrichedMatchRecord>,
    pub trend: Vec<PtTrendPoint>,
}

#[derive(Debug, Clone, Serialize)]
pub struct CardPreviewInfo {
    pub id: u32,
    pub name: String,
    pub type_label: String,
    pub image_data_url: Option<String>,
}

#[derive(Debug, Clone, Serialize)]
pub struct EnrichedReplaySummary {
    pub name: String,
    pub file_name: String,
    pub category: String,
    pub rel_path: String,
    pub size_bytes: u64,
    pub modified_ms: u64,
    pub modified_at: String,
    pub parsed: bool,
    pub perspective_known: bool,
    pub start_time: i64,
    pub my_name: String,
    pub opp_name: String,
    pub my_deck_name: String,
    pub opp_deck_name: String,
    pub went_first: bool,
    pub result: String, // "win" | "lose" | "draw" | "unknown"
    pub my_hand: Vec<u32>,
    pub opp_hand: Vec<u32>,
    pub my_main: Vec<u32>,
    pub my_extra: Vec<u32>,
    pub opp_main: Vec<u32>,
    pub opp_extra: Vec<u32>,
}

const REPLAY_INDEX_CACHE_VERSION: u32 = 2;

#[derive(Debug, Clone, Serialize, Deserialize, Default)]
struct CachedReplayEntry {
    pub size_bytes: u64,
    pub modified_ms: u64,
    pub parsed: bool,
    #[serde(default)]
    pub start_time: i64,
    #[serde(default)]
    pub players: Vec<String>,
    #[serde(default)]
    pub detected_decks: Vec<String>,
    #[serde(default)]
    pub hands: Vec<Vec<u32>>,
    #[serde(default)]
    pub decks_main: Vec<Vec<u32>>,
    #[serde(default)]
    pub decks_extra: Vec<Vec<u32>>,
}

#[derive(Debug, Clone, Serialize, Deserialize, Default)]
struct ReplayIndexCacheFile {
    pub version: u32,
    pub catalog_sig: String,
    #[serde(default)]
    pub entries: HashMap<String, CachedReplayEntry>,
}

#[derive(Debug, Clone)]
pub struct ParsedReplayInfo {
    pub file_name: String,
    pub start_time: i64,
    pub players: Vec<String>,
    pub decks_main: Vec<Vec<u32>>,
    pub decks_extra: Vec<Vec<u32>>,
    pub hands: Vec<Vec<u32>>,
}

struct CardMeta {
    name: String,
    setcode: u64,
    card_type: u32,
}

pub struct CardCatalog {
    cards: HashMap<u32, CardMeta>,
    setnames: HashMap<u16, String>,
}

impl CardCatalog {
    pub fn load(
        official_snapshot: &Path,
        prerelease_snapshot: Option<&Path>,
        overlays_dir: &Path,
        enable_sc_official: bool,
    ) -> Self {
        let mut setnames = parse_setnames_from_text(CURATED_SETNAMES_TXT);
        let official_strings = official_snapshot.join("strings.conf");
        if let Ok(txt) = fs::read_to_string(&official_strings) {
            for (k, v) in parse_setnames_from_text(&txt) {
                setnames.entry(k).or_insert(v);
            }
        }
        if let Some(pre) = prerelease_snapshot {
            let pre_strings = pre.join("strings.conf");
            if let Ok(txt) = fs::read_to_string(&pre_strings) {
                for (k, v) in parse_setnames_from_text(&txt) {
                    setnames.insert(k, v);
                }
            }
        }

        let mut cdb_paths = vec![official_snapshot.join("cards.cdb")];
        if let Some(pre) = prerelease_snapshot {
            if pre.is_dir() {
                for entry in fs::read_dir(pre).into_iter().flatten().flatten() {
                    let p = entry.path();
                    if p.extension()
                        .and_then(|e| e.to_str())
                        .map(|e| e.eq_ignore_ascii_case("cdb"))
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

        let mut cards: HashMap<u32, CardMeta> = HashMap::new();
        for path in &cdb_paths {
            if !path.is_file() {
                continue;
            }
            let Ok(conn) = Connection::open_with_flags(path, OpenFlags::SQLITE_OPEN_READ_ONLY) else {
                continue;
            };
            if let Ok(mut stmt) = conn.prepare(
                "SELECT d.id, d.setcode, d.type, t.name FROM datas d LEFT JOIN texts t ON d.id = t.id",
            ) {
                if let Ok(rows) = stmt.query_map([], |r| {
                    Ok((
                        r.get::<_, i64>(0)?,
                        r.get::<_, i64>(1).unwrap_or(0),
                        r.get::<_, i64>(2).unwrap_or(0),
                        r.get::<_, Option<String>>(3).unwrap_or(None),
                    ))
                }) {
                    for row in rows.flatten() {
                        if row.0 <= 0 {
                            continue;
                        }
                        let id = row.0 as u32;
                        let setcode = row.1 as u64;
                        let card_type = row.2 as u32;
                        let name = row.3.unwrap_or_default().trim().to_string();
                        if let Some(existing) = cards.get_mut(&id) {
                            if setcode != 0 {
                                existing.setcode = setcode;
                            }
                            if card_type != 0 {
                                existing.card_type = card_type;
                            }
                            if !name.is_empty() {
                                existing.name = name;
                            }
                        } else {
                            cards.insert(
                                id,
                                CardMeta {
                                    name,
                                    setcode,
                                    card_type,
                                },
                            );
                        }
                    }
                }
            };
        }

        Self { cards, setnames }
    }

    pub fn card_name(&self, id: u32) -> String {
        self.cards
            .get(&id)
            .filter(|m| !m.name.is_empty())
            .map(|m| m.name.clone())
            .unwrap_or_else(|| format!("#{id}"))
    }

    pub fn type_label(&self, id: u32) -> String {
        let Some(meta) = self.cards.get(&id) else {
            return String::new();
        };
        let t = meta.card_type;
        if t & 0x2 != 0 {
            "魔法".to_string()
        } else if t & 0x4 != 0 {
            "陷阱".to_string()
        } else if t & 0x400_0000 != 0 {
            "连接".to_string()
        } else if t & 0x80_0000 != 0 {
            "超量".to_string()
        } else if t & 0x2000 != 0 {
            "同调".to_string()
        } else if t & 0x40 != 0 {
            "融合".to_string()
        } else if t & 0x80 != 0 {
            "仪式".to_string()
        } else if t & 0x100_0000 != 0 {
            "灵摆".to_string()
        } else if t & 0x1 != 0 {
            "怪兽".to_string()
        } else {
            String::new()
        }
    }

    pub fn detect_archetype(&self, main: &[u32], extra: &[u32]) -> String {
        if main.is_empty() && extra.is_empty() {
            return "未知卡组".to_string();
        }
        let staples: HashSet<u32> = STAPLE_CARD_IDS.iter().copied().collect();
        let noise: HashSet<u16> = NOISE_SETCODES.iter().copied().collect();

        let mut scores: HashMap<u16, f32> = HashMap::new();
        let mut vote = |deck: &[u32], weight: f32| {
            for &cid in deck {
                if staples.contains(&cid) {
                    continue;
                }
                let Some(meta) = self.cards.get(&cid) else {
                    continue;
                };
                if meta.setcode == 0 {
                    continue;
                }
                let mut seen_this_card: HashSet<u16> = HashSet::new();
                for shift in [0u32, 16, 32, 48] {
                    let raw = ((meta.setcode >> shift) & 0xffff) as u16;
                    if raw == 0 || noise.contains(&raw) {
                        continue;
                    }
                    let chosen = if self.setnames.contains_key(&raw) {
                        raw
                    } else {
                        let base = raw & 0x0fff;
                        if base != 0 && !noise.contains(&base) && self.setnames.contains_key(&base) {
                            base
                        } else {
                            continue;
                        }
                    };
                    if seen_this_card.insert(chosen) {
                        *scores.entry(chosen).or_insert(0.0) += weight;
                    }
                }
            }
        };

        vote(main, 1.0);
        vote(extra, 0.7);

        // Collapse child setcode into base when both exist and base is strongly dominant,
        // or drop parent when child is nearly identical in count.
        let mut ranked: Vec<(u16, f32, String)> = scores
            .into_iter()
            .filter_map(|(sc, score)| {
                self.setnames
                    .get(&sc)
                    .map(|name| (sc, score, name.clone()))
            })
            .collect();
        ranked.sort_by(|a, b| {
            b.1.partial_cmp(&a.1)
                .unwrap_or(std::cmp::Ordering::Equal)
                .then_with(|| b.0.cmp(&a.0))
        });

        let mut deduped: Vec<(u16, f32, String)> = Vec::new();
        for item in ranked {
            let base = item.0 & 0x0fff;
            let conflicts = deduped.iter().any(|existing| {
                (existing.0 & 0x0fff) == base || existing.2 == item.2
            });
            if !conflicts {
                deduped.push(item);
            }
        }

        if let Some(first) = deduped.first() {
            if first.1 >= 2.5 {
                if let Some(second) = deduped.get(1) {
                    if second.1 >= 4.0 && second.1 >= first.1 * 0.45 {
                        return format!("{}+{}", first.2, second.2);
                    }
                }
                return first.2.clone();
            }
        }

        // Fallback: most frequent non-staple card short name
        let mut freq: HashMap<u32, usize> = HashMap::new();
        for &cid in main {
            if !staples.contains(&cid) {
                *freq.entry(cid).or_insert(0) += 1;
            }
        }
        if let Some((&top_id, _)) = freq.iter().max_by_key(|(_, c)| **c) {
            let name = self.card_name(top_id);
            if !name.starts_with('#') {
                let short: String = name.chars().take(8).collect();
                return short;
            }
        }
        "未知卡组".to_string()
    }
}

pub fn parse_setnames_from_text(text: &str) -> HashMap<u16, String> {
    let mut map = HashMap::new();
    for raw in text.lines() {
        let line = raw.trim().trim_start_matches('\u{feff}');
        let Some(rest) = line.strip_prefix("!setname") else {
            continue;
        };
        let rest = rest.trim();
        let mut parts = rest.splitn(2, |c: char| c.is_whitespace());
        let (Some(hex_str), Some(name_part)) = (parts.next(), parts.next()) else {
            continue;
        };
        let clean_hex = hex_str
            .trim()
            .trim_start_matches("0x")
            .trim_start_matches("0X");
        let Ok(code) = u16::from_str_radix(clean_hex, 16) else {
            continue;
        };
        let name = name_part
            .split('\t')
            .next()
            .unwrap_or("")
            .split("\\t")
            .next()
            .unwrap_or("")
            .split('|')
            .next()
            .unwrap_or("")
            .trim()
            .to_string();
        if code > 0 && !name.is_empty() && name != "N/A" {
            map.insert(code, name);
        }
    }
    map
}

// --- Pure-Rust MT19937 matching ocgcore seed_seq & Fisher-Yates shuffle ---
struct Mt19937 {
    mt: [u32; 624],
    idx: usize,
}

impl Mt19937 {
    fn from_u32(seed: u32) -> Self {
        let mut mt = [0u32; 624];
        mt[0] = seed;
        for i in 1..624 {
            mt[i] = 1812433253u32
                .wrapping_mul(mt[i - 1] ^ (mt[i - 1] >> 30))
                .wrapping_add(i as u32);
        }
        Self { mt, idx: 624 }
    }

    fn from_seed_seq(seeds: &[u32]) -> Self {
        // C++ std::seed_seq::generate(begin, end) into 624 u32 state words
        let n = 624usize;
        let s = seeds.len();
        let mut state = [0x8b8b_8b8bu32; 624];
        let t = 5usize; // (624 >= 623) -> t = (624 - 11)/2? Standard C++: t = (n>=623)?11:(n>=68)?7:...
        let _ = t;
        let t = 11usize;
        let p = (n - t) / 2;
        let q = p + t;
        let m = n.max(s + 1);

        let hash_a = |v: u32| (v ^ (v >> 27)).wrapping_mul(1_664_525);
        let hash_d = |v: u32| (v ^ (v >> 27)).wrapping_mul(1_566_083_941);

        for k in 0..m {
            let i0 = k % n;
            let i1 = (k + p) % n;
            let i2 = (k + q) % n;
            let r1 = hash_a(state[i0] ^ state[(k + 1) % n] ^ state[(k + n - 1) % n]);
            let r2 = r1.wrapping_add(if k == 0 {
                s as u32
            } else if k <= s {
                (k as u32).wrapping_add(seeds[k - 1])
            } else {
                k as u32
            });
            state[i1] = state[i1].wrapping_add(r1);
            state[i2] = state[i2].wrapping_add(r2);
            state[i0] = r2;
        }
        for k in m..(m + n) {
            let i0 = k % n;
            let i1 = (k + p) % n;
            let i2 = (k + q) % n;
            let r3 = hash_d(
                state[i0]
                    .wrapping_add(state[(k + 1) % n])
                    .wrapping_add(state[(k + n - 1) % n]),
            );
            let r4 = r3.wrapping_sub(i0 as u32);
            state[i1] ^= r3;
            state[i2] ^= r4;
            state[i0] = r4;
        }
        // Standard C++ mt19937::seed(seed_seq): upper bit of state[0] is untouched by mask,
        // and if all lower bits are 0, state[0] = 0x80000000.
        if (state[0] & 0x8000_0000) == 0 && state[1..].iter().all(|&x| x == 0) {
            state[0] = 0x8000_0000;
        }
        Self { mt: state, idx: 624 }
    }

    fn twist(&mut self) {
        for i in 0..624 {
            let y = (self.mt[i] & 0x8000_0000) | (self.mt[(i + 1) % 624] & 0x7fff_ffff);
            let mut v = self.mt[(i + 397) % 624] ^ (y >> 1);
            if y & 1 != 0 {
                v ^= 0x9908_b0df;
            }
            self.mt[i] = v;
        }
        self.idx = 0;
    }

    fn next_u32(&mut self) -> u32 {
        if self.idx >= 624 {
            self.twist();
        }
        let mut y = self.mt[self.idx];
        self.idx += 1;
        y ^= y >> 11;
        y ^= (y << 7) & 0x9d2c_5680;
        y ^= (y << 15) & 0xefc6_0000;
        y ^= y >> 18;
        y
    }

    /// Lemire/ocgcore uniform int in [l, h]
    fn get_random_integer_v2(&mut self, l: usize, h: usize) -> usize {
        if h <= l {
            return l;
        }
        let range = (h - l + 1) as u64;
        let bound = (u32::MAX as u64 + 1) - ((u32::MAX as u64 + 1) % range);
        loop {
            let r = self.next_u32() as u64;
            if r < bound {
                return l + (r % range) as usize;
            }
        }
    }

    fn shuffle_vec(&mut self, v: &mut [u32]) {
        if v.len() < 2 {
            return;
        }
        for i in 0..(v.len() - 1) {
            let r = self.get_random_integer_v2(i, v.len() - 1);
            v.swap(i, r);
        }
    }
}

fn read_u32_le(buf: &[u8], off: &mut usize) -> Option<u32> {
    if *off + 4 > buf.len() {
        return None;
    }
    let v = u32::from_le_bytes([buf[*off], buf[*off + 1], buf[*off + 2], buf[*off + 3]]);
    *off += 4;
    Some(v)
}

fn read_utf16_name_40(buf: &[u8], off: &mut usize) -> Option<String> {
    if *off + 40 > buf.len() {
        return None;
    }
    let slice = &buf[*off..*off + 40];
    *off += 40;
    let mut u16s = Vec::with_capacity(20);
    for chunk in slice.chunks_exact(2) {
        let ch = u16::from_le_bytes([chunk[0], chunk[1]]);
        if ch == 0 {
            break;
        }
        u16s.push(ch);
    }
    Some(String::from_utf16_lossy(&u16s))
}

pub fn parse_yrp_bytes(file_name: &str, raw: &[u8]) -> Option<ParsedReplayInfo> {
    if raw.len() < 32 {
        return None;
    }
    let mut off = 0usize;
    let id = read_u32_le(raw, &mut off)?;
    let _version = read_u32_le(raw, &mut off)?;
    let flag = read_u32_le(raw, &mut off)?;
    let seed = read_u32_le(raw, &mut off)?;
    let datasize = read_u32_le(raw, &mut off)?;
    let start_time_raw = read_u32_le(raw, &mut off)?;
    let props = &raw[24..32];

    if id != REPLAY_ID_YRP1 && id != REPLAY_ID_YRP2 {
        return None;
    }
    if (flag & REPLAY_TAG) != 0 || (flag & REPLAY_SINGLE_MODE) != 0 {
        return None;
    }

    let mut seed_seq = [0u32; 8];
    let header_len = if id == REPLAY_ID_YRP2 {
        if raw.len() < 80 {
            return None;
        }
        let mut soff = 32usize;
        for s in &mut seed_seq {
            *s = read_u32_le(raw, &mut soff)?;
        }
        80usize
    } else {
        32usize
    };

    let payload_raw = &raw[header_len..];
    let payload: Vec<u8> = if (flag & REPLAY_COMPRESSED) != 0 {
        if datasize == 0 || datasize > 0x80000 {
            return None;
        }
        let mut lzma_stream = Vec::with_capacity(13 + payload_raw.len());
        lzma_stream.extend_from_slice(&props[..5]);
        lzma_stream.extend_from_slice(&(datasize as u64).to_le_bytes());
        lzma_stream.extend_from_slice(payload_raw);
        let mut cursor = Cursor::new(lzma_stream);
        let mut out = Vec::with_capacity(datasize as usize);
        lzma_rs::lzma_decompress(&mut cursor, &mut out).ok()?;
        out
    } else {
        payload_raw.to_vec()
    };

    let mut poff = 0usize;
    let p0 = read_utf16_name_40(&payload, &mut poff)?;
    let p1 = read_utf16_name_40(&payload, &mut poff)?;
    let _start_lp = read_u32_le(&payload, &mut poff)?;
    let start_hand = read_u32_le(&payload, &mut poff)?.clamp(1, 10) as usize;
    let _draw_count = read_u32_le(&payload, &mut poff)?;
    let duel_flag = read_u32_le(&payload, &mut poff)?;

    let mut decks_main_rev = Vec::with_capacity(2);
    let mut decks_extra_rev = Vec::with_capacity(2);
    for _ in 0..2 {
        let main_len = read_u32_le(&payload, &mut poff)? as usize;
        if main_len > 120 {
            return None;
        }
        let mut main = Vec::with_capacity(main_len);
        for _ in 0..main_len {
            main.push(read_u32_le(&payload, &mut poff)?);
        }
        let extra_len = read_u32_le(&payload, &mut poff)? as usize;
        if extra_len > 60 {
            return None;
        }
        let mut extra = Vec::with_capacity(extra_len);
        for _ in 0..extra_len {
            extra.push(read_u32_le(&payload, &mut poff)?);
        }
        decks_main_rev.push(main);
        decks_extra_rev.push(extra);
    }

    // Reconstruct opening hands via ocgcore-compatible MT19937 shuffle
    let mut sim_p0 = decks_main_rev[0].clone();
    let mut sim_p1 = decks_main_rev[1].clone();
    if (duel_flag & DUEL_PSEUDO_SHUFFLE) == 0 {
        let mut rng = if id == REPLAY_ID_YRP2 {
            Mt19937::from_seed_seq(&seed_seq)
        } else {
            let mut r0 = Mt19937::from_u32(seed);
            Mt19937::from_u32(r0.next_u32())
        };
        rng.shuffle_vec(&mut sim_p0);
        rng.shuffle_vec(&mut sim_p1);
    }
    let draw_top = |deck: &[u32]| -> Vec<u32> {
        let take = start_hand.min(deck.len());
        deck[deck.len() - take..].iter().rev().copied().collect()
    };
    let h0 = draw_top(&sim_p0);
    let h1 = draw_top(&sim_p1);

    // Reverse decks back to natural order for display/export
    let mut decks_main = decks_main_rev;
    let mut decks_extra = decks_extra_rev;
    for d in &mut decks_main {
        d.reverse();
    }
    for d in &mut decks_extra {
        d.reverse();
    }

    let start_time = if (flag & REPLAY_UNIFORM) != 0 {
        start_time_raw as i64
    } else {
        seed as i64
    };

    Some(ParsedReplayInfo {
        file_name: file_name.to_string(),
        start_time,
        players: vec![p0, p1],
        decks_main,
        decks_extra,
        hands: vec![h0, h1],
    })
}

fn load_telemetry_records(userdata_dir: &Path) -> Vec<RawTelemetryRecord> {
    let path = userdata_dir.join("match_telemetry.jsonl");
    let Ok(text) = fs::read_to_string(&path) else {
        return Vec::new();
    };
    let mut out = Vec::new();
    for line in text.lines() {
        let trimmed = line.trim();
        if trimmed.is_empty() {
            continue;
        }
        if let Ok(rec) = serde_json::from_str::<RawTelemetryRecord>(trimmed) {
            out.push(rec);
        }
    }
    out
}

fn load_recent_replays(userdata_dir: &Path, min_ts_sec: i64) -> Vec<ParsedReplayInfo> {
    let replay_dir = userdata_dir.join("replay");
    if !replay_dir.is_dir() {
        return Vec::new();
    }
    let mut files: Vec<(u64, PathBuf, String)> = Vec::new();
    for entry in WalkDir::new(&replay_dir).max_depth(2).into_iter().flatten() {
        if !entry.file_type().is_file() {
            continue;
        }
        let p = entry.path().to_path_buf();
        let fname = entry.file_name().to_string_lossy().to_string();
        if fname.eq_ignore_ascii_case("_LastReplay.yrp") || fname.eq_ignore_ascii_case("_LastReplay.yrp2") {
            continue;
        }
        let ext = p
            .extension()
            .and_then(|e| e.to_str())
            .map(|e| e.to_ascii_lowercase())
            .unwrap_or_default();
        if ext != "yrp" && ext != "yrp2" {
            continue;
        }
        let Ok(rel) = p.strip_prefix(&replay_dir) else {
            continue;
        };
        let rel_path = rel.to_string_lossy().replace('\\', "/");
        let mtime = entry
            .metadata()
            .ok()
            .and_then(|m| m.modified().ok())
            .and_then(|t| t.duration_since(std::time::UNIX_EPOCH).ok())
            .map(|d| d.as_secs())
            .unwrap_or(0);
        if min_ts_sec > 0 && (mtime as i64) < min_ts_sec - 86_400 {
            continue;
        }
        files.push((mtime, p, rel_path));
    }
    files.sort_by(|a, b| b.0.cmp(&a.0));
    files.truncate(120);

    let mut parsed = Vec::new();
    for (_, path, rel_path) in files {
        if let Ok(bytes) = fs::read(&path) {
            if let Some(info) = parse_yrp_bytes(&rel_path, &bytes) {
                parsed.push(info);
            }
        }
    }
    parsed.sort_by_key(|r| r.start_time);
    parsed
}

fn overrides_file_path(userdata_dir: &Path) -> PathBuf {
    userdata_dir.join("match_overrides.json")
}

fn load_match_overrides(userdata_dir: &Path) -> MatchOverridesFile {
    fs::read_to_string(overrides_file_path(userdata_dir))
        .ok()
        .and_then(|s| serde_json::from_str(&s).ok())
        .unwrap_or_default()
}

pub fn save_match_override(
    userdata_dir: &Path,
    match_key: &str,
    patch: MatchOverride,
) -> Result<(), String> {
    fs::create_dir_all(userdata_dir).map_err(|e| format!("创建用户目录失败: {e}"))?;
    let mut data = load_match_overrides(userdata_dir);
    data.overrides.insert(match_key.to_string(), patch);
    write_atomic_json(&overrides_file_path(userdata_dir), &data)
}

fn clean_deck_label(raw: &str) -> String {
    let s = raw.trim();
    if s.is_empty() {
        return String::new();
    }
    // Strip leading "[202610] " style prefix if present for cleaner card display
    if let Some(rest) = s.strip_prefix('[') {
        if let Some((_, after)) = rest.split_once(']') {
            let trimmed = after.trim();
            if !trimmed.is_empty() {
                return trimmed.to_string();
            }
        }
    }
    s.to_string()
}

pub fn build_enriched_arena_profile(
    arena: ArenaProfile,
    userdata_dir: &Path,
    official_snapshot: Option<&Path>,
    prerelease_snapshot: Option<&Path>,
    overlays_dir: &Path,
    enable_sc_official: bool,
) -> EnrichedArenaProfile {
    let catalog = official_snapshot
        .map(|off| CardCatalog::load(off, prerelease_snapshot, overlays_dir, enable_sc_official));
    let overrides = load_match_overrides(userdata_dir);
    let telemetry_rows = load_telemetry_records(userdata_dir);

    let min_ts_sec = arena
        .history
        .iter()
        .take(20)
        .filter(|m| m.timestamp_ms > 0)
        .map(|m| m.timestamp_ms / 1000)
        .min()
        .unwrap_or(0);
    let local_replays = load_recent_replays(userdata_dir, min_ts_sec);

    // Group telemetry rows by match_id
    let mut tele_groups: HashMap<String, Vec<RawTelemetryRecord>> = HashMap::new();
    for row in telemetry_rows {
        tele_groups.entry(row.match_id.clone()).or_default().push(row);
    }
    for games in tele_groups.values_mut() {
        games.sort_by_key(|g| (g.game_index, g.start_time));
    }

    let username = arena.stats.username.clone();
    let mut used_tele_ids: HashSet<String> = HashSet::new();
    let mut used_replays: HashSet<String> = HashSet::new();

    let matches = merge_matches_core(
        &username,
        &arena.history,
        &tele_groups,
        &local_replays,
        &overrides.overrides,
        catalog.as_ref(),
        &mut used_tele_ids,
        &mut used_replays,
    );

    EnrichedArenaProfile {
        stats: arena.stats,
        matches,
        trend: arena.trend,
    }
}

#[allow(clippy::too_many_arguments)]
fn merge_matches_core(
    username: &str,
    history: &[ArenaMatchRecord],
    tele_groups: &HashMap<String, Vec<RawTelemetryRecord>>,
    local_replays: &[ParsedReplayInfo],
    overrides: &HashMap<String, MatchOverride>,
    catalog: Option<&CardCatalog>,
    used_tele_ids: &mut HashSet<String>,
    used_replays: &mut HashSet<String>,
) -> Vec<EnrichedMatchRecord> {
    let mut replay_rel_by_basename: HashMap<String, String> = HashMap::new();
    for r in local_replays {
        let base = r
            .file_name
            .rsplit('/')
            .next()
            .unwrap_or(&r.file_name)
            .to_ascii_lowercase();
        replay_rel_by_basename
            .entry(base)
            .or_insert_with(|| r.file_name.clone());
    }

    let mut out = Vec::new();

    for rec in history.iter().take(20) {
        let ov = overrides.get(&rec.match_key);
        if ov.map(|o| o.hidden).unwrap_or(false) {
            continue;
        }

        let start_s = rec.timestamp_ms / 1000;
        let end_s = (rec.end_timestamp_ms / 1000).max(start_s + 60);

        // 1. Try matching kernel telemetry group by opponent + time window
        let matched_tele_id = tele_groups
            .iter()
            .filter(|(mid, games)| {
                if used_tele_ids.contains(*mid) || games.is_empty() {
                    return false;
                }
                let g0 = &games[0];
                let g_last = &games[games.len() - 1];
                let opp_ok = g0.opp_name == rec.opponent;
                let g_start = g0.start_time;
                let g_end = g_last.end_time.max(g_last.start_time);
                opp_ok && g_start <= end_s + 180 && g_end >= start_s - 180
            })
            .min_by_key(|(_, games)| (games[0].start_time - start_s).abs())
            .map(|(mid, _)| mid.clone());

        let (source, mut my_deck, mut opp_deck, mut games) = if let Some(mid) = matched_tele_id {
            used_tele_ids.insert(mid.clone());
            let rows = &tele_groups[&mid];
            let mut list = Vec::with_capacity(rows.len());
            let mut my_deck_label = String::new();
            let mut opp_deck_label = String::new();

            for (idx, r) in rows.iter().enumerate() {
                if my_deck_label.is_empty() {
                    let cleaned = clean_deck_label(&r.my_deck_name);
                    if !cleaned.is_empty() {
                        my_deck_label = cleaned;
                    } else if let Some(cat) = catalog {
                        if !r.my_main.is_empty() {
                            my_deck_label = cat.detect_archetype(&r.my_main, &r.my_extra);
                        }
                    }
                }
                if opp_deck_label.is_empty() {
                    if let Some(cat) = catalog {
                        if !r.opp_main.is_empty() {
                            opp_deck_label = cat.detect_archetype(&r.opp_main, &r.opp_extra);
                        }
                    }
                }
                list.push(MatchGameDetail {
                    game_index: if r.game_index > 0 { r.game_index } else { idx + 1 },
                    went_first: r.went_first,
                    result: r.result.clone(),
                    win_reason: r.win_reason,
                    start_time: r.start_time,
                    my_hand: r.my_hand.clone(),
                    opp_hand: r.opp_hand.clone(),
                    my_main: r.my_main.clone(),
                    my_extra: r.my_extra.clone(),
                    opp_main: r.opp_main.clone(),
                    opp_extra: r.opp_extra.clone(),
                    replay_file: if r.replay_file.is_empty() {
                        None
                    } else {
                        let base = r
                            .replay_file
                            .replace('\\', "/")
                            .rsplit('/')
                            .next()
                            .unwrap_or(&r.replay_file)
                            .to_ascii_lowercase();
                        Some(
                            replay_rel_by_basename
                                .get(&base)
                                .cloned()
                                .unwrap_or_else(|| r.replay_file.clone()),
                        )
                    },
                });
            }
            if my_deck_label.is_empty() {
                my_deck_label = "我方卡组".to_string();
            }
            if opp_deck_label.is_empty() {
                opp_deck_label = "未知卡组".to_string();
            }
            ("telemetry".to_string(), my_deck_label, opp_deck_label, list)
        } else {
            // 2. Fallback: match historical .yrp replays in userdata/replay/
            let mut matched_reps: Vec<&ParsedReplayInfo> = local_replays
                .iter()
                .filter(|r| {
                    if used_replays.contains(&r.file_name) || r.players.len() < 2 {
                        return false;
                    }
                    let has_me = r.players.iter().any(|p| p == username);
                    let has_opp = r.players.iter().any(|p| p == &rec.opponent);
                    has_me && has_opp && r.start_time >= start_s - 180 && r.start_time <= end_s + 180
                })
                .collect();
            matched_reps.sort_by_key(|r| r.start_time);
            matched_reps.truncate(3);

            if !matched_reps.is_empty() {
                let mut list = Vec::with_capacity(matched_reps.len());
                let mut my_deck_label = String::new();
                let mut opp_deck_label = String::new();
                let total = matched_reps.len();

                for (idx, rep) in matched_reps.iter().enumerate() {
                    used_replays.insert(rep.file_name.clone());
                    let went_first = rep.players[0] == username;
                    let my_slot = if went_first { 0 } else { 1 };
                    let opp_slot = 1 - my_slot;

                    if my_deck_label.is_empty() {
                        if let Some(cat) = catalog {
                            my_deck_label = cat
                                .detect_archetype(&rep.decks_main[my_slot], &rep.decks_extra[my_slot]);
                        }
                    }
                    if opp_deck_label.is_empty() {
                        if let Some(cat) = catalog {
                            opp_deck_label = cat.detect_archetype(
                                &rep.decks_main[opp_slot],
                                &rep.decks_extra[opp_slot],
                            );
                        }
                    }

                    // Infer deterministic per-game result when unambiguous:
                    // - 2 games & match won/lost -> both games won/lost
                    // - 3 games & deciding G3 -> G3 matches overall match result
                    let inferred_res = match (total, idx, rec.result.as_str()) {
                        (1, 0, "胜利") | (2, _, "胜利") => "win",
                        (1, 0, "败北") | (2, _, "败北") => "lose",
                        (3, 2, "胜利") => "win",
                        (3, 2, "败北") => "lose",
                        _ => "unknown",
                    };

                    list.push(MatchGameDetail {
                        game_index: idx + 1,
                        went_first,
                        result: inferred_res.to_string(),
                        win_reason: 0,
                        start_time: rep.start_time,
                        my_hand: rep.hands[my_slot].clone(),
                        opp_hand: rep.hands[opp_slot].clone(),
                        my_main: rep.decks_main[my_slot].clone(),
                        my_extra: rep.decks_extra[my_slot].clone(),
                        opp_main: rep.decks_main[opp_slot].clone(),
                        opp_extra: rep.decks_extra[opp_slot].clone(),
                        replay_file: Some(rep.file_name.clone()),
                    });
                }

                if my_deck_label.is_empty() {
                    my_deck_label = "我方卡组".to_string();
                }
                if opp_deck_label.is_empty() {
                    opp_deck_label = "未知卡组".to_string();
                }
                ("replay".to_string(), my_deck_label, opp_deck_label, list)
            } else {
                (
                    "mycard_only".to_string(),
                    String::new(),
                    String::new(),
                    Vec::new(),
                )
            }
        };

        // 3. Apply user manual overrides
        let mut note = None;
        if let Some(o) = ov {
            if let Some(md) = o.my_deck_name.as_deref().map(str::trim).filter(|s| !s.is_empty()) {
                my_deck = md.to_string();
            }
            if let Some(od) = o.opp_deck_name.as_deref().map(str::trim).filter(|s| !s.is_empty()) {
                opp_deck = od.to_string();
            }
            if let Some(gr) = &o.game_results {
                for (g, res) in games.iter_mut().zip(gr.iter()) {
                    if matches!(res.as_str(), "win" | "lose" | "draw" | "unknown") {
                        g.result = res.clone();
                    }
                }
            }
            note = o.note.clone().filter(|s| !s.trim().is_empty());
        }

        out.push(EnrichedMatchRecord {
            match_key: rec.match_key.clone(),
            time: rec.time.clone(),
            timestamp_ms: rec.timestamp_ms,
            end_timestamp_ms: rec.end_timestamp_ms,
            opponent: rec.opponent.clone(),
            result: rec.result.clone(),
            my_score: rec.my_score,
            opp_score: rec.opp_score,
            has_delta: rec.has_delta,
            delta: rec.delta,
            pt_after: rec.pt_after,
            source,
            my_deck_name: my_deck,
            opp_deck_name: opp_deck,
            note,
            games,
        });
    }

    out
}

fn read_card_image_bytes(
    card_id: u32,
    ypk_archive: &mut Option<ZipArchive<File>>,
    prerelease_snapshot: Option<&Path>,
    official_snapshot: &Path,
) -> Option<Vec<u8>> {
    let jpg_name = format!("pics/{card_id}.jpg");
    if let Some(zip) = ypk_archive.as_mut() {
        if let Ok(mut entry) = zip.by_name(&jpg_name) {
            let mut buf = Vec::new();
            if entry.read_to_end(&mut buf).is_ok() && !buf.is_empty() {
                return Some(buf);
            }
        }
    }
    if let Some(pre) = prerelease_snapshot {
        let p = pre.join("pics").join(format!("{card_id}.jpg"));
        if let Ok(b) = fs::read(&p) {
            if !b.is_empty() {
                return Some(b);
            }
        }
    }
    let off_p = official_snapshot.join("pics").join(format!("{card_id}.jpg"));
    if let Ok(b) = fs::read(&off_p) {
        if !b.is_empty() {
            return Some(b);
        }
    }
    None
}

pub fn resolve_card_previews(
    card_ids: &[u32],
    official_snapshot: &Path,
    prerelease_snapshot: Option<&Path>,
    overlays_dir: &Path,
    pics_mode: &str,
    enable_sc_official: bool,
    include_images: bool,
) -> Vec<CardPreviewInfo> {
    let catalog = CardCatalog::load(
        official_snapshot,
        prerelease_snapshot,
        overlays_dir,
        enable_sc_official,
    );

    let mut ypk_archive = if include_images {
        let ypk_path = match pics_mode {
            "jp" => Some(overlays_dir.join("pics_jp").join("jp_pics.ypk")),
            "sc" => Some(overlays_dir.join("pics_sc").join("sc_pics.ypk")),
            _ => None,
        };
        ypk_path
            .filter(|p| p.is_file())
            .and_then(|p| File::open(p).ok())
            .and_then(|f| ZipArchive::new(f).ok())
    } else {
        None
    };

    let mut unique = Vec::new();
    let mut seen = HashSet::new();
    for &id in card_ids {
        if id > 0 && seen.insert(id) {
            unique.push(id);
        }
    }

    unique
        .into_iter()
        .map(|id| {
            let image_data_url = if include_images {
                read_card_image_bytes(id, &mut ypk_archive, prerelease_snapshot, official_snapshot)
                    .map(|bytes| {
                        let mime = if bytes.starts_with(&[0x89, 0x50, 0x4E, 0x47]) {
                            "image/png"
                        } else {
                            "image/jpeg"
                        };
                        let b64 = base64::engine::general_purpose::STANDARD.encode(&bytes);
                        format!("data:{mime};base64,{b64}")
                    })
            } else {
                None
            };
            CardPreviewInfo {
                id,
                name: catalog.card_name(id),
                type_label: catalog.type_label(id),
                image_data_url,
            }
        })
        .collect()
}

pub fn export_match_deck_to_ydk(
    userdata_dir: &Path,
    raw_name: &str,
    main: &[u32],
    extra: &[u32],
) -> Result<String, String> {
    if main.is_empty() && extra.is_empty() {
        return Err("该局未记录卡组数据，无法导出。".to_string());
    }
    let deck_dir = userdata_dir.join("deck");
    fs::create_dir_all(&deck_dir).map_err(|e| format!("创建 deck 目录失败: {e}"))?;

    let mut safe: String = raw_name
        .trim()
        .chars()
        .map(|c| match c {
            '<' | '>' | ':' | '"' | '/' | '\\' | '|' | '?' | '*' => '_',
            c if c.is_control() => '_',
            _ => c,
        })
        .collect();
    if safe.is_empty() {
        safe = "imported_match_deck".to_string();
    }

    let mut candidate = deck_dir.join(format!("{safe}.ydk"));
    let mut suffix = 2usize;
    while candidate.exists() {
        candidate = deck_dir.join(format!("{safe}_{suffix}.ydk"));
        suffix += 1;
    }

    let mut content = String::from("#created by YGOPro-HTmod\n#main\n");
    for &id in main {
        content.push_str(&format!("{id}\n"));
    }
    content.push_str("#extra\n");
    for &id in extra {
        content.push_str(&format!("{id}\n"));
    }
    content.push_str("!side\n");

    fs::write(&candidate, content).map_err(|e| format!("写入卡组文件失败: {e}"))?;
    let rel = candidate
        .file_name()
        .map(|n| n.to_string_lossy().to_string())
        .unwrap_or_else(|| format!("{safe}.ydk"));
    Ok(rel)
}

fn replay_index_cache_path(userdata_dir: &Path) -> PathBuf {
    userdata_dir.join("replay_index_cache.json")
}

pub fn list_enriched_replays(
    userdata_dir: &Path,
    official_snapshot: Option<&Path>,
    prerelease_snapshot: Option<&Path>,
    overlays_dir: &Path,
    enable_sc_official: bool,
    my_username: Option<&str>,
) -> Vec<EnrichedReplaySummary> {
    let raw_replays = crate::decks_replays::list_local_replays(userdata_dir);
    if raw_replays.is_empty() {
        return Vec::new();
    }

    let catalog_sig = format!(
        "v{}|{}|{}|{}",
        REPLAY_INDEX_CACHE_VERSION,
        official_snapshot
            .and_then(|p| p.file_name())
            .and_then(|s| s.to_str())
            .unwrap_or("none"),
        prerelease_snapshot
            .and_then(|p| p.file_name())
            .and_then(|s| s.to_str())
            .unwrap_or("none"),
        enable_sc_official
    );

    let cache_path = replay_index_cache_path(userdata_dir);
    let mut cache: ReplayIndexCacheFile = fs::read_to_string(&cache_path)
        .ok()
        .and_then(|s| serde_json::from_str(&s).ok())
        .filter(|c: &ReplayIndexCacheFile| {
            c.version == REPLAY_INDEX_CACHE_VERSION && c.catalog_sig == catalog_sig
        })
        .unwrap_or_else(|| ReplayIndexCacheFile {
            version: REPLAY_INDEX_CACHE_VERSION,
            catalog_sig: catalog_sig.clone(),
            entries: HashMap::new(),
        });

    // Reuse entries by (basename, size_bytes, modified_ms) so moving replays across categories skips LZMA re-parse.
    let mut reusable_by_sig: HashMap<(String, u64, u64), CachedReplayEntry> = HashMap::new();
    for (k, v) in &cache.entries {
        let base = k.rsplit('/').next().unwrap_or(k).to_ascii_lowercase();
        reusable_by_sig
            .entry((base, v.size_bytes, v.modified_ms))
            .or_insert_with(|| v.clone());
    }

    let mut dirty = false;
    let mut missed_indices: Vec<usize> = Vec::new();
    for (idx, r) in raw_replays.iter().enumerate() {
        let hit = cache
            .entries
            .get(&r.rel_path)
            .map(|e| e.size_bytes == r.size_bytes && e.modified_ms == r.modified_ms)
            .unwrap_or(false);
        if !hit {
            let sig = (
                r.file_name.to_ascii_lowercase(),
                r.size_bytes,
                r.modified_ms,
            );
            if let Some(reused) = reusable_by_sig.get(&sig) {
                cache.entries.insert(r.rel_path.clone(), reused.clone());
                dirty = true;
            } else {
                missed_indices.push(idx);
            }
        }
    }

    if !missed_indices.is_empty() {
        let catalog = official_snapshot.map(|off| {
            CardCatalog::load(off, prerelease_snapshot, overlays_dir, enable_sc_official)
        });
        let replay_dir = userdata_dir.join("replay");
        for idx in missed_indices {
            let r = &raw_replays[idx];
            let path = replay_dir.join(&r.rel_path);
            let entry = match fs::read(&path)
                .ok()
                .and_then(|bytes| parse_yrp_bytes(&r.rel_path, &bytes))
            {
                Some(info) => {
                    let detected_decks: Vec<String> = (0..2)
                        .map(|slot| {
                            let main = info.decks_main.get(slot).map(Vec::as_slice).unwrap_or(&[]);
                            let extra = info.decks_extra.get(slot).map(Vec::as_slice).unwrap_or(&[]);
                            catalog
                                .as_ref()
                                .map(|c| c.detect_archetype(main, extra))
                                .unwrap_or_else(|| "未知卡组".to_string())
                        })
                        .collect();
                    CachedReplayEntry {
                        size_bytes: r.size_bytes,
                        modified_ms: r.modified_ms,
                        parsed: true,
                        start_time: info.start_time,
                        players: info.players,
                        detected_decks,
                        hands: info.hands,
                        decks_main: info.decks_main,
                        decks_extra: info.decks_extra,
                    }
                }
                None => CachedReplayEntry {
                    size_bytes: r.size_bytes,
                    modified_ms: r.modified_ms,
                    parsed: false,
                    ..CachedReplayEntry::default()
                },
            };
            cache.entries.insert(r.rel_path.clone(), entry);
            dirty = true;
        }
    }

    let valid_files: HashSet<&str> = raw_replays.iter().map(|r| r.rel_path.as_str()).collect();
    let before_len = cache.entries.len();
    cache.entries.retain(|k, _| valid_files.contains(k.as_str()));
    if cache.entries.len() != before_len {
        dirty = true;
    }

    if dirty {
        let _ = fs::create_dir_all(userdata_dir);
        let _ = write_atomic_json(&cache_path, &cache);
    }

    let mut tele_by_file: HashMap<String, RawTelemetryRecord> = HashMap::new();
    for rec in load_telemetry_records(userdata_dir) {
        let key = rec.replay_file.trim().to_ascii_lowercase();
        if !key.is_empty() {
            tele_by_file.insert(key, rec);
        }
    }

    let mut my_names: Vec<String> = Vec::new();
    if let Some(u) = my_username.map(str::trim).filter(|s| !s.is_empty()) {
        my_names.push(u.to_ascii_lowercase());
    }
    let sys_nick = crate::system_conf::load_system_conf(userdata_dir).nickname;
    let trimmed_nick = sys_nick.trim();
    if !trimmed_nick.is_empty() && !trimmed_nick.eq_ignore_ascii_case("player") {
        let lower = trimmed_nick.to_ascii_lowercase();
        if !my_names.contains(&lower) {
            my_names.push(lower);
        }
    }

    let mut out = Vec::with_capacity(raw_replays.len());
    for r in raw_replays {
        let cached = cache.entries.get(&r.rel_path);
        let tele = tele_by_file.get(&r.file_name.to_ascii_lowercase());

        if let Some(t) = tele {
            let my_slot = if t.went_first { 0 } else { 1 };
            let opp_slot = 1 - my_slot;
            let cached_parsed = cached.map(|c| c.parsed).unwrap_or(false);

            let pick_deck_name = |slot: usize| -> String {
                cached
                    .filter(|c| c.parsed)
                    .and_then(|c| c.detected_decks.get(slot))
                    .cloned()
                    .filter(|s| !s.is_empty())
                    .unwrap_or_else(|| "未知卡组".to_string())
            };
            let my_deck_clean = clean_deck_label(&t.my_deck_name);
            let my_deck_name = if !my_deck_clean.is_empty() {
                my_deck_clean
            } else {
                pick_deck_name(my_slot)
            };
            let opp_deck_name = pick_deck_name(opp_slot);

            let fallback_vec = |getter: fn(&CachedReplayEntry) -> &Vec<Vec<u32>>, slot: usize| {
                cached
                    .filter(|c| c.parsed)
                    .and_then(|c| getter(c).get(slot))
                    .cloned()
                    .unwrap_or_default()
            };

            let my_hand = if !t.my_hand.is_empty() {
                t.my_hand.clone()
            } else {
                fallback_vec(|c| &c.hands, my_slot)
            };
            let opp_hand = if !t.opp_hand.is_empty() {
                t.opp_hand.clone()
            } else {
                fallback_vec(|c| &c.hands, opp_slot)
            };
            let my_main = if !t.my_main.is_empty() {
                t.my_main.clone()
            } else {
                fallback_vec(|c| &c.decks_main, my_slot)
            };
            let my_extra = if !t.my_extra.is_empty() {
                t.my_extra.clone()
            } else {
                fallback_vec(|c| &c.decks_extra, my_slot)
            };
            let opp_main = if !t.opp_main.is_empty() {
                t.opp_main.clone()
            } else {
                fallback_vec(|c| &c.decks_main, opp_slot)
            };
            let opp_extra = if !t.opp_extra.is_empty() {
                t.opp_extra.clone()
            } else {
                fallback_vec(|c| &c.decks_extra, opp_slot)
            };

            let result = if t.result.trim().is_empty() {
                "unknown".to_string()
            } else {
                t.result.trim().to_string()
            };

            out.push(EnrichedReplaySummary {
                name: r.name,
                file_name: r.file_name,
                category: r.category,
                rel_path: r.rel_path,
                size_bytes: r.size_bytes,
                modified_ms: r.modified_ms,
                modified_at: r.modified_at,
                parsed: true,
                perspective_known: true,
                start_time: if t.start_time > 0 {
                    t.start_time
                } else if cached_parsed {
                    cached.map(|c| c.start_time).unwrap_or(0)
                } else {
                    0
                },
                my_name: t.my_name.clone(),
                opp_name: t.opp_name.clone(),
                my_deck_name,
                opp_deck_name,
                went_first: t.went_first,
                result,
                my_hand,
                opp_hand,
                my_main,
                my_extra,
                opp_main,
                opp_extra,
            });
            continue;
        }

        if let Some(c) = cached.filter(|c| c.parsed && c.players.len() >= 2) {
            let p0_lower = c.players[0].trim().to_ascii_lowercase();
            let p1_lower = c.players[1].trim().to_ascii_lowercase();
            let match_p0 = my_names.iter().any(|n| n == &p0_lower);
            let match_p1 = my_names.iter().any(|n| n == &p1_lower);

            let (my_slot, opp_slot, went_first, perspective_known) = if match_p0 {
                (0, 1, true, true)
            } else if match_p1 {
                (1, 0, false, true)
            } else {
                (0, 1, true, false)
            };

            out.push(EnrichedReplaySummary {
                name: r.name,
                file_name: r.file_name,
                category: r.category,
                rel_path: r.rel_path,
                size_bytes: r.size_bytes,
                modified_ms: r.modified_ms,
                modified_at: r.modified_at,
                parsed: true,
                perspective_known,
                start_time: c.start_time,
                my_name: c.players.get(my_slot).cloned().unwrap_or_default(),
                opp_name: c.players.get(opp_slot).cloned().unwrap_or_default(),
                my_deck_name: c
                    .detected_decks
                    .get(my_slot)
                    .cloned()
                    .unwrap_or_else(|| "未知卡组".to_string()),
                opp_deck_name: c
                    .detected_decks
                    .get(opp_slot)
                    .cloned()
                    .unwrap_or_else(|| "未知卡组".to_string()),
                went_first,
                result: "unknown".to_string(),
                my_hand: c.hands.get(my_slot).cloned().unwrap_or_default(),
                opp_hand: c.hands.get(opp_slot).cloned().unwrap_or_default(),
                my_main: c.decks_main.get(my_slot).cloned().unwrap_or_default(),
                my_extra: c.decks_extra.get(my_slot).cloned().unwrap_or_default(),
                opp_main: c.decks_main.get(opp_slot).cloned().unwrap_or_default(),
                opp_extra: c.decks_extra.get(opp_slot).cloned().unwrap_or_default(),
            });
        } else {
            out.push(EnrichedReplaySummary {
                name: r.name,
                file_name: r.file_name,
                category: r.category,
                rel_path: r.rel_path,
                size_bytes: r.size_bytes,
                modified_ms: r.modified_ms,
                modified_at: r.modified_at,
                parsed: false,
                perspective_known: false,
                start_time: 0,
                my_name: String::new(),
                opp_name: String::new(),
                my_deck_name: String::new(),
                opp_deck_name: String::new(),
                went_first: true,
                result: "unknown".to_string(),
                my_hand: Vec::new(),
                opp_hand: Vec::new(),
                my_main: Vec::new(),
                my_extra: Vec::new(),
                opp_main: Vec::new(),
                opp_extra: Vec::new(),
            });
        }
    }

    out
}

pub fn auto_classify_new_mycard_replays(
    userdata_dir: &Path,
    pre_snapshot: &HashSet<String>,
    match_started_sec: i64,
    match_host: &str,
    username: &str,
) -> Result<usize, String> {
    let replay_root = userdata_dir.join("replay");
    if !replay_root.is_dir() {
        return Ok(0);
    }

    let mut candidates: Vec<String> = Vec::new();
    let mut seen_lower: HashSet<String> = HashSet::new();
    let user_lower = username.trim().to_ascii_lowercase();

    // 1. Primary: exact telemetry records from this match session
    for rec in load_telemetry_records(userdata_dir) {
        let base = rec
            .replay_file
            .replace('\\', "/")
            .rsplit('/')
            .next()
            .unwrap_or("")
            .trim()
            .to_string();
        if base.is_empty()
            || base.eq_ignore_ascii_case("_LastReplay.yrp")
            || base.eq_ignore_ascii_case("_LastReplay.yrp2")
        {
            continue;
        }
        if rec.start_time >= match_started_sec - 15
            && rec.host.trim().eq_ignore_ascii_case(match_host.trim())
            && replay_root.join(&base).is_file()
            && seen_lower.insert(base.to_ascii_lowercase())
        {
            candidates.push(base);
        }
    }

    // 2. Fallback: new root replay files created during this match whose players include `username`
    for entry in fs::read_dir(&replay_root).into_iter().flatten().flatten() {
        let p = entry.path();
        if !p.is_file() {
            continue;
        }
        let ext = p
            .extension()
            .and_then(|e| e.to_str())
            .map(|e| e.to_ascii_lowercase())
            .unwrap_or_default();
        if ext != "yrp" && ext != "yrp2" {
            continue;
        }
        let fname = entry.file_name().to_string_lossy().to_string();
        let lower = fname.to_ascii_lowercase();
        if lower == "_lastreplay.yrp"
            || lower == "_lastreplay.yrp2"
            || pre_snapshot.contains(&lower)
            || seen_lower.contains(&lower)
        {
            continue;
        }
        let mtime = entry
            .metadata()
            .ok()
            .and_then(|m| m.modified().ok())
            .and_then(|t| t.duration_since(std::time::UNIX_EPOCH).ok())
            .map(|d| d.as_secs() as i64)
            .unwrap_or(0);
        if mtime < match_started_sec - 10 {
            continue;
        }
        if let Ok(bytes) = fs::read(&p) {
            if let Some(info) = parse_yrp_bytes(&fname, &bytes) {
                let player_match = !user_lower.is_empty()
                    && info
                        .players
                        .iter()
                        .any(|pl| pl.trim().to_ascii_lowercase() == user_lower);
                if player_match && seen_lower.insert(lower) {
                    candidates.push(fname);
                }
            }
        }
    }

    if candidates.is_empty() {
        return Ok(0);
    }
    crate::decks_replays::move_replays_to_category(
        userdata_dir,
        &candidates,
        Some(crate::decks_replays::MYCARD_REPLAY_CATEGORY),
    )
}

pub fn organize_existing_mycard_replays(
    userdata_dir: &Path,
    my_username: Option<&str>,
) -> Result<usize, String> {
    let replay_root = userdata_dir.join("replay");
    if !replay_root.is_dir() {
        return Ok(0);
    }

    let mut tele_mycard_files: HashSet<String> = HashSet::new();
    for rec in load_telemetry_records(userdata_dir) {
        let host_l = rec.host.trim().to_ascii_lowercase();
        if host_l.contains("moenext") || host_l.contains("mycard") {
            let base = rec
                .replay_file
                .replace('\\', "/")
                .rsplit('/')
                .next()
                .unwrap_or("")
                .trim()
                .to_ascii_lowercase();
            if !base.is_empty() {
                tele_mycard_files.insert(base);
            }
        }
    }

    let mut my_names: Vec<String> = Vec::new();
    if let Some(u) = my_username.map(str::trim).filter(|s| !s.is_empty()) {
        my_names.push(u.to_ascii_lowercase());
    }
    let sys_nick = crate::system_conf::load_system_conf(userdata_dir).nickname;
    let trimmed_nick = sys_nick.trim();
    if !trimmed_nick.is_empty() && !trimmed_nick.eq_ignore_ascii_case("player") {
        let lower = trimmed_nick.to_ascii_lowercase();
        if !my_names.contains(&lower) {
            my_names.push(lower);
        }
    }

    let ts_re = regex::Regex::new(r"^\d{4}-\d{2}-\d{2}[ _]\d{2}-\d{2}-\d{2}").ok();
    let mut to_move: Vec<String> = Vec::new();

    for entry in fs::read_dir(&replay_root).into_iter().flatten().flatten() {
        let p = entry.path();
        if !p.is_file() {
            continue;
        }
        let ext = p
            .extension()
            .and_then(|e| e.to_str())
            .map(|e| e.to_ascii_lowercase())
            .unwrap_or_default();
        if ext != "yrp" && ext != "yrp2" {
            continue;
        }
        let fname = entry.file_name().to_string_lossy().to_string();
        let lower = fname.to_ascii_lowercase();
        if lower == "_lastreplay.yrp" || lower == "_lastreplay.yrp2" {
            continue;
        }

        if tele_mycard_files.contains(&lower) {
            to_move.push(fname);
            continue;
        }

        let is_ts_named = ts_re
            .as_ref()
            .map(|re| re.is_match(&fname))
            .unwrap_or(false);
        if !is_ts_named || my_names.is_empty() {
            continue;
        }

        if let Ok(bytes) = fs::read(&p) {
            if let Some(info) = parse_yrp_bytes(&fname, &bytes) {
                let matches_me = info
                    .players
                    .iter()
                    .any(|pl| my_names.iter().any(|m| m == &pl.trim().to_ascii_lowercase()));
                if matches_me {
                    to_move.push(fname);
                }
            }
        }
    }

    if to_move.is_empty() {
        return Ok(0);
    }
    crate::decks_replays::move_replays_to_category(
        userdata_dir,
        &to_move,
        Some(crate::decks_replays::MYCARD_REPLAY_CATEGORY),
    )
}

#[cfg(test)]
mod tests {
    use super::*;

    fn encode_utf16_40(s: &str) -> [u8; 40] {
        let mut out = [0u8; 40];
        for (i, ch) in s.encode_utf16().take(19).enumerate() {
            let b = ch.to_le_bytes();
            out[i * 2] = b[0];
            out[i * 2 + 1] = b[1];
        }
        out
    }

    #[test]
    fn parse_yrp2_replay_and_reconstruct_hands() {
        let mut payload = Vec::new();
        payload.extend_from_slice(&encode_utf16_40("BLG Knight"));
        payload.extend_from_slice(&encode_utf16_40("红裤衩靓仔"));
        payload.extend_from_slice(&8000u32.to_le_bytes()); // start_lp
        payload.extend_from_slice(&5u32.to_le_bytes()); // start_hand
        payload.extend_from_slice(&1u32.to_le_bytes()); // draw_count
        payload.extend_from_slice(&0u32.to_le_bytes()); // duel_flag

        // Deck 0: 40 cards, Deck 1: 40 cards
        for base in [10000u32, 20000u32] {
            payload.extend_from_slice(&40u32.to_le_bytes());
            for i in 0..40u32 {
                payload.extend_from_slice(&(base + i).to_le_bytes());
            }
            payload.extend_from_slice(&2u32.to_le_bytes());
            payload.extend_from_slice(&(base + 900).to_le_bytes());
            payload.extend_from_slice(&(base + 901).to_le_bytes());
        }

        let mut comp_full = Vec::new();
        lzma_rs::lzma_compress(&mut Cursor::new(&payload), &mut comp_full).unwrap();
        assert!(comp_full.len() > 13);

        let mut raw = Vec::new();
        raw.extend_from_slice(&REPLAY_ID_YRP2.to_le_bytes());
        raw.extend_from_slice(&0x1362u32.to_le_bytes());
        raw.extend_from_slice(&(REPLAY_COMPRESSED | REPLAY_UNIFORM).to_le_bytes());
        raw.extend_from_slice(&0u32.to_le_bytes());
        raw.extend_from_slice(&(payload.len() as u32).to_le_bytes());
        raw.extend_from_slice(&1_735_000_000u32.to_le_bytes());
        raw.extend_from_slice(&comp_full[0..5]);
        raw.extend_from_slice(&[0u8; 3]); // props padding to 8 bytes
        for i in 1..=8u32 {
            raw.extend_from_slice(&(i * 1234567).to_le_bytes());
        }
        raw.extend_from_slice(&[1u8; 16]); // header_version + reserved
        raw.extend_from_slice(&comp_full[13..]);

        let parsed = parse_yrp_bytes("test.yrp", &raw).expect("should parse yrp2");
        assert_eq!(parsed.start_time, 1_735_000_000);
        assert_eq!(parsed.players[0], "BLG Knight");
        assert_eq!(parsed.players[1], "红裤衩靓仔");
        assert_eq!(parsed.decks_main[0].len(), 40);
        assert_eq!(parsed.decks_extra[1].len(), 2);
        assert_eq!(parsed.hands[0].len(), 5);
        assert_eq!(parsed.hands[1].len(), 5);
    }

    #[test]
    fn detect_archetype_filters_staples_and_combines_hybrid() {
        let mut setnames = HashMap::new();
        setnames.insert(0x201, "奥艺".to_string());
        setnames.insert(0x202, "狱神".to_string());
        setnames.insert(0x203, "星宿".to_string());

        let mut cards = HashMap::new();
        // Staples with decoy setcodes should be ignored
        cards.insert(14558127, CardMeta { name: "灰流丽".into(), setcode: 0x203, card_type: 0x21 });
        cards.insert(23434538, CardMeta { name: "增殖的G".into(), setcode: 0x203, card_type: 0x21 });
        // Hybrid deck: 6 奥艺 + 5 狱神
        for id in 1..=6u32 {
            cards.insert(id, CardMeta { name: format!("奥艺{id}"), setcode: 0x201, card_type: 0x21 });
        }
        for id in 11..=15u32 {
            cards.insert(id, CardMeta { name: format!("狱神{id}"), setcode: 0x202, card_type: 0x21 });
        }
        let catalog = CardCatalog { cards, setnames };
        let main = vec![14558127, 14558127, 14558127, 23434538, 23434538, 1, 2, 3, 4, 5, 6, 11, 12, 13, 14, 15];
        assert_eq!(catalog.detect_archetype(&main, &[]), "奥艺+狱神");

        let parsed = parse_setnames_from_text("!setname 0x201 狱神\\t獄神\n!setname 0x203 星宿\tドラゴンテイル\n");
        assert_eq!(parsed.get(&0x201).map(String::as_str), Some("狱神"));
        assert_eq!(parsed.get(&0x203).map(String::as_str), Some("星宿"));
    }

    #[test]
    fn merge_mycard_history_with_telemetry_and_overrides() {
        let history = vec![ArenaMatchRecord {
            match_key: "mc:1735000000000:红裤衩靓仔".to_string(),
            time: "2026-12-24 22:22".to_string(),
            timestamp_ms: 1_735_000_000_000,
            end_timestamp_ms: 1_735_000_600_000,
            opponent: "红裤衩靓仔".to_string(),
            result: "败北".to_string(),
            my_score: Some(1),
            opp_score: Some(2),
            has_delta: true,
            delta: -12.9,
            pt_after: Some(1187.0),
        }];

        let mut tele_groups = HashMap::new();
        tele_groups.insert(
            "m_1".to_string(),
            vec![
                RawTelemetryRecord {
                    match_id: "m_1".into(),
                    game_index: 1,
                    is_match: true,
                    start_time: 1_735_000_010,
                    end_time: 1_735_000_180,
                    host: "tiramisu".into(),
                    port: 8911,
                    my_name: "BLG Knight".into(),
                    opp_name: "红裤衩靓仔".into(),
                    my_deck_name: "[202610] 奥艺狱神".into(),
                    went_first: false,
                    result: "win".into(),
                    win_reason: 0,
                    my_hand: vec![1, 2, 3, 4, 5],
                    opp_hand: vec![6, 7, 8, 9, 10],
                    my_main: vec![1, 2],
                    my_extra: vec![],
                    opp_main: vec![6, 7],
                    opp_extra: vec![],
                    replay_file: "g1.yrp".into(),
                },
                RawTelemetryRecord {
                    match_id: "m_1".into(),
                    game_index: 2,
                    is_match: true,
                    start_time: 1_735_000_200,
                    end_time: 1_735_000_390,
                    host: "tiramisu".into(),
                    port: 8911,
                    my_name: "BLG Knight".into(),
                    opp_name: "红裤衩靓仔".into(),
                    my_deck_name: "[202610] 奥艺狱神".into(),
                    went_first: false,
                    result: "lose".into(),
                    win_reason: 1,
                    my_hand: vec![1, 2, 3, 4, 5],
                    opp_hand: vec![6, 7, 8, 9, 10],
                    my_main: vec![1, 2],
                    my_extra: vec![],
                    opp_main: vec![6, 7],
                    opp_extra: vec![],
                    replay_file: "g2.yrp".into(),
                },
            ],
        );

        let mut overrides = HashMap::new();
        overrides.insert(
            "mc:1735000000000:红裤衩靓仔".to_string(),
            MatchOverride {
                my_deck_name: None,
                opp_deck_name: Some("星宿".to_string()),
                game_results: None,
                note: Some("G3卡手".to_string()),
                hidden: false,
            },
        );

        let mut used_t = HashSet::new();
        let mut used_r = HashSet::new();
        let merged = merge_matches_core(
            "BLG Knight",
            &history,
            &tele_groups,
            &[],
            &overrides,
            None,
            &mut used_t,
            &mut used_r,
        );
        assert_eq!(merged.len(), 1);
        assert_eq!(merged[0].source, "telemetry");
        assert_eq!(merged[0].my_deck_name, "奥艺狱神");
        assert_eq!(merged[0].opp_deck_name, "星宿");
        assert_eq!(merged[0].note.as_deref(), Some("G3卡手"));
        assert_eq!(merged[0].games.len(), 2);
        assert!(!merged[0].games[0].went_first);
        assert_eq!(merged[0].games[0].result, "win");
    }

    #[test]
    fn list_enriched_replays_caches_and_resolves_perspective() {
        let dir = std::env::temp_dir().join(format!(
            "htmod_replay_index_test_{}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&dir);
        let replay_dir = dir.join("replay");
        fs::create_dir_all(&replay_dir).unwrap();

        let mut payload = Vec::new();
        payload.extend_from_slice(&encode_utf16_40("BLG Knight"));
        payload.extend_from_slice(&encode_utf16_40("红裤衩靓仔"));
        payload.extend_from_slice(&8000u32.to_le_bytes());
        payload.extend_from_slice(&5u32.to_le_bytes());
        payload.extend_from_slice(&1u32.to_le_bytes());
        payload.extend_from_slice(&0u32.to_le_bytes());
        for base in [10000u32, 20000u32] {
            payload.extend_from_slice(&40u32.to_le_bytes());
            for i in 0..40u32 {
                payload.extend_from_slice(&(base + i).to_le_bytes());
            }
            payload.extend_from_slice(&1u32.to_le_bytes());
            payload.extend_from_slice(&(base + 900).to_le_bytes());
        }
        let mut comp_full = Vec::new();
        lzma_rs::lzma_compress(&mut Cursor::new(&payload), &mut comp_full).unwrap();
        let mut raw = Vec::new();
        raw.extend_from_slice(&REPLAY_ID_YRP2.to_le_bytes());
        raw.extend_from_slice(&0x1362u32.to_le_bytes());
        raw.extend_from_slice(&(REPLAY_COMPRESSED | REPLAY_UNIFORM).to_le_bytes());
        raw.extend_from_slice(&0u32.to_le_bytes());
        raw.extend_from_slice(&(payload.len() as u32).to_le_bytes());
        raw.extend_from_slice(&1_735_000_000u32.to_le_bytes());
        raw.extend_from_slice(&comp_full[0..5]);
        raw.extend_from_slice(&[0u8; 3]);
        for i in 1..=8u32 {
            raw.extend_from_slice(&(i * 7654321).to_le_bytes());
        }
        raw.extend_from_slice(&[1u8; 16]);
        raw.extend_from_slice(&comp_full[13..]);
        fs::write(replay_dir.join("sample.yrp"), &raw).unwrap();

        let overlays = dir.join("overlays");
        let list1 = list_enriched_replays(&dir, None, None, &overlays, false, Some("红裤衩靓仔"));
        assert_eq!(list1.len(), 1);
        assert!(list1[0].parsed);
        assert!(list1[0].perspective_known);
        assert!(!list1[0].went_first);
        assert_eq!(list1[0].my_name, "红裤衩靓仔");
        assert_eq!(list1[0].opp_name, "BLG Knight");
        assert_eq!(list1[0].my_hand.len(), 5);
        assert_eq!(list1[0].opp_hand.len(), 5);
        assert!(replay_index_cache_path(&dir).is_file());

        let list2 = list_enriched_replays(&dir, None, None, &overlays, false, None);
        assert_eq!(list2.len(), 1);
        assert!(list2[0].parsed);
        assert!(!list2[0].perspective_known);
        assert!(list2[0].went_first);
        assert_eq!(list2[0].my_name, "BLG Knight");
        assert_eq!(list2[0].opp_name, "红裤衩靓仔");
        assert_eq!(list2[0].category, "");
        assert_eq!(list2[0].rel_path, "sample.yrp");

        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn organize_existing_mycard_replays_preserves_custom_and_last_replay() {
        let dir = std::env::temp_dir().join(format!(
            "htmod_replay_org_test_{}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&dir);
        let replay_dir = dir.join("replay");
        fs::create_dir_all(&replay_dir).unwrap();

        let make_yrp = |p0: &str, p1: &str| -> Vec<u8> {
            let mut payload = Vec::new();
            payload.extend_from_slice(&encode_utf16_40(p0));
            payload.extend_from_slice(&encode_utf16_40(p1));
            payload.extend_from_slice(&8000u32.to_le_bytes());
            payload.extend_from_slice(&5u32.to_le_bytes());
            payload.extend_from_slice(&1u32.to_le_bytes());
            payload.extend_from_slice(&0u32.to_le_bytes());
            for base in [10000u32, 20000u32] {
                payload.extend_from_slice(&40u32.to_le_bytes());
                for i in 0..40u32 {
                    payload.extend_from_slice(&(base + i).to_le_bytes());
                }
                payload.extend_from_slice(&0u32.to_le_bytes());
            }
            let mut comp_full = Vec::new();
            lzma_rs::lzma_compress(&mut Cursor::new(&payload), &mut comp_full).unwrap();
            let mut raw = Vec::new();
            raw.extend_from_slice(&REPLAY_ID_YRP2.to_le_bytes());
            raw.extend_from_slice(&0x1362u32.to_le_bytes());
            raw.extend_from_slice(&(REPLAY_COMPRESSED | REPLAY_UNIFORM).to_le_bytes());
            raw.extend_from_slice(&0u32.to_le_bytes());
            raw.extend_from_slice(&(payload.len() as u32).to_le_bytes());
            raw.extend_from_slice(&1_735_000_000u32.to_le_bytes());
            raw.extend_from_slice(&comp_full[0..5]);
            raw.extend_from_slice(&[0u8; 3]);
            for i in 1..=8u32 {
                raw.extend_from_slice(&(i * 111111).to_le_bytes());
            }
            raw.extend_from_slice(&[1u8; 16]);
            raw.extend_from_slice(&comp_full[13..]);
            raw
        };

        let sample = make_yrp("BLG Knight", "OpponentA");
        fs::write(replay_dir.join("2026-12-20 01-50-52.yrp"), &sample).unwrap();
        fs::write(replay_dir.join("打法1.yrp"), &sample).unwrap();
        fs::write(replay_dir.join("_LastReplay.yrp"), &sample).unwrap();

        let moved = organize_existing_mycard_replays(&dir, Some("BLG Knight")).unwrap();
        assert_eq!(moved, 1);
        assert!(replay_dir
            .join(crate::decks_replays::MYCARD_REPLAY_CATEGORY)
            .join("2026-12-20 01-50-52.yrp")
            .is_file());
        assert!(replay_dir.join("打法1.yrp").is_file());
        assert!(replay_dir.join("_LastReplay.yrp").is_file());

        let _ = fs::remove_dir_all(&dir);
    }
}
