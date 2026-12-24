use crate::config::write_atomic_bytes;
use serde::{Deserialize, Serialize};
use std::collections::BTreeMap;
use std::fs;
use std::path::Path;

#[derive(Debug, Clone, Serialize, Deserialize, PartialEq)]
pub struct SystemConfValues {
    // Display & Graphics
    pub modern_ui: bool,
    pub resolution_preset: i32,
    pub antialias: i32,
    pub use_d3d: bool,
    pub quick_animation: i32,
    pub draw_field_spell: i32,
    pub field_spell_alpha: i32,
    pub enable_pendulum_scale: i32,
    // Audio
    pub enable_sound: bool,
    pub sound_volume: i32,
    pub enable_music: bool,
    pub music_volume: i32,
    pub music_mode: i32,
    // Duel Controls
    pub control_mode: i32,
    pub automonsterpos: i32,
    pub autospellpos: i32,
    pub autochain: i32,
    pub waitchain: i32,
    pub showchain: i32,
    pub auto_save_replay: i32,
    pub swap_yes_no_button: bool,
    pub confirm_card_select: bool,
    pub ask_mset: i32,
    pub prefer_expansion_script: i32,
    // Profile & UI
    pub nickname: String,
    pub hide_player_name: i32,
    pub locale: String,
}

pub fn htmod_recommended_defaults() -> SystemConfValues {
    SystemConfValues {
        modern_ui: true,
        resolution_preset: 0,
        antialias: 4,
        use_d3d: false,
        quick_animation: 0,
        draw_field_spell: 1,
        field_spell_alpha: 45,
        enable_pendulum_scale: 1,
        enable_sound: true,
        sound_volume: 50,
        enable_music: true,
        music_volume: 50,
        music_mode: 1,
        control_mode: 0,
        automonsterpos: 0,
        autospellpos: 0,
        autochain: 0,
        waitchain: 0,
        showchain: 0,
        auto_save_replay: 0,
        swap_yes_no_button: false,
        confirm_card_select: true,
        ask_mset: 1,
        prefer_expansion_script: 0,
        nickname: "Player".to_string(),
        hide_player_name: 0,
        locale: "zh-CN".to_string(),
    }
}

fn preset_to_dimensions(preset: i32) -> (i32, i32) {
    match preset {
        720 => (1280, 720),
        900 => (1600, 900),
        1080 => (1920, 1080),
        1440 => (2560, 1440),
        _ => (1600, 900),
    }
}

pub fn system_conf_path(userdata_dir: &Path) -> std::path::PathBuf {
    userdata_dir.join("system.conf")
}

fn parse_kv_line(line: &str) -> Option<(&str, &str)> {
    let trimmed = line.trim();
    if trimmed.is_empty() || trimmed.starts_with('#') {
        return None;
    }
    let (k, v) = trimmed.split_once('=')?;
    Some((k.trim(), v.trim()))
}

fn parse_bool(v: &str) -> bool {
    v.parse::<i32>().map(|n| n > 0).unwrap_or(false)
}

