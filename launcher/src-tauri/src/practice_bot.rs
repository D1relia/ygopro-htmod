use std::time::Duration;
use tokio::io::{AsyncReadExt, AsyncWriteExt};
use tokio::net::TcpStream;

pub const CTOS_RESPONSE: u8 = 0x01;
pub const CTOS_UPDATE_DECK: u8 = 0x02;
pub const CTOS_HAND_RESULT: u8 = 0x03;
pub const CTOS_TP_RESULT: u8 = 0x04;
pub const CTOS_PLAYER_INFO: u8 = 0x10;
pub const CTOS_JOIN_GAME: u8 = 0x12;
pub const CTOS_TIME_CONFIRM: u8 = 0x15;
pub const CTOS_HS_READY: u8 = 0x22;

pub const STOC_GAME_MSG: u8 = 0x01;
pub const STOC_ERROR_MSG: u8 = 0x02;
pub const STOC_SELECT_HAND: u8 = 0x03;
pub const STOC_SELECT_TP: u8 = 0x04;
pub const STOC_JOIN_GAME: u8 = 0x12;
pub const STOC_DUEL_END: u8 = 0x16;
pub const STOC_TIME_LIMIT: u8 = 0x18;

pub const MSG_SELECT_BATTLECMD: u8 = 10;
pub const MSG_SELECT_IDLECMD: u8 = 11;
pub const MSG_SELECT_EFFECTYN: u8 = 12;
pub const MSG_SELECT_YESNO: u8 = 13;
pub const MSG_SELECT_OPTION: u8 = 14;
pub const MSG_SELECT_CARD: u8 = 15;
pub const MSG_SELECT_CHAIN: u8 = 16;
pub const MSG_SELECT_PLACE: u8 = 18;
pub const MSG_SELECT_POSITION: u8 = 19;
pub const MSG_SELECT_TRIBUTE: u8 = 20;
pub const MSG_SORT_CHAIN: u8 = 21;
pub const MSG_SELECT_COUNTER: u8 = 22;
pub const MSG_SELECT_SUM: u8 = 23;
pub const MSG_SELECT_DISFIELD: u8 = 24;
pub const MSG_SORT_CARD: u8 = 25;
pub const MSG_SELECT_UNSELECT_CARD: u8 = 26;
pub const MSG_ROCK_PAPER_SCISSORS: u8 = 132;
pub const MSG_ANNOUNCE_RACE: u8 = 140;
pub const MSG_ANNOUNCE_ATTRIB: u8 = 141;
pub const MSG_ANNOUNCE_CARD: u8 = 142;
pub const MSG_ANNOUNCE_NUMBER: u8 = 143;

/// Classic vanilla normal monster with zero effects (guaranteed in cards.cdb).
const DUMMY_FILLER_CARD: u32 = 46986414; // 黑魔术师
const BOT_DECK_SIZE: usize = 60;
const DEFAULT_PRO_VERSION: u16 = 0x1362;

#[derive(Debug, Clone)]
pub struct PracticeBotConfig {
    pub port: u16,
    pub bot_name: String,
    /// `true` = 手坑抗压（亮就给），`false` = 纯空过木桩
    pub handtrap_mode: bool,
    /// Selected handtrap card IDs to include in the bot deck (3 copies each, up to 40).
    pub handtraps: Vec<u32>,
    /// YGOPro protocol version reported by kernel probe (0 falls back to DEFAULT_PRO_VERSION).
    pub pro_version: u16,
}

/// Build a 60-card main deck for the practice bot (1 copy per selected handtrap + vanilla fillers).
/// Using 60 cards ensures draw-based handtraps (e.g. 增殖的Z / 多多迷宝) always have plenty of cards to draw.
pub fn build_bot_deck(handtrap_mode: bool, handtraps: &[u32]) -> Vec<u32> {
    let mut deck = Vec::with_capacity(BOT_DECK_SIZE);
    if handtrap_mode {
        for &code in handtraps {
            if code == 0 || deck.contains(&code) {
                continue;
            }
            if deck.len() >= BOT_DECK_SIZE {
                break;
            }
            deck.push(code);
        }
    }
    while deck.len() < BOT_DECK_SIZE {
        deck.push(DUMMY_FILLER_CARD);
    }
    deck
}

