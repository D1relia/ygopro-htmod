use serde::{Deserialize, Serialize};
use std::fs::{self, File};
use std::io::Write;
use std::path::{Path, PathBuf};

fn default_true() -> bool {
    true
}

fn default_pics_mode() -> String {
    "default".to_string()
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct CustomServerEntry {
    pub id: String,
    pub name: String,
    pub host: String,
    pub port: u16,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct LauncherConfig {
    pub data_root: PathBuf,
    #[serde(default = "default_true")]
    pub enable_prerelease: bool,
    #[serde(default)]
    pub prerelease_explicitly_set: bool,
    #[serde(default)]
    pub enable_sc_official: bool,
    #[serde(default = "default_pics_mode")]
    pub pics_mode: String,
    #[serde(default)]
    pub custom_mirror_prefix: Option<String>,
    #[serde(default)]
    pub custom_servers: Vec<CustomServerEntry>,
    #[serde(default)]
    pub last_arena_deck: Option<String>,
    #[serde(default)]
    pub last_mycard_dir: Option<String>,
    #[serde(default)]
    pub onboarding_dismissed: bool,
    #[serde(default = "default_true")]
    pub auto_classify_mycard_replays: bool,
}

impl Default for LauncherConfig {
    fn default() -> Self {
        Self {
            data_root: default_data_root(),
            enable_prerelease: true,
            prerelease_explicitly_set: false,
            enable_sc_official: false,
            pics_mode: default_pics_mode(),
            custom_mirror_prefix: None,
            custom_servers: Vec::new(),
            last_arena_deck: None,
            last_mycard_dir: None,
            onboarding_dismissed: false,
            auto_classify_mycard_replays: true,
        }
    }
}

/// Legacy fixed OS directory:
/// - Windows: %LOCALAPPDATA%\HTmod
/// - macOS: ~/Library/Application Support/HTmod
pub fn legacy_os_bootstrap_dir() -> PathBuf {
    dirs::data_local_dir()
        .or_else(dirs::home_dir)
        .unwrap_or_else(|| PathBuf::from("."))
        .join("HTmod")
}

#[cfg(windows)]
fn is_dir_writable(dir: &Path) -> bool {
    let lower = dir.to_string_lossy().to_ascii_lowercase();
    if lower.ends_with(r"\deps") || lower.ends_with("/deps") {
        return false;
    }
    let probe = dir.join(format!(".htmod_cfg_probe_{}.tmp", std::process::id()));
    match File::create(&probe) {
        Ok(f) => {
            drop(f);
            let _ = fs::remove_file(&probe);
            true
        }
        Err(_) => false,
    }
}

/// Returns the bootstrap directory:
/// - Windows: co-located with the installed executable directory when writable
///   (so launcher_config.json and data dirs live right inside the HTmod install folder);
///   falls back to %LOCALAPPDATA%\HTmod if installed in a read-only path (e.g. Program Files).
/// - macOS: ~/Library/Application Support/HTmod (never mutate inside .app bundle).
pub fn bootstrap_dir() -> PathBuf {
    #[cfg(windows)]
    {
        if let Ok(exe) = std::env::current_exe() {
            if let Some(dir) = exe.parent() {
                if is_dir_writable(dir) {
                    return dir.to_path_buf();
                }
            }
        }
    }
    legacy_os_bootstrap_dir()
}

pub fn default_data_root() -> PathBuf {
    bootstrap_dir()
}

pub fn config_file_path() -> PathBuf {
    bootstrap_dir().join("launcher_config.json")
}

impl LauncherConfig {
    pub fn load_or_default() -> Self {
        let path = config_file_path();
        if let Ok(raw) = fs::read_to_string(&path) {
            if let Ok(mut cfg) = serde_json::from_str::<LauncherConfig>(&raw) {
                if cfg.data_root.as_os_str().is_empty() {
                    cfg.data_root = default_data_root();
                }
                if !cfg.prerelease_explicitly_set && !cfg.enable_prerelease {
                    cfg.enable_prerelease = true;
                    let _ = cfg.save();
                }
                return cfg;
            }
        }
        let legacy_path = legacy_os_bootstrap_dir().join("launcher_config.json");
        if legacy_path != path {
            if let Ok(raw) = fs::read_to_string(&legacy_path) {
                if let Ok(mut cfg) = serde_json::from_str::<LauncherConfig>(&raw) {
                    if cfg.data_root.as_os_str().is_empty() {
                        cfg.data_root = default_data_root();
                    }
                    if !cfg.prerelease_explicitly_set && !cfg.enable_prerelease {
                        cfg.enable_prerelease = true;
                    }
                    // Co-locate config file into the installed HTmod folder while preserving
                    // existing data_root so already-downloaded resources remain intact.
                    let _ = cfg.save();
                    return cfg;
                }
            }
        }
        Self::default()
    }

    pub fn save(&self) -> Result<(), String> {
        write_atomic_json(&config_file_path(), self)
    }

    pub fn versions_dir(&self) -> PathBuf {
        self.data_root.join("versions")
    }

    pub fn resources_dir(&self) -> PathBuf {
        self.data_root.join("resources")
    }

    pub fn overlays_dir(&self) -> PathBuf {
        self.data_root.join("overlays")
    }

    pub fn userdata_dir(&self) -> PathBuf {
        self.data_root.join("userdata")
    }

    pub fn logs_dir(&self) -> PathBuf {
        self.data_root.join("logs")
    }

    pub fn sync_lock_path(&self) -> PathBuf {
        self.data_root.join(".htmod_sync.lock")
    }

    pub fn ensure_dirs(&self) -> Result<(), String> {
        for dir in [
            self.versions_dir(),
            self.resources_dir(),
            self.resources_dir().join("snapshots"),
            self.resources_dir().join("cache").join("downloads"),
            self.overlays_dir(),
            self.overlays_dir().join("sc_official"),
            self.overlays_dir().join("pics_jp"),
            self.overlays_dir().join("pics_sc"),
            self.overlays_dir().join("cache"),
            self.userdata_dir(),
            self.userdata_dir().join("deck"),
            self.userdata_dir().join("replay"),
            self.userdata_dir().join("screenshots"),
            self.logs_dir(),
        ] {
            fs::create_dir_all(&dir)
                .map_err(|e| format!("无法创建目录 {}: {e}", dir.display()))?;
        }
        Ok(())
    }
}

pub fn write_atomic_bytes(path: &Path, bytes: &[u8]) -> Result<(), String> {
    if let Some(parent) = path.parent() {
        fs::create_dir_all(parent)
            .map_err(|e| format!("无法创建父目录 {}: {e}", parent.display()))?;
    }
    let tmp_name = format!(
        ".{}.tmp.{}",
        path.file_name()
            .and_then(|n| n.to_str())
            .unwrap_or("file"),
        std::process::id()
    );
    let tmp_path = path.with_file_name(tmp_name);
    {
        let mut f = File::create(&tmp_path)
            .map_err(|e| format!("无法创建临时文件 {}: {e}", tmp_path.display()))?;
        f.write_all(bytes)
            .map_err(|e| format!("写入临时文件失败 {}: {e}", tmp_path.display()))?;
        f.sync_all()
            .map_err(|e| format!("刷新临时文件失败 {}: {e}", tmp_path.display()))?;
    }
    #[cfg(windows)]
    {
        if path.exists() {
            let _ = fs::remove_file(path);
        }
    }
    fs::rename(&tmp_path, path).map_err(|e| {
        let _ = fs::remove_file(&tmp_path);
        format!(
            "原子替换文件失败 {} -> {}: {e}",
            tmp_path.display(),
            path.display()
        )
    })
}

pub fn write_atomic_json<T: Serialize>(path: &Path, value: &T) -> Result<(), String> {
    let json = serde_json::to_vec_pretty(value)
        .map_err(|e| format!("序列化 JSON 失败: {e}"))?;
    write_atomic_bytes(path, &json)
}