pub fn load_system_conf(userdata_dir: &Path) -> SystemConfValues {
    let mut cfg = htmod_recommended_defaults();
    let path = system_conf_path(userdata_dir);
    let Ok(raw) = fs::read_to_string(&path) else {
        return cfg;
    };
    for line in raw.lines() {
        let Some((k, v)) = parse_kv_line(line) else {
            continue;
        };
        match k {
            "modern_ui" => cfg.modern_ui = parse_bool(v),
            "resolution_preset" => {
                if let Ok(n) = v.parse::<i32>() {
                    cfg.resolution_preset = n;
                }
            }
            "antialias" => {
                if let Ok(n) = v.parse::<i32>() {
                    cfg.antialias = n;
                }
            }
            "use_d3d" => cfg.use_d3d = parse_bool(v),
            "quick_animation" => {
                if let Ok(n) = v.parse::<i32>() {
                    cfg.quick_animation = n;
                }
            }
            "draw_field_spell" => {
                if let Ok(n) = v.parse::<i32>() {
                    cfg.draw_field_spell = n;
                }
            }
            "field_spell_alpha" => {
                if let Ok(n) = v.parse::<i32>() {
                    cfg.field_spell_alpha = n.clamp(0, 100);
                }
            }
            "enable_pendulum_scale" => {
                if let Ok(n) = v.parse::<i32>() {
                    cfg.enable_pendulum_scale = n;
                }
            }
            "enable_sound" => cfg.enable_sound = parse_bool(v),
            "sound_volume" => {
                if let Ok(n) = v.parse::<i32>() {
                    cfg.sound_volume = n.clamp(0, 100);
                }
            }
            "enable_music" => cfg.enable_music = parse_bool(v),
            "music_volume" => {
                if let Ok(n) = v.parse::<i32>() {
                    cfg.music_volume = n.clamp(0, 100);
                }
            }
            "music_mode" => {
                if let Ok(n) = v.parse::<i32>() {
                    cfg.music_mode = n;
                }
            }
            "control_mode" => {
                if let Ok(n) = v.parse::<i32>() {
                    cfg.control_mode = n;
                }
            }
            "automonsterpos" => {
                if let Ok(n) = v.parse::<i32>() {
                    cfg.automonsterpos = n;
                }
            }
            "autospellpos" => {
                if let Ok(n) = v.parse::<i32>() {
                    cfg.autospellpos = n;
                }
            }
            "autochain" => {
                if let Ok(n) = v.parse::<i32>() {
                    cfg.autochain = n;
                }
            }
            "waitchain" => {
                if let Ok(n) = v.parse::<i32>() {
                    cfg.waitchain = n;
                }
            }
            "showchain" => {
                if let Ok(n) = v.parse::<i32>() {
                    cfg.showchain = n;
                }
            }
            "auto_save_replay" => {
                if let Ok(n) = v.parse::<i32>() {
                    cfg.auto_save_replay = n;
                }
            }
            "swap_yes_no_button" => cfg.swap_yes_no_button = parse_bool(v),
            "confirm_card_select" => cfg.confirm_card_select = parse_bool(v),
            "ask_mset" => {
                if let Ok(n) = v.parse::<i32>() {
                    cfg.ask_mset = n;
                }
            }
            "prefer_expansion_script" => {
                if let Ok(n) = v.parse::<i32>() {
                    cfg.prefer_expansion_script = n;
                }
            }
            "nickname" => cfg.nickname = v.to_string(),
            "hide_player_name" => {
                if let Ok(n) = v.parse::<i32>() {
                    cfg.hide_player_name = n;
                }
            }
            "locale" => {
                if !v.is_empty() {
                    cfg.locale = v.to_string();
                }
            }
            _ => {}
        }
    }
    cfg
}

fn build_updates_map(cfg: &SystemConfValues) -> Vec<(&'static str, String)> {
    let preset = match cfg.resolution_preset {
        0 | 720 | 900 | 1080 | 1440 => cfg.resolution_preset,
        _ => 0,
    };
    let b = |v: bool| if v { "1" } else { "0" }.to_string();
    let mut updates = vec![
        ("modern_ui", b(cfg.modern_ui)),
        ("resolution_preset", preset.to_string()),
    ];
    if preset != 0 {
        let (w, h) = preset_to_dimensions(preset);
        updates.push(("window_width", w.to_string()));
        updates.push(("window_height", h.to_string()));
    }
    updates.extend([
        ("antialias", cfg.antialias.to_string()),
        ("htmod_aa_init", "1".to_string()),
        ("use_d3d", b(cfg.use_d3d)),
        ("quick_animation", cfg.quick_animation.to_string()),
        ("draw_field_spell", cfg.draw_field_spell.to_string()),
        ("field_spell_alpha", cfg.field_spell_alpha.clamp(0, 100).to_string()),
        ("enable_pendulum_scale", cfg.enable_pendulum_scale.to_string()),
        ("enable_sound", b(cfg.enable_sound)),
        ("sound_volume", cfg.sound_volume.clamp(0, 100).to_string()),
        ("enable_music", b(cfg.enable_music)),
        ("music_volume", cfg.music_volume.clamp(0, 100).to_string()),
        ("music_mode", cfg.music_mode.to_string()),
        ("control_mode", cfg.control_mode.to_string()),
        ("automonsterpos", cfg.automonsterpos.to_string()),
        ("autospellpos", cfg.autospellpos.to_string()),
        ("autochain", cfg.autochain.to_string()),
        ("waitchain", cfg.waitchain.to_string()),
        ("showchain", cfg.showchain.to_string()),
        ("auto_save_replay", cfg.auto_save_replay.to_string()),
        ("swap_yes_no_button", b(cfg.swap_yes_no_button)),
        ("confirm_card_select", b(cfg.confirm_card_select)),
        ("ask_mset", cfg.ask_mset.to_string()),
        ("prefer_expansion_script", cfg.prefer_expansion_script.to_string()),
        ("nickname", cfg.nickname.trim().to_string()),
        ("hide_player_name", cfg.hide_player_name.to_string()),
        ("locale", cfg.locale.trim().to_string()),
    ]);
    updates
}