fn encode_utf16_fixed<const N: usize>(s: &str) -> [u8; N] {
    let mut out = [0u8; N];
    let max_units = N / 2;
    let mut written = 0usize;
    for unit in s.encode_utf16() {
        if written + 1 >= max_units {
            break;
        }
        let bytes = unit.to_le_bytes();
        out[written * 2] = bytes[0];
        out[written * 2 + 1] = bytes[1];
        written += 1;
    }
    out
}

fn encode_packet(proto: u8, payload: &[u8]) -> Vec<u8> {
    let len = (1 + payload.len()) as u16;
    let mut buf = Vec::with_capacity(2 + 1 + payload.len());
    buf.extend_from_slice(&len.to_le_bytes());
    buf.push(proto);
    buf.extend_from_slice(payload);
    buf
}

fn encode_update_deck(main: &[u32], extra: &[u32], side: &[u32]) -> Vec<u8> {
    let mut payload = Vec::with_capacity(8 + (main.len() + extra.len() + side.len()) * 4);
    payload.extend_from_slice(&((main.len() + extra.len()) as u32).to_le_bytes());
    payload.extend_from_slice(&(side.len() as u32).to_le_bytes());
    for &c in main {
        payload.extend_from_slice(&c.to_le_bytes());
    }
    for &c in extra {
        payload.extend_from_slice(&c.to_le_bytes());
    }
    for &c in side {
        payload.extend_from_slice(&c.to_le_bytes());
    }
    encode_packet(CTOS_UPDATE_DECK, &payload)
}

fn encode_player_info(name: &str) -> Vec<u8> {
    let name_buf = encode_utf16_fixed::<40>(name);
    encode_packet(CTOS_PLAYER_INFO, &name_buf)
}

fn encode_join_game(version: u16) -> Vec<u8> {
    // CTOS_JoinGame: [version: u16, padding: u16, gameid: u32, pass: [u16; 20]] = 48 bytes
    let mut payload = vec![0u8; 48];
    payload[0..2].copy_from_slice(&version.to_le_bytes());
    encode_packet(CTOS_JOIN_GAME, &payload)
}

