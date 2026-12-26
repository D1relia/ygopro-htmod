use base64::Engine;
use chrono::DateTime;
use reqwest::{Client, StatusCode};
use serde::{Deserialize, Serialize};
use std::collections::HashSet;
use std::sync::Arc;
use std::time::Duration;
use tokio::sync::Notify;

const MYCARD_API_BASE: &str = "https://sapi.moecube.com:444";
const KEYRING_SERVICE: &str = "io.github.d1relia.htmod";
const KEYRING_USER: &str = "mycard_session";

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct MyCardSession {
    pub token: String,
    pub username: String,
    pub secret: String,
}

#[derive(Debug, Clone, Serialize)]
pub struct MyCardAccountInfo {
    pub logged_in: bool,
    pub username: Option<String>,
    pub saved_in_keyring: bool,
}

#[derive(Debug, Clone, Serialize)]
pub struct MatchRoomInfo {
    pub address: String,
    pub port: u16,
    pub password: String,
}

#[derive(Debug, Clone)]
pub struct MyCardCreateRoomOpts {
    pub mode: u8,       // 0=Single, 1=Match, 2=Tag
    pub rule: u8,       // 0=OCG, 1=TCG, 2=OT, 3=SC
    pub duel_rule: u8,  // default 5
    pub no_check_deck: bool,
    pub no_shuffle_deck: bool,
    pub start_lp: u16,
    pub start_hand: u8,
    pub draw_count: u8,
}

impl Default for MyCardCreateRoomOpts {
    fn default() -> Self {
        Self {
            mode: 0,
            rule: 0,
            duel_rule: 5,
            no_check_deck: false,
            no_shuffle_deck: false,
            start_lp: 8000,
            start_hand: 5,
            draw_count: 1,
        }
    }
}

pub fn is_mycard_auth_host(host: &str) -> bool {
    let h = host.trim().to_ascii_lowercase();
    h == "tiramisu.moenext.com" || h == "tiramisu.moecube.com"
}

/// Encodes a MyCard SRVPro room password matching `mycard/srvpro/ygopro-server.coffee`:
/// `Base64(XOR_u16LE(6_byte_header, (u16Secret % 65535) + 1)) + payload`
/// where byte[0] makes the 6-byte sum ≡ 0 (mod 256).
pub fn encode_mycard_room_password(
    u16_secret: &str,
    action: u8,
    payload: &str,
    create_opts: Option<&MyCardCreateRoomOpts>,
) -> Result<String, String> {
    let id: u64 = u16_secret
        .trim()
        .parse()
        .map_err(|_| "MyCard 密钥格式无效，请重新登录。".to_string())?;
    let secret: u16 = ((id % 65535) + 1) as u16;
    if payload.is_empty() {
        return Err("MyCard 房间标识不能为空。".to_string());
    }

    let mut plain = [0u8; 6];
    if action == 1 || action == 2 {
        let default_opts = MyCardCreateRoomOpts::default();
        let opts = create_opts.unwrap_or(&default_opts);
        let opt0 = ((opts.duel_rule & 0x07) << 1) & 0x0f;
        plain[1] = ((action & 0x0f) << 4) | opt0;
        plain[2] = ((opts.rule & 0x07) << 5)
            | ((opts.mode & 0x03) << 3)
            | ((opts.no_check_deck as u8) << 1)
            | (opts.no_shuffle_deck as u8);
        let lp = opts.start_lp.to_le_bytes();
        plain[3] = lp[0];
        plain[4] = lp[1];
        plain[5] = ((opts.start_hand & 0x0f) << 4) | (opts.draw_count & 0x0f);
    } else {
        plain[1] = (action & 0x0f) << 4;
    }

    let sum: u8 = plain[1]
        .wrapping_add(plain[2])
        .wrapping_add(plain[3])
        .wrapping_add(plain[4])
        .wrapping_add(plain[5]);
    plain[0] = 0u8.wrapping_sub(sum);

    let mut enc = [0u8; 6];
    for i in [0usize, 2, 4] {
        let word = u16::from_le_bytes([plain[i], plain[i + 1]]) ^ secret;
        let b = word.to_le_bytes();
        enc[i] = b[0];
        enc[i + 1] = b[1];
    }
    let header_b64 = base64::engine::general_purpose::STANDARD.encode(enc);
    Ok(format!("{header_b64}{payload}"))
}

