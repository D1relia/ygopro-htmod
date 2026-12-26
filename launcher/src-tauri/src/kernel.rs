use crate::config::write_atomic_json;
use crate::locks::ProcessTracker;
use crate::logger::AppLogger;
use crate::mycard_sync::ActiveResourcesPointer;
use chrono::Local;
use serde::{Deserialize, Serialize};
use std::fs;
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};
use tauri::{AppHandle, Manager};
use walkdir::WalkDir;

#[cfg(windows)]
use std::os::windows::process::CommandExt;

#[cfg(windows)]
const CREATE_NO_WINDOW: u32 = 0x0800_0000;

const REQUIRED_CAPABILITIES: &[&str] = &[
    "workdir",
    "userdata",
    "assets",
    "expansions",
    "version_json",
];

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct BundleManifest {
    pub bundled: bool,
    pub build_id: String,
    pub htmod_version: String,
    #[serde(default)]
    pub kernel_rel: String,
    #[serde(default)]
    pub assets_rel: String,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct KernelVersionMeta {
    pub app: String,
    pub htmod_version: String,
    pub pro_version: u32,
    pub pro_version_hex: String,
    pub platform: String,
    pub arch: String,
    pub simd: String,
    pub capabilities: Vec<String>,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct CurrentKernelPointer {
    pub build_id: String,
    pub htmod_version: String,
    pub kernel_rel: String,
    pub assets_rel: String,
    pub installed_at: String,
    pub meta: KernelVersionMeta,
    #[serde(default)]
    pub core_sha256: Option<String>,
    #[serde(default)]
    pub assets_sha256: Option<String>,
    #[serde(default)]
    pub previous_build_id: Option<String>,
}

pub fn current_json_path(versions_dir: &Path) -> PathBuf {
    versions_dir.join("current.json")
}

pub fn load_current_kernel(versions_dir: &Path) -> Option<CurrentKernelPointer> {
    let raw = fs::read_to_string(current_json_path(versions_dir)).ok()?;
    let ptr: CurrentKernelPointer = serde_json::from_str(&raw).ok()?;
    let exe_path = versions_dir.join(&ptr.build_id).join(&ptr.kernel_rel);
    if exe_path.is_file() {
        Some(ptr)
    } else {
        None
    }
}

pub fn resolve_active_kernel_paths(versions_dir: &Path) -> Option<(CurrentKernelPointer, PathBuf, PathBuf, Option<PathBuf>)> {
    let ptr = load_current_kernel(versions_dir)?;
    let version_dir = versions_dir.join(&ptr.build_id);
    let exe_path = version_dir.join(&ptr.kernel_rel);
    let assets_dir = if ptr.assets_rel.is_empty() {
        None
    } else {
        let p = version_dir.join(&ptr.assets_rel);
        if p.is_dir() { Some(p) } else { None }
    };
    Some((ptr, version_dir, exe_path, assets_dir))
}

pub fn probe_kernel(exe_path: &Path) -> Result<KernelVersionMeta, String> {
    if !exe_path.is_file() {
        return Err(format!("内核可执行文件不存在: {}", exe_path.display()));
    }
    let mut cmd = Command::new(exe_path);
    cmd.arg("--version-json")
        .stdin(Stdio::null())
        .stdout(Stdio::piped())
        .stderr(Stdio::piped());

    #[cfg(windows)]
    cmd.creation_flags(CREATE_NO_WINDOW);

    let output = cmd
        .output()
        .map_err(|e| format!("执行内核探针失败 {}: {e}", exe_path.display()))?;

    if !output.status.success() {
        let stderr = String::from_utf8_lossy(&output.stderr);
        return Err(format!(
            "内核 --version-json 返回异常退出码 ({:?}): {}",
            output.status.code(),
            stderr.trim()
        ));
    }

    let stdout = String::from_utf8_lossy(&output.stdout).trim().to_string();
    if stdout.is_empty() {
        return Err("内核 --version-json 输出为空".to_string());
    }
    let meta: KernelVersionMeta = serde_json::from_str(&stdout)
        .map_err(|e| format!("解析内核元数据 JSON 失败 ({stdout}): {e}"))?;

    if meta.app != "YGOPro-HTmod" {
        return Err(format!("非预期的内核应用标识: {}", meta.app));
    }
    for cap in REQUIRED_CAPABILITIES {
        if !meta.capabilities.iter().any(|c| c == cap) {
            return Err(format!("内核缺少必需能力参数: {cap}"));
        }
    }
    Ok(meta)
}

fn copy_dir_recursive(src: &Path, dst: &Path) -> Result<(), String> {
    for entry in WalkDir::new(src).into_iter() {
        let entry = entry.map_err(|e| format!("遍历目录失败 {}: {e}", src.display()))?;
        let rel = entry
            .path()
            .strip_prefix(src)
            .map_err(|e| format!("计算相对路径失败: {e}"))?;
        let target = dst.join(rel);
        if entry.file_type().is_dir() {
            fs::create_dir_all(&target)
                .map_err(|e| format!("创建目录失败 {}: {e}", target.display()))?;
        } else if entry.file_type().is_file() {
            if let Some(parent) = target.parent() {
                fs::create_dir_all(parent)
                    .map_err(|e| format!("创建父目录失败 {}: {e}", parent.display()))?;
            }
            fs::copy(entry.path(), &target).map_err(|e| {
                format!(
                    "复制文件失败 {} -> {}: {e}",
                    entry.path().display(),
                    target.display()
                )
            })?;
        }
    }
    Ok(())
}

#[cfg(unix)]
fn ensure_executable(path: &Path) -> Result<(), String> {
    use std::os::unix::fs::PermissionsExt;
    let mut perms = fs::metadata(path)
        .map_err(|e| format!("读取权限失败 {}: {e}", path.display()))?
        .permissions();
    perms.set_mode(0o755);
    fs::set_permissions(path, perms)
        .map_err(|e| format!("设置执行权限失败 {}: {e}", path.display()))
}

#[cfg(not(unix))]
fn ensure_executable(_path: &Path) -> Result<(), String> {
    Ok(())
}

pub fn bootstrap_bundled_kernel(app: &AppHandle, versions_dir: &Path, logger: &AppLogger) {
    let Ok(resource_dir) = app.path().resource_dir() else {
        logger.warn("无法获取 Tauri resource_dir，跳过内置内核释放。");
        return;
    };
    let bundled_root = resource_dir.join("bundled");
    let manifest_path = bundled_root.join("bundle_manifest.json");
    let Ok(raw) = fs::read_to_string(&manifest_path) else {
        logger.info("未发现内置 bundle_manifest.json，保持当前版本池状态。");
        return;
    };
    let Ok(manifest) = serde_json::from_str::<BundleManifest>(&raw) else {
        logger.warn(format!("解析 {} 失败，跳过释放。", manifest_path.display()));
        return;
    };
    if !manifest.bundled {
        logger.info(format!(
            "当前为开发未合包模式 (build_id={})，跳过内核释放。",
            manifest.build_id
        ));
        return;
    }

    if let Some(existing) = load_current_kernel(versions_dir) {
        if existing.build_id == manifest.build_id {
            logger.info(format!(
                "当前内核已就绪: {} (HTmod v{})",
                existing.build_id, existing.htmod_version
            ));
            return;
        }
    }

    let staging_dir = versions_dir.join(format!("{}.staging", manifest.build_id));
    let final_dir = versions_dir.join(&manifest.build_id);
    let _ = fs::remove_dir_all(&staging_dir);

    let result: Result<CurrentKernelPointer, String> = (|| {
        fs::create_dir_all(&staging_dir)
            .map_err(|e| format!("创建内核暂存目录失败: {e}"))?;

        let src_kernel = bundled_root.join(&manifest.kernel_rel);
        let dst_kernel = staging_dir.join(&manifest.kernel_rel);
        if let Some(parent) = dst_kernel.parent() {
            fs::create_dir_all(parent).map_err(|e| format!("创建内核目录失败: {e}"))?;
        }
        fs::copy(&src_kernel, &dst_kernel).map_err(|e| {
            format!(
                "释放内置内核失败 {} -> {}: {e}",
                src_kernel.display(),
                dst_kernel.display()
            )
        })?;
        ensure_executable(&dst_kernel)?;

        if !manifest.assets_rel.is_empty() {
            let src_assets = bundled_root.join(&manifest.assets_rel);
            let dst_assets = staging_dir.join(&manifest.assets_rel);
            if src_assets.is_dir() {
                copy_dir_recursive(&src_assets, &dst_assets)?;
            }
        }

        let meta = probe_kernel(&dst_kernel)?;

        if final_dir.exists() {
            let _ = fs::remove_dir_all(&final_dir);
        }
        fs::rename(&staging_dir, &final_dir)
            .map_err(|e| format!("提交内核版本目录失败: {e}"))?;

        let prev_id = load_current_kernel(versions_dir)
            .map(|k| k.build_id)
            .filter(|id| id != &manifest.build_id);
        let pointer = CurrentKernelPointer {
            build_id: manifest.build_id.clone(),
            htmod_version: manifest.htmod_version.clone(),
            kernel_rel: manifest.kernel_rel.clone(),
            assets_rel: manifest.assets_rel.clone(),
            installed_at: Local::now().to_rfc3339(),
            meta,
            core_sha256: None,
            assets_sha256: None,
            previous_build_id: prev_id,
        };
        write_atomic_json(&current_json_path(versions_dir), &pointer)?;
        Ok(pointer)
    })();

    match result {
        Ok(ptr) => logger.info(format!(
            "已释放并自检通过内置内核: {} (HTmod v{}, {} {}, {})",
            ptr.build_id, ptr.htmod_version, ptr.meta.platform, ptr.meta.arch, ptr.meta.simd
        )),
        Err(err) => {
            let _ = fs::remove_dir_all(&staging_dir);
            logger.error(format!("内置内核释放失败: {err}"));
        }
    }
}

#[derive(Debug, Clone)]
pub enum LaunchMode {
    Main,
    Deck {
        category: Option<String>,
        deck: Option<String>,
    },
    Replay {
        file: Option<String>,
    },
    JoinServer {
        host: String,
        port: u16,
        password: String,
        username: String,
        deck_category: Option<String>,
        deck: Option<String>,
        auto_watch: bool,
    },
    Practice {
        port: u16,
        turn: u8,
        p0_hand: Vec<u32>,
        p1_hand: Vec<u32>,
        username: String,
        deck_category: Option<String>,
        deck: Option<String>,
    },
}

#[allow(clippy::too_many_arguments)]
pub fn build_launch_args_v2(
    official_snapshot: &Path,
    userdata_dir: &Path,
    assets_dir: Option<&Path>,
    prerelease_snapshot: Option<&Path>,
    overlays_dir: Option<&Path>,
    enable_prerelease: bool,
    pics_mode: &str,
    enable_sc_official: bool,
    mode: &LaunchMode,
) -> Result<Vec<String>, String> {
    let mut args = vec![
        "--workdir".to_string(),
        official_snapshot.to_string_lossy().to_string(),
        "--userdata".to_string(),
        userdata_dir.to_string_lossy().to_string(),
    ];

    if let Some(assets) = assets_dir {
        if assets.is_dir() {
            args.push("--assets".to_string());
            args.push(assets.to_string_lossy().to_string());
        }
    }

    let official_exp = official_snapshot.join("expansions");
    if official_exp.is_dir() {
        args.push("--expansions".to_string());
        args.push(official_exp.to_string_lossy().to_string());
    }

    if enable_prerelease {
        if let Some(pre) = prerelease_snapshot {
            if pre.is_dir() {
                args.push("--expansions".to_string());
                args.push(pre.to_string_lossy().to_string());
            }
        }
    }

    // HTmod overlays: mount pics overlay first, then sc_official text overlay last so it overrides names/descs cleanly.
    if let Some(ov) = overlays_dir {
        match pics_mode {
            "jp" => {
                let d = ov.join("pics_jp");
                if d.join("jp_pics.ypk").is_file() {
                    args.push("--expansions".to_string());
                    args.push(d.to_string_lossy().to_string());
                }
            }
            "sc" => {
                let d = ov.join("pics_sc");
                if d.join("sc_pics.ypk").is_file() {
                    args.push("--expansions".to_string());
                    args.push(d.to_string_lossy().to_string());
                }
            }
            _ => {}
        }
        if enable_sc_official {
            let d = ov.join("sc_official");
            if d.join("sc_official.cdb").is_file() {
                args.push("--expansions".to_string());
                args.push(d.to_string_lossy().to_string());
            }
        }
    }

    // IMPORTANT: mode tail flags MUST come last because gframe.cpp breaks/consumes after -d / -r / -j.
    match mode {
        LaunchMode::Main => {}
        LaunchMode::Deck { category, deck } => {
            if let Some(cat) = category.as_deref().filter(|s| !s.is_empty()) {
                args.push("--deck-category".to_string());
                args.push(cat.to_string());
            }
            args.push("-d".to_string());
            if let Some(d) = deck.as_deref().filter(|s| !s.is_empty()) {
                args.push(d.to_string());
            }
        }
        LaunchMode::Replay { file } => {
            if let Some(f) = file.as_deref().filter(|s| !s.is_empty()) {
                args.push("-r".to_string());
                args.push(f.to_string());
            } else {
                args.push("-k".to_string());
                args.push("-r".to_string());
            }
        }
        LaunchMode::JoinServer {
            host,
            port,
            password,
            username,
            deck_category,
            deck,
            auto_watch,
        } => {
            if !username.trim().is_empty() {
                args.push("-n".to_string());
                args.push(username.trim().to_string());
            }
            args.push("-h".to_string());
            args.push(host.trim().to_string());
            args.push("-p".to_string());
            args.push(port.to_string());
            if !password.is_empty() {
                args.push("-w".to_string());
                args.push(password.clone());
            }
            if *auto_watch {
                args.push("--auto-watch".to_string());
            }
            if let Some(cat) = deck_category.as_deref().filter(|s| !s.is_empty()) {
                args.push("--deck-category".to_string());
                args.push(cat.to_string());
            }
            // Note: in gframe.cpp, `-d <deck>` only sets lastdeck without breaking when followed by `-j`!
            if let Some(d) = deck.as_deref().filter(|s| !s.is_empty()) {
                args.push("-d".to_string());
                args.push(d.to_string());
            }
            args.push("-j".to_string());
        }
        LaunchMode::Practice {
            port,
            turn,
            p0_hand,
            p1_hand,
            username,
            deck_category,
            deck,
        } => {
            if !username.trim().is_empty() {
                args.push("-n".to_string());
                args.push(username.trim().to_string());
            }
            if let Some(cat) = deck_category.as_deref().filter(|s| !s.is_empty()) {
                args.push("--deck-category".to_string());
                args.push(cat.to_string());
            }
            // IMPORTANT: `-d <deck>` MUST come BEFORE `--practice-port` so gframe.cpp only sets
            // lastdeck instead of breaking into STARTUP_DECK_EDIT!
            if let Some(d) = deck.as_deref().filter(|s| !s.is_empty()) {
                args.push("-d".to_string());
                args.push(d.to_string());
            }
            args.push("--practice-port".to_string());
            args.push(port.to_string());
            args.push("--practice-turn".to_string());
            args.push(turn.min(&2).to_string());
            if !p0_hand.is_empty() {
                let s = p0_hand
                    .iter()
                    .map(|c| c.to_string())
                    .collect::<Vec<_>>()
                    .join(",");
                args.push("--practice-p0-hand".to_string());
                args.push(s);
            }
            if !p1_hand.is_empty() {
                let s = p1_hand
                    .iter()
                    .map(|c| c.to_string())
                    .collect::<Vec<_>>()
                    .join(",");
                args.push("--practice-p1-hand".to_string());
                args.push(s);
            }
        }
    }

    Ok(args)
}

#[allow(clippy::too_many_arguments)]
pub fn build_launch_args(
    official_snapshot: &Path,
    userdata_dir: &Path,
    assets_dir: Option<&Path>,
    prerelease_snapshot: Option<&Path>,
    overlays_dir: Option<&Path>,
    enable_prerelease: bool,
    pics_mode: &str,
    enable_sc_official: bool,
    mode: &str,
) -> Result<Vec<String>, String> {
    let lm = match mode {
        "main" => LaunchMode::Main,
        "deck" => LaunchMode::Deck {
            category: None,
            deck: None,
        },
        "replay" => LaunchMode::Replay { file: None },
        other => return Err(format!("不支持的启动模式: {other}")),
    };
    build_launch_args_v2(
        official_snapshot,
        userdata_dir,
        assets_dir,
        prerelease_snapshot,
        overlays_dir,
        enable_prerelease,
        pics_mode,
        enable_sc_official,
        &lm,
    )
}

#[allow(clippy::too_many_arguments)]
pub fn launch_game_advanced(
    versions_dir: &Path,
    resources_dir: &Path,
    overlays_dir: &Path,
    userdata_dir: &Path,
    enable_prerelease: bool,
    pics_mode: &str,
    enable_sc_official: bool,
    mode: &LaunchMode,
    tracker: &ProcessTracker,
    logger: &AppLogger,
) -> Result<u32, String> {
    launch_game_advanced_with_exit(
        versions_dir,
        resources_dir,
        overlays_dir,
        userdata_dir,
        enable_prerelease,
        pics_mode,
        enable_sc_official,
        mode,
        tracker,
        logger,
        None,
    )
}

#[allow(clippy::too_many_arguments)]
pub fn launch_game_advanced_with_exit(
    versions_dir: &Path,
    resources_dir: &Path,
    overlays_dir: &Path,
    userdata_dir: &Path,
    enable_prerelease: bool,
    pics_mode: &str,
    enable_sc_official: bool,
    mode: &LaunchMode,
    tracker: &ProcessTracker,
    logger: &AppLogger,
    on_exit: Option<Box<dyn FnOnce(u32, Option<i32>) + Send>>,
) -> Result<u32, String> {
    let (_ptr, _ver_dir, exe_path, assets_dir) = resolve_active_kernel_paths(versions_dir)
        .ok_or_else(|| "尚未就绪可用的 HTmod 内核。请使用完整安装包安装，或在开发环境放置内核。".to_string())?;

    let active_path = resources_dir.join("active.json");
    let raw = fs::read_to_string(&active_path)
        .map_err(|_| "尚未同步 MyCard 官方游戏资源，请先在控制台点击「同步游戏资源」。".to_string())?;
    let active: ActiveResourcesPointer = serde_json::from_str(&raw)
        .map_err(|e| format!("读取 active.json 失败: {e}"))?;

    let official_snapshot = active
        .official_snapshot
        .as_ref()
        .map(|s| resources_dir.join("snapshots").join(s))
        .filter(|p| p.is_dir())
        .ok_or_else(|| "当前官方资源快照不存在，请重新同步游戏资源。".to_string())?;

    let prerelease_snapshot = active
        .prerelease_snapshot
        .as_ref()
        .map(|s| resources_dir.join("snapshots").join(s))
        .filter(|p| p.is_dir());

    fs::create_dir_all(userdata_dir)
        .map_err(|e| format!("创建用户数据目录失败: {e}"))?;

    let args = build_launch_args_v2(
        &official_snapshot,
        userdata_dir,
        assets_dir.as_deref(),
        prerelease_snapshot.as_deref(),
        Some(overlays_dir),
        enable_prerelease,
        pics_mode,
        enable_sc_official,
        mode,
    )?;

    logger.info(format!(
        "启动游戏: {} {}",
        exe_path.display(),
        args.join(" ")
    ));

    let mut cmd = Command::new(&exe_path);
    cmd.current_dir(&official_snapshot)
        .args(&args)
        .stdin(Stdio::null())
        .stdout(Stdio::null())
        .stderr(Stdio::null());

    if let LaunchMode::JoinServer { host, deck, .. } = mode {
        if !host.trim().is_empty() {
            cmd.env("HTMOD_LAUNCH_HOST", host.trim());
        }
        if let Some(d) = deck.as_deref().map(str::trim).filter(|s| !s.is_empty()) {
            cmd.env("HTMOD_LAUNCH_DECK_NAME", d);
        }
    }

    let child = cmd
        .spawn()
        .map_err(|e| format!("启动游戏进程失败: {e}"))?;

    let pid = child.id();
    if let Some(cb) = on_exit {
        tracker.register_with_exit(child, cb);
    } else {
        tracker.register(child);
    }
    Ok(pid)
}

#[allow(clippy::too_many_arguments)]
pub fn launch_game_process(
    versions_dir: &Path,
    resources_dir: &Path,
    overlays_dir: &Path,
    userdata_dir: &Path,
    enable_prerelease: bool,
    pics_mode: &str,
    enable_sc_official: bool,
    mode: &str,
    tracker: &ProcessTracker,
    logger: &AppLogger,
) -> Result<u32, String> {
    let lm = match mode {
        "main" => LaunchMode::Main,
        "deck" => LaunchMode::Deck {
            category: None,
            deck: None,
        },
        "replay" => LaunchMode::Replay { file: None },
        other => return Err(format!("不支持的启动模式: {other}")),
    };
    launch_game_advanced(
        versions_dir,
        resources_dir,
        overlays_dir,
        userdata_dir,
        enable_prerelease,
        pics_mode,
        enable_sc_official,
        &lm,
        tracker,
        logger,
    )
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn launch_args_place_mode_flags_last() {
        let dir = std::env::temp_dir().join(format!("htmod_kernel_test_{}", std::process::id()));
        let official = dir.join("official");
        let official_exp = official.join("expansions");
        let pre = dir.join("pre");
        let assets = dir.join("assets");
        let userdata = dir.join("userdata");
        let overlays = dir.join("overlays");
        for d in [
            &official,
            &official_exp,
            &pre,
            &assets,
            &userdata,
            &overlays.join("pics_jp"),
            &overlays.join("sc_official"),
        ] {
            fs::create_dir_all(d).unwrap();
        }
        fs::write(overlays.join("pics_jp").join("jp_pics.ypk"), b"zip").unwrap();
        fs::write(overlays.join("sc_official").join("sc_official.cdb"), b"db").unwrap();

        let deck_args = build_launch_args(
            &official,
            &userdata,
            Some(&assets),
            Some(&pre),
            Some(&overlays),
            true,
            "jp",
            true,
            "deck",
        )
        .unwrap();
        assert_eq!(deck_args[0], "--workdir");
        assert_eq!(deck_args.last().map(String::as_str), Some("-d"));
        assert!(!deck_args.contains(&"-k".to_string()));
        let jp_idx = deck_args.iter().position(|a| a.contains("pics_jp")).unwrap();
        let sc_idx = deck_args.iter().position(|a| a.contains("sc_official")).unwrap();
        assert!(jp_idx < sc_idx);

        let replay_args = build_launch_args(
            &official,
            &userdata,
            Some(&assets),
            Some(&pre),
            Some(&overlays),
            false,
            "default",
            false,
            "replay",
        )
        .unwrap();
        assert_eq!(&replay_args[replay_args.len() - 2..], &["-k", "-r"]);
        assert!(!replay_args.contains(&pre.to_string_lossy().to_string()));
        assert!(!replay_args.iter().any(|a| a.contains("sc_official")));

        let replay_file_args = build_launch_args_v2(
            &official,
            &userdata,
            Some(&assets),
            Some(&pre),
            Some(&overlays),
            false,
            "default",
            false,
            &LaunchMode::Replay {
                file: Some("match1.yrp".to_string()),
            },
        )
        .unwrap();
        assert_eq!(&replay_file_args[replay_file_args.len() - 2..], &["-r", "match1.yrp"]);
        assert!(!replay_file_args.contains(&"-k".to_string()));

        let main_args = build_launch_args(&official, &userdata, None, None, None, false, "default", false, "main").unwrap();
        assert!(!main_args.contains(&"-k".to_string()));

        let join_args = build_launch_args_v2(
            &official,
            &userdata,
            Some(&assets),
            Some(&pre),
            Some(&overlays),
            true,
            "jp",
            true,
            &LaunchMode::JoinServer {
                host: "tiramisu.moenext.com".to_string(),
                port: 8911,
                password: "secret".to_string(),
                username: "Duelist".to_string(),
                deck_category: Some("meta".to_string()),
                deck: Some("BlueEyes".to_string()),
                auto_watch: false,
            },
        )
        .unwrap();
        assert_eq!(join_args.last().map(String::as_str), Some("-j"));
        assert!(join_args.windows(2).any(|w| w == ["-h", "tiramisu.moenext.com"]));
        assert!(join_args.windows(2).any(|w| w == ["-p", "8911"]));
        assert!(join_args.windows(2).any(|w| w == ["-d", "BlueEyes"]));

        let practice_args = build_launch_args_v2(
            &official,
            &userdata,
            Some(&assets),
            Some(&pre),
            Some(&overlays),
            true,
            "jp",
            true,
            &LaunchMode::Practice {
                port: 19999,
                turn: 0,
                p0_hand: vec![14558127, 23434538],
                p1_hand: vec![10045474],
                username: "Tester".to_string(),
                deck_category: Some("meta".to_string()),
                deck: Some("BlueEyes".to_string()),
            },
        )
        .unwrap();
        let d_pos = practice_args.iter().position(|x| x == "-d").unwrap();
        let p_pos = practice_args.iter().position(|x| x == "--practice-port").unwrap();
        assert!(d_pos < p_pos);
        assert!(practice_args.windows(2).any(|w| w == ["--practice-port", "19999"]));
        assert!(practice_args.windows(2).any(|w| w == ["--practice-turn", "0"]));
        assert!(practice_args.windows(2).any(|w| w == ["--practice-p0-hand", "14558127,23434538"]));
        assert!(practice_args.windows(2).any(|w| w == ["--practice-p1-hand", "10045474"]));

        let _ = fs::remove_dir_all(&dir);
    }
}