/// Compute the bot's CTOS_RESPONSE payload for a given STOC_GAME_MSG (excluding the proto byte).
/// Returns `None` if no response is expected for this message.
pub fn compute_bot_response(msg: u8, body: &[u8], handtrap_mode: bool) -> Option<Vec<u8>> {
    match msg {
        MSG_SELECT_BATTLECMD => Some(3u32.to_le_bytes().to_vec()),
        MSG_SELECT_IDLECMD => Some(7u32.to_le_bytes().to_vec()),
        MSG_SELECT_EFFECTYN | MSG_SELECT_YESNO => {
            let yes: u32 = if handtrap_mode { 1 } else { 0 };
            Some(yes.to_le_bytes().to_vec())
        }
        MSG_SELECT_OPTION | MSG_ANNOUNCE_NUMBER => Some(0u32.to_le_bytes().to_vec()),
        MSG_SELECT_CHAIN => {
            let spe_count = body.get(1).copied().unwrap_or(0);
            let forced = body.get(2).copied().unwrap_or(0);
            if spe_count > 0 && (forced != 0 || handtrap_mode) {
                Some(0i32.to_le_bytes().to_vec())
            } else {
                Some((-1i32).to_le_bytes().to_vec())
            }
        }
        MSG_SELECT_CARD | MSG_SELECT_TRIBUTE => {
            let cancelable = body.get(1).copied().unwrap_or(0);
            let min = body.get(2).copied().unwrap_or(1);
            let count = body.get(4).copied().unwrap_or(min);
            if !handtrap_mode && cancelable != 0 && min == 0 {
                return Some((-1i32).to_le_bytes().to_vec());
            }
            let pick = min.min(count);
            let mut resp = Vec::with_capacity(1 + pick as usize);
            resp.push(pick);
            for i in 0..pick {
                resp.push(i);
            }
            Some(resp)
        }
        MSG_SELECT_UNSELECT_CARD => {
            let finishable = body.get(1).copied().unwrap_or(0);
            let cancelable = body.get(2).copied().unwrap_or(0);
            if finishable != 0 || cancelable != 0 {
                Some((-1i32).to_le_bytes().to_vec())
            } else {
                Some(vec![1u8, 0u8])
            }
        }
        MSG_SELECT_PLACE | MSG_SELECT_DISFIELD => {
            let player = body.first().copied().unwrap_or(1);
            let count = body.get(1).copied().unwrap_or(1).max(1);
            let flag = if body.len() >= 6 {
                u32::from_le_bytes([body[2], body[3], body[4], body[5]])
            } else {
                0
            };
            let mut resp = Vec::with_capacity(count as usize * 3);
            let mut picked = 0u8;
            for bit in 0..32u32 {
                if (flag >> bit) & 1 != 0 {
                    continue;
                }
                let (p, loc, seq) = if bit < 8 {
                    (player, 0x04u8, bit as u8)
                } else if bit < 16 {
                    (player, 0x08u8, (bit - 8) as u8)
                } else if bit < 24 {
                    (1 - player, 0x04u8, (bit - 16) as u8)
                } else {
                    (1 - player, 0x08u8, (bit - 24) as u8)
                };
                resp.push(p);
                resp.push(loc);
                resp.push(seq);
                picked += 1;
                if picked >= count {
                    break;
                }
            }
            if resp.is_empty() {
                resp.extend_from_slice(&[player, 0x04, 0]);
            }
            Some(resp)
        }
        MSG_SELECT_POSITION => {
            let positions = body.get(5).copied().unwrap_or(0x04);
            let chosen: u32 = if positions & 0x04 != 0 {
                0x04
            } else if positions & 0x01 != 0 {
                0x01
            } else if positions & 0x08 != 0 {
                0x08
            } else if positions & 0x02 != 0 {
                0x02
            } else {
                0x04
            };
            Some(chosen.to_le_bytes().to_vec())
        }
        MSG_SELECT_COUNTER => {
            let count = if body.len() >= 5 {
                u16::from_le_bytes([body[3], body[4]])
            } else {
                0
            };
            let card_count = body.get(5).copied().unwrap_or(1).max(1);
            let mut resp = vec![0u8; card_count as usize * 2];
            resp[0..2].copy_from_slice(&count.to_le_bytes());
            Some(resp)
        }
        MSG_SORT_CHAIN | MSG_SORT_CARD => Some((-1i32).to_le_bytes().to_vec()),
        MSG_SELECT_SUM => Some(vec![1u8, 0u8]),
        MSG_ANNOUNCE_RACE => {
            let avail = if body.len() >= 6 {
                u32::from_le_bytes([body[2], body[3], body[4], body[5]])
            } else {
                1
            };
            let bit = if avail != 0 {
                1u32 << avail.trailing_zeros()
            } else {
                1
            };
            Some(bit.to_le_bytes().to_vec())
        }
        MSG_ANNOUNCE_ATTRIB => {
            let avail = if body.len() >= 6 {
                u32::from_le_bytes([body[2], body[3], body[4], body[5]])
            } else {
                1
            };
            let bit = if avail != 0 {
                1u32 << avail.trailing_zeros()
            } else {
                1
            };
            Some(bit.to_le_bytes().to_vec())
        }
        MSG_ANNOUNCE_CARD => Some(14558127u32.to_le_bytes().to_vec()),
        MSG_ROCK_PAPER_SCISSORS => Some(2u32.to_le_bytes().to_vec()),
        _ => None,
    }
}

async fn send_raw(stream: &mut TcpStream, data: &[u8]) -> Result<(), std::io::Error> {
    stream.write_all(data).await?;
    stream.flush().await
}