#[derive(Debug, Clone, Serialize)]
pub struct ArenaStats {
    pub username: String,
    pub pt: f64,
    pub arena_rank: i64,
    pub athletic_win: i64,
    pub athletic_lose: i64,
    pub athletic_draw: i64,
    pub athletic_all: i64,
    pub athletic_wl_ratio: String,
    pub entertain_win: i64,
    pub entertain_lose: i64,
    pub entertain_draw: i64,
    pub exp: i64,
    pub exp_rank: i64,
}

#[derive(Debug, Clone, Serialize)]
pub struct ArenaMatchRecord {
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
}

#[derive(Debug, Clone, Serialize)]
pub struct PtTrendPoint {
    pub time: String,
    pub pt: f64,
    pub delta: f64,
}

#[derive(Debug, Clone, Serialize)]
pub struct ArenaProfile {
    pub stats: ArenaStats,
    pub history: Vec<ArenaMatchRecord>,
    pub trend: Vec<PtTrendPoint>,
}

#[derive(Debug, Deserialize)]
struct SignInResponse {
    token: Option<String>,
    message: Option<String>,
}

#[derive(Debug, Deserialize)]
struct AuthUserResponse {
    username: Option<String>,
    #[serde(rename = "u16Secret")]
    u16_secret: Option<serde_json::Value>,
}

#[derive(Debug, Deserialize)]
struct MatchResponse {
    address: Option<String>,
    port: Option<u16>,
    password: Option<String>,
}

fn keyring_entry() -> Result<keyring::Entry, String> {
    keyring::Entry::new(KEYRING_SERVICE, KEYRING_USER)
        .map_err(|e| format!("无法访问系统钥匙串: {e}"))
}

pub fn save_session_keyring(session: &MyCardSession) -> bool {
    let Ok(entry) = keyring_entry() else {
        return false;
    };
    let Ok(json) = serde_json::to_string(session) else {
        return false;
    };
    entry.set_password(&json).is_ok()
}

pub fn load_session_keyring() -> Option<MyCardSession> {
    let entry = keyring_entry().ok()?;
    let json = entry.get_password().ok()?;
    serde_json::from_str(&json).ok()
}

pub fn clear_session_keyring() {
    if let Ok(entry) = keyring_entry() {
        let _ = entry.delete_credential();
    }
}

fn build_client(read_timeout_secs: u64) -> Result<Client, String> {
    Client::builder()
        .connect_timeout(Duration::from_secs(12))
        .read_timeout(Duration::from_secs(read_timeout_secs))
        .user_agent("YGOPro-HTmod-Launcher/0.3")
        .build()
        .map_err(|e| format!("初始化 HTTP 客户端失败: {e}"))
}

async fn authenticate_token(client: &Client, token: &str) -> Result<(String, String), String> {
    let url = format!("{MYCARD_API_BASE}/accounts/authUser");
    let resp = client
        .get(&url)
        .bearer_auth(token)
        .send()
        .await
        .map_err(|e| format!("验证 MyCard 身份失败: {e}"))?;
    if resp.status() == StatusCode::UNAUTHORIZED || resp.status() == StatusCode::FORBIDDEN {
        return Err("MyCard 登录状态已失效，请重新登录。".to_string());
    }
    if !resp.status().is_success() {
        return Err(format!("MyCard 身份校验返回 HTTP {}", resp.status().as_u16()));
    }
    let user: AuthUserResponse = resp
        .json()
        .await
        .map_err(|e| format!("解析 authUser 响应失败: {e}"))?;
    let name = user
        .username
        .map(|s| s.trim().to_string())
        .filter(|s| !s.is_empty())
        .ok_or_else(|| "MyCard 未返回有效的用户名。".to_string())?;
    let secret = match user.u16_secret {
        Some(serde_json::Value::Number(n)) => {
            if let Some(u) = n.as_u64() {
                u.to_string()
            } else if let Some(f) = n.as_f64() {
                if f >= 0.0 && f.fract() == 0.0 {
                    (f as u64).to_string()
                } else {
                    return Err("MyCard 返回的 u16Secret 无效。".to_string());
                }
            } else {
                return Err("MyCard 返回的 u16Secret 无效。".to_string());
            }
        }
        _ => return Err("MyCard 未返回有效的对战密钥 (u16Secret)。".to_string()),
    };
    Ok((name, secret))
}