pub fn patch_system_conf_text(existing: &str, cfg: &SystemConfValues) -> String {
    let updates = build_updates_map(cfg);
    let mut lookup: BTreeMap<&str, (&str, bool)> = updates
        .iter()
        .map(|(k, v)| (*k, (v.as_str(), false)))
        .collect();

    let mut out_lines: Vec<String> = Vec::new();
    if existing.trim().is_empty() {
        out_lines.push("#config file".to_string());
        out_lines.push("#managed by YGOPro-HTmod launcher (unknown keys preserved)".to_string());
    } else {
        for line in existing.lines() {
            if let Some((k, _)) = parse_kv_line(line) {
                if let Some((new_val, seen)) = lookup.get_mut(k) {
                    out_lines.push(format!("{k} = {new_val}"));
                    *seen = true;
                    continue;
                }
            }
            out_lines.push(line.to_string());
        }
    }

    for (k, v) in &updates {
        if let Some((_, seen)) = lookup.get(*k) {
            if !seen {
                out_lines.push(format!("{k} = {v}"));
            }
        }
    }

    let mut content = out_lines.join("\n");
    content.push('\n');
    content
}

pub fn save_system_conf_patch(userdata_dir: &Path, cfg: &SystemConfValues) -> Result<(), String> {
    fs::create_dir_all(userdata_dir)
        .map_err(|e| format!("无法创建用户数据目录 {}: {e}", userdata_dir.display()))?;
    let path = system_conf_path(userdata_dir);
    let existing = fs::read_to_string(&path).unwrap_or_default();
    let patched = patch_system_conf_text(&existing, cfg);
    write_atomic_bytes(&path, patched.as_bytes())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn recommended_defaults_match_htmod_kernel() {
        let cfg = htmod_recommended_defaults();
        assert!(cfg.modern_ui);
        assert_eq!(cfg.resolution_preset, 0);
        assert_eq!(cfg.antialias, 4);
        assert_eq!(cfg.field_spell_alpha, 45);
        assert_eq!(cfg.sound_volume, 50);
        assert_eq!(cfg.music_volume, 50);
        assert_eq!(cfg.auto_save_replay, 0);
        assert!(cfg.confirm_card_select);
        assert_eq!(cfg.ask_mset, 1);

        let patched_auto = patch_system_conf_text("", &cfg);
        assert!(patched_auto.contains("resolution_preset = 0"));
        assert!(!patched_auto.contains("window_width ="));
        assert!(!patched_auto.contains("window_height ="));
    }

    #[test]
    fn patch_preserves_comments_order_and_camera_keys() {
        let original = "\
#config file
cam_x = 0.000
cam_y = -6.800
proj_top = 0.520
nickname = OldName
modern_ui = 0
textfont = fonts/MiSans-Medium.ttf 14
";
        let mut cfg = htmod_recommended_defaults();
        cfg.nickname = "DuelistHT".to_string();
        cfg.resolution_preset = 1080;
        cfg.antialias = 8;

        let patched = patch_system_conf_text(original, &cfg);
        assert!(patched.contains("#config file"));
        assert!(patched.contains("cam_x = 0.000"));
        assert!(patched.contains("cam_y = -6.800"));
        assert!(patched.contains("proj_top = 0.520"));
        assert!(patched.contains("textfont = fonts/MiSans-Medium.ttf 14"));
        assert!(patched.contains("nickname = DuelistHT"));
        assert!(patched.contains("modern_ui = 1"));
        assert!(patched.contains("window_width = 1920"));
        assert!(patched.contains("window_height = 1080"));
        assert!(patched.contains("antialias = 8"));
        assert!(patched.contains("htmod_aa_init = 1"));
        assert!(!patched.contains("nickname = OldName"));
    }

    #[test]
    fn load_and_save_roundtrip() {
        let dir = std::env::temp_dir().join(format!("htmod_sysconf_test_{}", std::process::id()));
        let _ = fs::remove_dir_all(&dir);
        let mut cfg = htmod_recommended_defaults();
        cfg.nickname = "测试玩家".to_string();
        cfg.field_spell_alpha = 65;
        cfg.sound_volume = 42;
        cfg.confirm_card_select = true;
        save_system_conf_patch(&dir, &cfg).expect("save should succeed");
        let loaded = load_system_conf(&dir);
        assert_eq!(loaded.nickname, "测试玩家");
        assert_eq!(loaded.field_spell_alpha, 65);
        assert_eq!(loaded.sound_volume, 42);
        assert!(loaded.confirm_card_select);
        let _ = fs::remove_dir_all(&dir);
    }
}