async fn run_practice_bot(cfg: PracticeBotConfig) {
    let addr = format!("127.0.0.1:{}", cfg.port);
    let mut connected = None;
    for _ in 0..80 {
        match TcpStream::connect(&addr).await {
            Ok(stream) => {
                let _ = stream.set_nodelay(true);
                connected = Some(stream);
                break;
            }
            Err(_) => {
                tokio::time::sleep(Duration::from_millis(120)).await;
            }
        }
    }
    let Some(mut stream) = connected else {
        return;
    };

    let version = if cfg.pro_version > 0 {
        cfg.pro_version
    } else {
        DEFAULT_PRO_VERSION
    };
    let main_deck = build_bot_deck(cfg.handtrap_mode, &cfg.handtraps);

    if send_raw(&mut stream, &encode_player_info(&cfg.bot_name))
        .await
        .is_err()
    {
        return;
    }
    if send_raw(&mut stream, &encode_join_game(version))
        .await
        .is_err()
    {
        return;
    }

    let mut len_buf = [0u8; 2];
    loop {
        if stream.read_exact(&mut len_buf).await.is_err() {
            break;
        }
        let pkt_len = u16::from_le_bytes(len_buf) as usize;
        if pkt_len == 0 {
            continue;
        }
        let mut pkt = vec![0u8; pkt_len];
        if stream.read_exact(&mut pkt).await.is_err() {
            break;
        }
        let proto = pkt[0];
        let payload = &pkt[1..];
        match proto {
            STOC_JOIN_GAME => {
                if send_raw(&mut stream, &encode_update_deck(&main_deck, &[], &[]))
                    .await
                    .is_err()
                {
                    break;
                }
                if send_raw(&mut stream, &encode_packet(CTOS_HS_READY, &[]))
                    .await
                    .is_err()
                {
                    break;
                }
            }
            STOC_SELECT_HAND => {
                if send_raw(&mut stream, &encode_packet(CTOS_HAND_RESULT, &[2]))
                    .await
                    .is_err()
                {
                    break;
                }
            }
            STOC_SELECT_TP => {
                // Always yield turn order when bot wins RPS.
                if send_raw(&mut stream, &encode_packet(CTOS_TP_RESULT, &[0]))
                    .await
                    .is_err()
                {
                    break;
                }
            }
            STOC_TIME_LIMIT => {
                if send_raw(&mut stream, &encode_packet(CTOS_TIME_CONFIRM, &[]))
                    .await
                    .is_err()
                {
                    break;
                }
            }
            STOC_GAME_MSG => {
                if let Some((&msg, body)) = payload.split_first() {
                    if let Some(resp) = compute_bot_response(msg, body, cfg.handtrap_mode) {
                        if send_raw(&mut stream, &encode_packet(CTOS_RESPONSE, &resp))
                            .await
                            .is_err()
                        {
                            break;
                        }
                    }
                }
            }
            STOC_DUEL_END | STOC_ERROR_MSG => {
                if proto == STOC_DUEL_END {
                    break;
                }
            }
            _ => {}
        }
    }
}

pub fn spawn_practice_bot(cfg: PracticeBotConfig) {
    tauri::async_runtime::spawn(run_practice_bot(cfg));
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn test_build_bot_deck_dummy_and_handtraps() {
        let dummy = build_bot_deck(false, &[14558127]);
        assert_eq!(dummy.len(), 60);
        assert!(dummy.iter().all(|&c| c == DUMMY_FILLER_CARD));

        let ht = build_bot_deck(true, &[14558127, 10045474, 14558127]);
        assert_eq!(ht.len(), 60);
        assert_eq!(ht.iter().filter(|&&c| c == 14558127).count(), 1);
        assert_eq!(ht.iter().filter(|&&c| c == 10045474).count(), 1);
        assert_eq!(ht.iter().filter(|&&c| c == DUMMY_FILLER_CARD).count(), 58);
    }

    #[test]
    fn test_compute_bot_response_chain_and_phase() {
        assert_eq!(
            compute_bot_response(MSG_SELECT_IDLECMD, &[], false),
            Some(7u32.to_le_bytes().to_vec())
        );
        assert_eq!(
            compute_bot_response(MSG_SELECT_BATTLECMD, &[], true),
            Some(3u32.to_le_bytes().to_vec())
        );
        // Chain with 1 chainable option, non-forced:
        // Handtrap mode ("亮就给") activates index 0; dummy mode passes (-1).
        assert_eq!(
            compute_bot_response(MSG_SELECT_CHAIN, &[1, 1, 0], true),
            Some(0i32.to_le_bytes().to_vec())
        );
        assert_eq!(
            compute_bot_response(MSG_SELECT_CHAIN, &[1, 1, 0], false),
            Some((-1i32).to_le_bytes().to_vec())
        );
        // Forced chain always activates index 0.
        assert_eq!(
            compute_bot_response(MSG_SELECT_CHAIN, &[1, 1, 1], false),
            Some(0i32.to_le_bytes().to_vec())
        );
        // Place skips occupied bit 0 and chooses bit 1.
        let place = compute_bot_response(MSG_SELECT_PLACE, &[1, 1, 0x01, 0, 0, 0], true).unwrap();
        assert_eq!(place, vec![1, 0x04, 1]);
    }
}