pub async fn login(account: &str, password: &str) -> Result<(MyCardSession, bool), String> {
    let trimmed = account.trim();
    if trimmed.is_empty() || password.is_empty() {
        return Err("请输入 MyCard 账号与密码。".to_string());
    }
    let client = build_client(20)?;
    let url = format!("{MYCARD_API_BASE}/accounts/signin");
    let resp = client
        .post(&url)
        .json(&serde_json::json!({
            "account": trimmed,
            "password": password
        }))
        .send()
        .await
        .map_err(|e| format!("连接 MyCard 登录服务失败: {e}"))?;

    let status = resp.status();
    if status == StatusCode::BAD_REQUEST {
        let body: SignInResponse = resp.json().await.unwrap_or(SignInResponse {
            token: None,
            message: None,
        });
        return Err(match body.message.as_deref() {
            Some("i_user_unexists") => "未找到此账号，请检查用户名或邮箱。".to_string(),
            Some("i_password_error") => "密码不正确，请检查后重试。".to_string(),
            _ => "登录请求被服务器拒绝 (400)，请检查输入后重试。".to_string(),
        });
    }
    if !status.is_success() {
        return Err(format!("MyCard 登录失败 (HTTP {})", status.as_u16()));
    }

    let body: SignInResponse = resp
        .json()
        .await
        .map_err(|e| format!("解析登录响应失败: {e}"))?;
    let token = body
        .token
        .filter(|s| !s.is_empty())
        .ok_or_else(|| "此账号需要额外验证，暂无法完成客户端登录。".to_string())?;
    let (username, secret) = authenticate_token(&client, &token).await?;
    let session = MyCardSession {
        token,
        username,
        secret,
    };
    let saved = save_session_keyring(&session);
    Ok((session, saved))
}

pub async fn restore_session() -> Option<MyCardSession> {
    let saved = load_session_keyring()?;
    let client = build_client(15).ok()?;
    match authenticate_token(&client, &saved.token).await {
        Ok((username, secret)) => {
            let refreshed = MyCardSession {
                token: saved.token,
                username,
                secret,
            };
            let _ = save_session_keyring(&refreshed);
            Some(refreshed)
        }
        Err(err) if err.contains("已失效") => {
            clear_session_keyring();
            None
        }
        Err(_) => Some(saved),
    }
}

pub async fn start_match(
    session: &MyCardSession,
    arena: &str,
    cancel: Arc<Notify>,
) -> Result<MatchRoomInfo, String> {
    let arena_name = if arena == "entertain" {
        "entertain"
    } else {
        "athletic"
    };
    let client = build_client(300)?;
    let (username, secret) = authenticate_token(&client, &session.token).await?;
    let basic = base64::engine::general_purpose::STANDARD.encode(format!("{username}:{secret}"));
    let url = format!("{MYCARD_API_BASE}/ygopro/match?arena={arena_name}&locale=zh-CN");

    let req_fut = client
        .post(&url)
        .header("Authorization", format!("Basic {basic}"))
        .header("Content-Type", "application/json")
        .body("null")
        .send();

    let resp = tokio::select! {
        res = req_fut => res.map_err(|e| format!("匹配请求失败: {e}"))?,
        _ = cancel.notified() => return Err("CANCELLED".to_string()),
    };

    let status = resp.status();
    if status == StatusCode::CONFLICT {
        return Err("账号已在其他客户端匹配，请先退出那边的匹配。".to_string());
    }
    if status == StatusCode::UNAUTHORIZED || status == StatusCode::FORBIDDEN {
        return Err("MyCard 登录状态已失效，请重新登录。".to_string());
    }
    if !status.is_success() {
        return Err(format!("MyCard 匹配接口返回 HTTP {}", status.as_u16()));
    }

    let body: MatchResponse = resp
        .json()
        .await
        .map_err(|e| format!("解析匹配结果失败: {e}"))?;
    let address = body
        .address
        .filter(|s| !s.is_empty())
        .ok_or_else(|| "匹配成功但房间地址为空。".to_string())?;
    let port = body
        .port
        .filter(|&p| p > 0)
        .ok_or_else(|| "匹配成功但房间端口无效。".to_string())?;
    let password = body
        .password
        .filter(|s| !s.is_empty())
        .ok_or_else(|| "匹配成功但房间密码为空。".to_string())?;
    Ok(MatchRoomInfo {
        address,
        port,
        password,
    })
}

pub fn parse_arena_user_stats(username: &str, json: &serde_json::Value) -> ArenaStats {
    let f64_at = |k: &str, d: f64| json.get(k).and_then(|v| v.as_f64()).unwrap_or(d);
    let i64_at = |k: &str| json.get(k).and_then(|v| v.as_i64()).unwrap_or(0);
    let ratio = match json.get("athletic_wl_ratio") {
        Some(serde_json::Value::String(s)) => s.clone(),
        Some(serde_json::Value::Number(n)) => n.to_string(),
        _ => "0".to_string(),
    };
    ArenaStats {
        username: username.to_string(),
        pt: f64_at("pt", 1000.0),
        arena_rank: i64_at("arena_rank"),
        athletic_win: i64_at("athletic_win"),
        athletic_lose: i64_at("athletic_lose"),
        athletic_draw: i64_at("athletic_draw"),
        athletic_all: i64_at("athletic_all"),
        athletic_wl_ratio: ratio,
        entertain_win: i64_at("entertain_win"),
        entertain_lose: i64_at("entertain_lose"),
        entertain_draw: i64_at("entertain_draw"),
        exp: i64_at("exp"),
        exp_rank: i64_at("exp_rank"),
    }
}

pub fn parse_arena_history(
    username: &str,
    json: &serde_json::Value,
) -> (Vec<ArenaMatchRecord>, Vec<PtTrendPoint>) {
    let current_ym = chrono::Local::now().format("%Y-%m").to_string();
    parse_arena_history_for_month(username, json, &current_ym)
}

pub fn parse_arena_history_for_month(
    username: &str,
    json: &serde_json::Value,
    target_ym: &str,
) -> (Vec<ArenaMatchRecord>, Vec<PtTrendPoint>) {
    let Some(arr) = json.get("data").and_then(|v| v.as_array()) else {
        return (Vec::new(), Vec::new());
    };
    let mut records = Vec::new();
    let mut seen = HashSet::new();

    for row in arr {
        if row.get("type").and_then(|v| v.as_str()) != Some("athletic") {
            continue;
        }
        let a = row.get("usernamea").and_then(|v| v.as_str()).unwrap_or("");
        let b = row.get("usernameb").and_then(|v| v.as_str()).unwrap_or("");
        if username != a && username != b {
            continue;
        }
        let side = if username == a { "a" } else { "b" };
        let opponent = if username == a { b } else { a }.to_string();
        let start_str = row.get("start_time").and_then(|v| v.as_str()).unwrap_or("");
        let end_str = row.get("end_time").and_then(|v| v.as_str()).unwrap_or("");
        let key = format!("{a}\0{b}\0{start_str}\0{end_str}");
        if !seen.insert(key) {
            continue;
        }

        let (timestamp_ms, time_fmt) = DateTime::parse_from_rfc3339(start_str)
            .map(|dt| {
                let local = dt.with_timezone(&chrono::Local);
                (dt.timestamp_millis(), local.format("%Y-%m-%d %H:%M").to_string())
            })
            .unwrap_or((0, start_str.to_string()));
        let end_timestamp_ms = DateTime::parse_from_rfc3339(end_str)
            .map(|dt| dt.timestamp_millis())
            .unwrap_or(timestamp_ms);

        let after_key = format!("pt{side}");
        let before_key = format!("pt{side}_ex");
        let after = row.get(&after_key).and_then(|v| v.as_f64());
        let before = row.get(&before_key).and_then(|v| v.as_f64());
        let (has_delta, delta) = match (after, before) {
            (Some(aft), Some(bef)) if aft.is_finite() && bef.is_finite() => (true, aft - bef),
            _ => (false, 0.0),
        };

        let sa = row.get("userscorea").and_then(|v| v.as_i64());
        let sb = row.get("userscoreb").and_then(|v| v.as_i64());
        let (my_score, opp_score) = if side == "a" { (sa, sb) } else { (sb, sa) };

        let winner = row.get("winner").and_then(|v| v.as_str()).unwrap_or("");
        let result = if winner == username {
            "胜利"
        } else if winner == opponent {
            "败北"
        } else if sa.is_some() && sa == sb {
            "平局"
        } else {
            "未知"
        }
        .to_string();

        let match_key = format!("mc:{timestamp_ms}:{opponent}");
        records.push(ArenaMatchRecord {
            match_key,
            time: time_fmt,
            timestamp_ms,
            end_timestamp_ms,
            opponent,
            result,
            my_score,
            opp_score,
            has_delta,
            delta,
            pt_after: after,
        });
    }

    records.sort_by(|x, y| y.timestamp_ms.cmp(&x.timestamp_ms));
    let all_points: Vec<PtTrendPoint> = records
        .iter()
        .rev()
        .filter_map(|r| {
            r.pt_after.map(|pt| PtTrendPoint {
                time: r.time.clone(),
                pt,
                delta: r.delta,
            })
        })
        .collect();
    let month_points: Vec<PtTrendPoint> = all_points
        .iter()
        .filter(|p| p.time.starts_with(target_ym))
        .cloned()
        .collect();
    let trend = if !month_points.is_empty() {
        month_points
    } else if all_points.len() > 24 {
        all_points[all_points.len() - 24..].to_vec()
    } else {
        all_points
    };
    (records, trend)
}

fn row_local_ym(row: &serde_json::Value) -> Option<String> {
    let start_str = row.get("start_time").and_then(|v| v.as_str())?;
    let dt = DateTime::parse_from_rfc3339(start_str).ok()?;
    Some(dt.with_timezone(&chrono::Local).format("%Y-%m").to_string())
}

fn should_fetch_next_month_page(
    page_rows: &[serde_json::Value],
    page_size: usize,
    fetched_total: usize,
    remote_total: usize,
    target_ym: &str,
) -> bool {
    if page_rows.is_empty() || page_rows.len() < page_size {
        return false;
    }
    if remote_total > 0 && fetched_total >= remote_total {
        return false;
    }
    let oldest_ym = page_rows.iter().filter_map(row_local_ym).min();
    match oldest_ym {
        Some(ym) if ym.as_str() < target_ym => false,
        _ => true,
    }
}

pub async fn fetch_arena_profile(username: &str, limit: usize) -> Result<ArenaProfile, String> {
    const PAGE_SIZE: usize = 100;
    const MAX_MONTH_PAGES: usize = 20;

    let name = username.trim();
    if name.is_empty() {
        return Err("用户名不能为空。".to_string());
    }
    let client = build_client(15)?;
    let user_url = format!("{MYCARD_API_BASE}/ygopro/arena/user");
    let hist_url = format!("{MYCARD_API_BASE}/ygopro/arena/history");
    let fetch_full_month = limit == 0 || limit >= PAGE_SIZE;
    let first_page_size = if fetch_full_month {
        PAGE_SIZE
    } else {
        limit.clamp(5, PAGE_SIZE)
    };
    let page_num_str = first_page_size.to_string();

    let (user_res, hist_res) = tokio::join!(
        client.get(&user_url).query(&[("username", name)]).send(),
        client
            .get(&hist_url)
            .query(&[
                ("username", name),
                ("type", "1"),
                ("page", "1"),
                ("page_num", page_num_str.as_str()),
            ])
            .send()
    );

    let user_json: serde_json::Value = match user_res {
        Ok(r) if r.status().is_success() => r.json().await.unwrap_or(serde_json::json!({})),
        _ => serde_json::json!({}),
    };
    let first_hist_json: serde_json::Value = match hist_res {
        Ok(r) if r.status().is_success() => r.json().await.unwrap_or(serde_json::json!({"data": []})),
        _ => serde_json::json!({"data": []}),
    };

    let current_ym = chrono::Local::now().format("%Y-%m").to_string();
    let remote_total = first_hist_json
        .get("total")
        .and_then(|v| v.as_u64())
        .unwrap_or(0) as usize;
    let mut all_rows: Vec<serde_json::Value> = first_hist_json
        .get("data")
        .and_then(|v| v.as_array())
        .cloned()
        .unwrap_or_default();

    if fetch_full_month {
        let mut last_page_rows = all_rows.clone();
        for page in 2..=MAX_MONTH_PAGES {
            if !should_fetch_next_month_page(
                &last_page_rows,
                PAGE_SIZE,
                all_rows.len(),
                remote_total,
                &current_ym,
            ) {
                break;
            }
            let page_str = page.to_string();
            let resp = match client
                .get(&hist_url)
                .query(&[
                    ("username", name),
                    ("type", "1"),
                    ("page", page_str.as_str()),
                    ("page_num", page_num_str.as_str()),
                ])
                .send()
                .await
            {
                Ok(r) if r.status().is_success() => r,
                _ => break,
            };
            let page_json: serde_json::Value = match resp.json().await {
                Ok(v) => v,
                Err(_) => break,
            };
            let rows = page_json
                .get("data")
                .and_then(|v| v.as_array())
                .cloned()
                .unwrap_or_default();
            if rows.is_empty() {
                break;
            }
            last_page_rows = rows.clone();
            all_rows.extend(rows);
        }
    }

    let combined_hist = serde_json::json!({ "data": all_rows });
    let stats = parse_arena_user_stats(name, &user_json);
    let (history, trend) = parse_arena_history_for_month(name, &combined_hist, &current_ym);
    Ok(ArenaProfile {
        stats,
        history,
        trend,
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn parse_arena_user_stats_reads_fields() {
        let raw = serde_json::json!({
            "pt": 1342.5,
            "arena_rank": 128,
            "athletic_win": 15,
            "athletic_lose": 5,
            "athletic_draw": 1,
            "athletic_all": 21,
            "athletic_wl_ratio": "75.0",
            "entertain_win": 8,
            "entertain_lose": 4,
            "entertain_draw": 0,
            "exp": 420,
            "exp_rank": 310
        });
        let s = parse_arena_user_stats("Tester", &raw);
        assert_eq!(s.pt, 1342.5);
        assert_eq!(s.arena_rank, 128);
        assert_eq!(s.athletic_win, 15);
        assert_eq!(s.athletic_wl_ratio, "75.0");
    }

    #[test]
    fn parse_arena_history_computes_pt_delta_and_trend() {
        let raw = serde_json::json!({
            "total": 2,
            "data": [
                {
                    "type": "athletic",
                    "usernamea": "Alice",
                    "usernameb": "Bob",
                    "start_time": "2026-12-20T10:00:00.000Z",
                    "end_time": "2026-12-20T10:15:00.000Z",
                    "winner": "Alice",
                    "pta_ex": 1000.0,
                    "pta": 1024.5,
                    "ptb_ex": 1000.0,
                    "ptb": 975.5
                },
                {
                    "type": "athletic",
                    "usernamea": "Carol",
                    "usernameb": "Alice",
                    "start_time": "2026-12-21T10:00:00.000Z",
                    "end_time": "2026-12-21T10:20:00.000Z",
                    "winner": "Carol",
                    "pta_ex": 1100.0,
                    "pta": 1118.0,
                    "ptb_ex": 1024.5,
                    "ptb": 1006.5
                }
            ]
        });
        let (records, trend) = parse_arena_history_for_month("Alice", &raw, "2026-12");
        assert_eq!(records.len(), 2);
        assert_eq!(records[0].opponent, "Carol");
        assert_eq!(records[0].result, "败北");
        assert!((records[0].delta - (-18.0)).abs() < 0.001);
        assert_eq!(records[1].opponent, "Bob");
        assert_eq!(records[1].result, "胜利");
        assert!((records[1].delta - 24.5).abs() < 0.001);
        assert_eq!(trend.len(), 2);
        assert_eq!(trend[0].pt, 1024.5);
        assert_eq!(trend[1].pt, 1006.5);
    }

    #[test]
    fn parse_arena_history_filters_target_month_or_falls_back() {
        let raw = serde_json::json!({
            "data": [
                {
                    "type": "athletic",
                    "usernamea": "Alice",
                    "usernameb": "OldOpp",
                    "start_time": "2026-11-28T10:00:00Z",
                    "end_time": "2026-11-28T10:15:00Z",
                    "pta_ex": 1000.0,
                    "pta": 1012.0,
                    "userscorea": 2,
                    "userscoreb": 0,
                    "winner": "Alice"
                },
                {
                    "type": "athletic",
                    "usernamea": "Alice",
                    "usernameb": "DecOpp",
                    "start_time": "2026-12-05T10:00:00Z",
                    "end_time": "2026-12-05T10:15:00Z",
                    "pta_ex": 1012.0,
                    "pta": 1028.0,
                    "userscorea": 2,
                    "userscoreb": 1,
                    "winner": "Alice"
                }
            ]
        });
        let (_rec_dec, trend_dec) = parse_arena_history_for_month("Alice", &raw, "2026-12");
        assert_eq!(trend_dec.len(), 1);
        assert_eq!(trend_dec[0].pt, 1028.0);

        let (_rec_jan, trend_jan) = parse_arena_history_for_month("Alice", &raw, "2027-01");
        assert_eq!(trend_jan.len(), 2);
    }

    #[test]
    fn should_fetch_next_month_page_stops_once_crossed_previous_month() {
        let in_dec = vec![
            serde_json::json!({ "start_time": "2026-12-20T10:00:00Z" }),
            serde_json::json!({ "start_time": "2026-12-10T10:00:00Z" }),
        ];
        // Still inside target month and full page -> keep fetching
        assert!(should_fetch_next_month_page(&in_dec, 2, 2, 10, "2026-12"));
        // Reached remote total -> stop
        assert!(!should_fetch_next_month_page(&in_dec, 2, 2, 2, "2026-12"));
        // Short page -> stop
        assert!(!should_fetch_next_month_page(&in_dec[..1], 2, 1, 10, "2026-12"));
        // Crossed into previous month -> stop
        let crossed = vec![
            serde_json::json!({ "start_time": "2026-12-02T10:00:00Z" }),
            serde_json::json!({ "start_time": "2026-11-30T10:00:00Z" }),
        ];
        assert!(!should_fetch_next_month_page(&crossed, 2, 2, 10, "2026-12"));
    }

    #[test]
    fn encode_mycard_room_password_roundtrips_with_srvpro_logic() {
        let u16_secret = "123456";
        let secret = ((123456u64 % 65535) + 1) as u16;
        fn decode_header(encoded: &str, secret: u16) -> ([u8; 6], &str) {
            assert!(encoded.len() > 8);
            let raw = base64::engine::general_purpose::STANDARD
                .decode(&encoded[..8])
                .expect("valid base64 header");
            assert_eq!(raw.len(), 6);
            let mut dec = [0u8; 6];
            for i in [0usize, 2, 4] {
                let word = u16::from_le_bytes([raw[i], raw[i + 1]]) ^ secret;
                let b = word.to_le_bytes();
                dec[i] = b[0];
                dec[i + 1] = b[1];
            }
            let sum = dec.iter().fold(0u8, |acc, &b| acc.wrapping_add(b));
            assert_eq!(sum, 0, "checksum must be 0 mod 256");
            (dec, &encoded[8..])
        }

        // action = 3 (watch / join by WS room id)
        let watch_pw = encode_mycard_room_password(u16_secret, 3, "M#eTSXHMwn", None).unwrap();
        let (dec3, payload3) = decode_header(&watch_pw, secret);
        assert_eq!(dec3[1] >> 4, 3);
        assert_eq!(payload3, "M#eTSXHMwn");

        // action = 1 (create public room: BO3, OT, LP 8000, NS)
        let opts = MyCardCreateRoomOpts {
            mode: 1,
            rule: 2,
            duel_rule: 5,
            no_check_deck: false,
            no_shuffle_deck: true,
            start_lp: 8000,
            start_hand: 5,
            draw_count: 1,
        };
        let create_pw =
            encode_mycard_room_password(u16_secret, 1, "BLG Knight的房间", Some(&opts)).unwrap();
        let (dec1, payload1) = decode_header(&create_pw, secret);
        assert_eq!(dec1[1] >> 4, 1);
        assert_eq!((dec1[1] & 0x0f) >> 1, 5);
        assert_eq!((dec1[2] >> 5) & 0x07, 2); // OT
        assert_eq!((dec1[2] >> 3) & 0x03, 1); // Match
        assert_eq!(dec1[2] & 1, 1); // no_shuffle_deck
        assert_eq!(u16::from_le_bytes([dec1[3], dec1[4]]), 8000);
        assert_eq!(dec1[5] >> 4, 5);
        assert_eq!(dec1[5] & 0x0f, 1);
        assert_eq!(payload1, "BLG Knight的房间");
    }
}
