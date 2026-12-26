pub mod config;
pub mod decks_replays;
pub mod kernel;
pub mod locks;
pub mod logger;
pub mod match_tracker;
pub mod migration;
pub mod mycard_arena;
pub mod mycard_compat;
pub mod mycard_sync;
pub mod pics_overlay;
pub mod practice_bot;
pub mod sc_overlay;
pub mod self_update;
pub mod system_conf;

use config::{CustomServerEntry, LauncherConfig};
use decks_replays::{
    build_mycard_ai_password, build_srvpro_password, create_deck_category, create_replay_category,
    delete_deck_category, delete_local_decks, delete_local_replays, delete_replay_category,
    list_deck_categories, list_local_decks, list_local_replays, list_replay_categories,
    move_decks_to_category, move_replays_to_category, rename_deck_category,
    rename_replay_category, snapshot_root_replay_names, validate_deck_legality, DeckSummary,
    DeckValidationResult, ReplaySummary, SrvproRoomOptions,
};
use kernel::{
    bootstrap_bundled_kernel, launch_game_advanced_with_exit, load_current_kernel,
    resolve_active_kernel_paths, KernelVersionMeta, LaunchMode,
};
use locks::ProcessTracker;
use logger::{read_tail_lines, AppLogger, LogEntry};
use match_tracker::{
    auto_classify_new_mycard_replays, build_enriched_arena_profile, export_match_deck_to_ydk,
    list_enriched_replays, organize_existing_mycard_replays, resolve_card_previews,
    save_match_override, CardPreviewInfo, EnrichedArenaProfile, EnrichedReplaySummary,
    MatchOverride,
};
use migration::{cleanup_old_data_directories, migrate_data_directories};
use mycard_arena::{
    clear_session_keyring, encode_mycard_room_password, fetch_arena_profile, is_mycard_auth_host,
    login as arena_login, restore_session as arena_restore_session,
    start_match as arena_start_match, ArenaProfile, MyCardAccountInfo, MyCardCreateRoomOpts,
    MyCardSession,
};
use mycard_compat::{
    detect_mycard_dirs, import_mycard_userdata, sync_htmod_to_mycard, CompatSyncReport,
    ImportReport,
};
use mycard_sync::{
    check_updates, load_active_resources, sync_all_resources, ActiveResourcesPointer,
    UpdateCheckResult,
};
use pics_overlay::{get_pics_overlay_status, sync_pics_overlay, PicsSyncReport};
use sc_overlay::{sc_overlay_is_ready, update_sc_overlay, ScOverlayReport};
use self_update::{
    apply_kernel_update, check_htmod_updates, download_launcher_installer, probe_mirrors,
    rollback_kernel, MirrorLatency, SelfUpdateCheckResult,
};
use serde::Serialize;
use std::path::PathBuf;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex};
use system_conf::{
    htmod_recommended_defaults, load_system_conf, save_system_conf_patch, SystemConfValues,
};
use tauri::{AppHandle, Emitter, Manager, State, WebviewUrl, WebviewWindowBuilder};
use tauri_plugin_opener::OpenerExt;
use tokio::sync::Notify;

pub struct AppState {
    pub config: Mutex<LauncherConfig>,
    pub logger: Arc<AppLogger>,
    pub tracker: Arc<ProcessTracker>,
    pub pics_cancel: Arc<AtomicBool>,
    pub mycard_session: Mutex<Option<MyCardSession>>,
    pub match_cancel: Arc<Notify>,
    pub matching_active: Arc<AtomicBool>,
}

#[derive(Debug, Clone, Serialize)]
pub struct MatchStatusEvent {
    pub status: String, // "matching" | "matched" | "cancelled" | "error"
    pub message: String,
    pub room: Option<String>,
}

#[derive(Debug, Clone, Serialize)]
pub struct GameExitedEvent {
    pub pid: u32,
    pub mode: String,
    pub is_arena: bool,
    pub arena: Option<String>,
    pub exit_code: Option<i32>,
}

fn make_game_exit_callback(
    app: AppHandle,
    mode: &str,
    is_arena: bool,
    arena: Option<String>,
) -> Box<dyn FnOnce(u32, Option<i32>) + Send> {
    let mode_owned = mode.to_string();
    Box::new(move |pid, exit_code| {
        if is_arena {
            if let Some(win) = app.get_webview_window("main") {
                let _ = win.unminimize();
                let _ = win.set_focus();
            }
        }
        let _ = app.emit(
            "game-exited",
            GameExitedEvent {
                pid,
                mode: mode_owned,
                is_arena,
                arena,
                exit_code,
            },
        );
    })
}

#[derive(Debug, Clone, Serialize)]
pub struct AppOverview {
    pub platform: String,
    pub launcher_version: String,
    pub data_root: String,
    pub enable_prerelease: bool,
    pub enable_sc_official: bool,
    pub pics_mode: String,
    pub custom_mirror_prefix: Option<String>,
    pub custom_servers: Vec<CustomServerEntry>,
    pub last_arena_deck: Option<String>,
    pub last_mycard_dir: Option<String>,
    pub onboarding_dismissed: bool,
    pub auto_classify_mycard_replays: bool,
    pub kernel_ready: bool,
    pub kernel_build_id: Option<String>,
    pub kernel_meta: Option<KernelVersionMeta>,
    pub can_rollback_kernel: bool,
    pub previous_kernel_build_id: Option<String>,
    pub resources: ActiveResourcesPointer,
    pub resources_ready: bool,
    pub sc_overlay_ready: bool,
    pub pics_jp_count: usize,
    pub pics_sc_count: usize,
    pub detected_mycard_dirs: Vec<String>,
    pub running_game_count: usize,
    pub is_syncing: bool,
}

#[derive(Debug, Clone, Serialize)]
pub struct DiagnosticsInfo {
    pub platform: String,
    pub launcher_version: String,
    pub data_root: String,
    pub config_file: String,
    pub versions_dir: String,
    pub resources_dir: String,
    pub userdata_dir: String,
    pub logs_dir: String,
    pub system_conf_path: String,
    pub kernel_meta: Option<KernelVersionMeta>,
    pub resources: ActiveResourcesPointer,
    pub launcher_logs: Vec<LogEntry>,
    pub game_error_log: String,
}

fn current_platform() -> &'static str {
    if cfg!(target_os = "windows") {
        "windows"
    } else if cfg!(target_os = "macos") {
        "macos"
    } else {
        "linux"
    }
}

fn snapshot_config(state: &State<'_, AppState>) -> Result<LauncherConfig, String> {
    state
        .config
        .lock()
        .map(|g| g.clone())
        .map_err(|_| "配置锁异常".to_string())
}

fn resolve_active_snapshots(cfg: &LauncherConfig) -> Result<(PathBuf, Option<PathBuf>), String> {
    let resources_dir = cfg.resources_dir();
    let active = load_active_resources(&resources_dir);
    let official = active
        .official_snapshot
        .as_ref()
        .map(|s| resources_dir.join("snapshots").join(s))
        .filter(|p| p.is_dir())
        .ok_or_else(|| "尚未同步 MyCard 官方游戏资源，请先在控制台完成同步。".to_string())?;
    let pre = if cfg.enable_prerelease {
        active
            .prerelease_snapshot
            .as_ref()
            .map(|s| resources_dir.join("snapshots").join(s))
            .filter(|p| p.is_dir())
    } else {
        None
    };
    Ok((official, pre))
}

#[tauri::command]
fn get_app_overview(state: State<'_, AppState>) -> Result<AppOverview, String> {
    let cfg = snapshot_config(&state)?;
    let kernel = load_current_kernel(&cfg.versions_dir());
    let resources = load_active_resources(&cfg.resources_dir());
    let resources_ready = resources
        .official_snapshot
        .as_ref()
        .map(|s| cfg.resources_dir().join("snapshots").join(s).is_dir())
        .unwrap_or(false);
    let overlays_dir = cfg.overlays_dir();
    let prev_id = kernel.as_ref().and_then(|k| k.previous_build_id.clone());
    let can_rollback_kernel = prev_id
        .as_ref()
        .map(|id| cfg.versions_dir().join(id).is_dir())
        .unwrap_or(false);

    Ok(AppOverview {
        platform: current_platform().to_string(),
        launcher_version: env!("CARGO_PKG_VERSION").to_string(),
        data_root: cfg.data_root.to_string_lossy().to_string(),
        enable_prerelease: cfg.enable_prerelease,
        enable_sc_official: cfg.enable_sc_official,
        pics_mode: cfg.pics_mode.clone(),
        custom_mirror_prefix: cfg.custom_mirror_prefix.clone(),
        custom_servers: cfg.custom_servers.clone(),
        last_arena_deck: cfg.last_arena_deck.clone(),
        last_mycard_dir: cfg.last_mycard_dir.clone(),
        onboarding_dismissed: cfg.onboarding_dismissed,
        auto_classify_mycard_replays: cfg.auto_classify_mycard_replays,
        kernel_ready: kernel.is_some(),
        kernel_build_id: kernel.as_ref().map(|k| k.build_id.clone()),
        kernel_meta: kernel.map(|k| k.meta),
        can_rollback_kernel,
        previous_kernel_build_id: prev_id,
        resources,
        resources_ready,
        sc_overlay_ready: sc_overlay_is_ready(&overlays_dir),
        pics_jp_count: get_pics_overlay_status(&overlays_dir, "jp").pic_count,
        pics_sc_count: get_pics_overlay_status(&overlays_dir, "sc").pic_count,
        detected_mycard_dirs: detect_mycard_dirs(),
        running_game_count: state.tracker.prune_and_count(),
        is_syncing: state.tracker.is_syncing(),
    })
}

#[tauri::command]
async fn check_resource_updates(state: State<'_, AppState>) -> Result<UpdateCheckResult, String> {
    let cfg = snapshot_config(&state)?;
    state.logger.info("正在检查 MyCard 官方资源更新…");
    check_updates(&cfg.resources_dir(), cfg.enable_prerelease).await
}

#[tauri::command]
async fn start_resource_sync(
    app: AppHandle,
    state: State<'_, AppState>,
    seed_mycard_dir: Option<String>,
    also_import_userdata: Option<bool>,
) -> Result<ActiveResourcesPointer, String> {
    let cfg = snapshot_config(&state)?;
    let tracker = Arc::clone(&state.tracker);
    let logger = Arc::clone(&state.logger);
    let lock_path = cfg.sync_lock_path();
    let _guard = tracker.acquire_sync_guard(&lock_path)?;

    let seed_path = seed_mycard_dir
        .as_deref()
        .map(str::trim)
        .filter(|s| !s.is_empty())
        .map(PathBuf::from)
        .or_else(|| detect_mycard_dirs().into_iter().next().map(PathBuf::from));

    if also_import_userdata.unwrap_or(false) {
        if let Some(src) = &seed_path {
            match import_mycard_userdata(src, &cfg.userdata_dir()) {
                Ok(report) => logger.info(format!(
                    "首次同步已导入本机萌卡数据: 卡组 +{} (跳过 {}), 录像 +{} (跳过 {})",
                    report.decks_copied,
                    report.decks_skipped,
                    report.replays_copied,
                    report.replays_skipped
                )),
                Err(e) => logger.warn(format!("自动导入本机萌卡数据跳过: {e}")),
            }
        }
    }

    let result = sync_all_resources(
        &cfg.resources_dir(),
        cfg.enable_prerelease,
        seed_path,
        &app,
        &logger,
    )
    .await;

    match &result {
        Ok(active) => {
            logger.info(format!(
                "资源同步完成: 正式版 {:?}, 超先行版 {:?}",
                active.official_version, active.prerelease_version
            ));
            if cfg.enable_sc_official {
                if let Some(off_name) = &active.official_snapshot {
                    let official_dir = cfg.resources_dir().join("snapshots").join(off_name);
                    let pre_dir = if cfg.enable_prerelease {
                        active
                            .prerelease_snapshot
                            .as_ref()
                            .map(|s| cfg.resources_dir().join("snapshots").join(s))
                    } else {
                        None
                    };
                    let fallbacks = collect_sc_fallback_zips(&cfg, Some(&app));
                    if let Err(err) = update_sc_overlay(
                        &official_dir,
                        pre_dir.as_deref(),
                        &cfg.overlays_dir(),
                        &fallbacks,
                        Some(&app),
                        &logger,
                    )
                    .await
                    {
                        logger.warn(format!("同步后自动刷新简中官译失败: {err}"));
                    }
                }
            }
        }
        Err(e) => logger.error(format!("资源同步失败: {e}")),
    }

    result
}

#[tauri::command]
fn set_prerelease_enabled(state: State<'_, AppState>, enabled: bool) -> Result<(), String> {
    let mut cfg = state.config.lock().map_err(|_| "配置锁异常".to_string())?;
    cfg.enable_prerelease = enabled;
    cfg.prerelease_explicitly_set = true;
    cfg.save()?;
    state
        .logger
        .info(format!("超先行卡开关已更新为: {enabled}"));
    Ok(())
}

#[tauri::command]
fn set_sc_official_enabled(state: State<'_, AppState>, enabled: bool) -> Result<(), String> {
    let mut cfg = state.config.lock().map_err(|_| "配置锁异常".to_string())?;
    cfg.enable_sc_official = enabled;
    cfg.save()?;
    state
        .logger
        .info(format!("简中官译覆写开关已更新为: {enabled}"));
    Ok(())
}

fn collect_sc_fallback_zips(cfg: &LauncherConfig, app: Option<&AppHandle>) -> Vec<PathBuf> {
    let mut paths: Vec<PathBuf> = Vec::new();
    let mut push_unique = |p: PathBuf| {
        if !paths.contains(&p) {
            paths.push(p);
        }
    };
    if let Some((_ptr, _ver_dir, _exe, Some(assets_dir))) =
        resolve_active_kernel_paths(&cfg.versions_dir())
    {
        push_unique(assets_dir.join("cards.zip"));
    }
    if let Some(handle) = app {
        if let Ok(res_dir) = handle.path().resource_dir() {
            push_unique(res_dir.join("bundled").join("assets").join("cards.zip"));
        }
    }
    for dir in detect_mycard_dirs() {
        push_unique(PathBuf::from(dir).join("expansions").join("cards.zip"));
    }
    paths
}

#[tauri::command]
async fn update_sc_overlay_cmd(
    app: AppHandle,
    state: State<'_, AppState>,
) -> Result<ScOverlayReport, String> {
    let cfg = snapshot_config(&state)?;
    let (official, pre) = resolve_active_snapshots(&cfg)?;
    let logger = Arc::clone(&state.logger);
    let fallbacks = collect_sc_fallback_zips(&cfg, Some(&app));
    update_sc_overlay(
        &official,
        pre.as_deref(),
        &cfg.overlays_dir(),
        &fallbacks,
        Some(&app),
        &logger,
    )
    .await
}

#[tauri::command]
fn set_pics_mode(state: State<'_, AppState>, mode: String) -> Result<(), String> {
    if !matches!(mode.as_str(), "default" | "jp" | "sc") {
        return Err(format!("无效的卡图模式: {mode}"));
    }
    let mut cfg = state.config.lock().map_err(|_| "配置锁异常".to_string())?;
    cfg.pics_mode = mode.clone();
    cfg.save()?;
    state.logger.info(format!("卡图覆写模式已切换为: {mode}"));
    Ok(())
}

#[tauri::command]
async fn sync_pics_overlay_cmd(
    app: AppHandle,
    state: State<'_, AppState>,
    lang: String,
    scope: String,
) -> Result<PicsSyncReport, String> {
    let cfg = snapshot_config(&state)?;
    let (official, pre) = resolve_active_snapshots(&cfg)?;
    let cancel = Arc::clone(&state.pics_cancel);
    let logger = Arc::clone(&state.logger);
    sync_pics_overlay(
        &lang,
        &scope,
        &official,
        pre.as_deref(),
        &cfg.userdata_dir(),
        &cfg.overlays_dir(),
        cancel,
        Some(&app),
        &logger,
    )
    .await
}

#[tauri::command]
fn cancel_pics_overlay_cmd(state: State<'_, AppState>) {
    state.pics_cancel.store(true, Ordering::Relaxed);
}

#[tauri::command]
fn set_custom_mirror_prefix(
    state: State<'_, AppState>,
    prefix: Option<String>,
) -> Result<(), String> {
    let mut cfg = state.config.lock().map_err(|_| "配置锁异常".to_string())?;
    cfg.custom_mirror_prefix = prefix
        .map(|s| s.trim().to_string())
        .filter(|s| !s.is_empty());
    cfg.save()?;
    state.logger.info(format!(
        "自定义更新镜像前缀已更新: {:?}",
        cfg.custom_mirror_prefix
    ));
    Ok(())
}

#[tauri::command]
async fn probe_update_mirrors_cmd(
    state: State<'_, AppState>,
) -> Result<Vec<MirrorLatency>, String> {
    let cfg = snapshot_config(&state)?;
    Ok(probe_mirrors(cfg.custom_mirror_prefix.as_deref()).await)
}

#[tauri::command]
async fn check_htmod_update_cmd(
    state: State<'_, AppState>,
) -> Result<SelfUpdateCheckResult, String> {
    let cfg = snapshot_config(&state)?;
    state.logger.info("正在检查 HTmod 本体签名更新…");
    check_htmod_updates(&cfg.versions_dir(), cfg.custom_mirror_prefix.as_deref()).await
}

#[tauri::command]
async fn apply_htmod_kernel_update_cmd(
    app: AppHandle,
    state: State<'_, AppState>,
) -> Result<String, String> {
    let cfg = snapshot_config(&state)?;
    let tracker = Arc::clone(&state.tracker);
    let logger = Arc::clone(&state.logger);
    let lock_path = cfg.sync_lock_path();
    let _guard = tracker.acquire_sync_guard(&lock_path)?;
    let ptr = apply_kernel_update(
        &cfg.versions_dir(),
        cfg.custom_mirror_prefix.as_deref(),
        Some(&app),
        &logger,
    )
    .await?;
    Ok(ptr.build_id)
}

#[tauri::command]
fn rollback_htmod_kernel_cmd(state: State<'_, AppState>) -> Result<String, String> {
    let cfg = snapshot_config(&state)?;
    let _guard = state.tracker.acquire_sync_guard(&cfg.sync_lock_path())?;
    let ptr = rollback_kernel(&cfg.versions_dir(), &state.logger)?;
    Ok(ptr.build_id)
}

#[tauri::command]
async fn download_and_open_launcher_installer_cmd(
    app: AppHandle,
    state: State<'_, AppState>,
) -> Result<String, String> {
    let cfg = snapshot_config(&state)?;
    let path = download_launcher_installer(
        &cfg.versions_dir(),
        cfg.custom_mirror_prefix.as_deref(),
        Some(&app),
    )
    .await?;
    let path_str = path.to_string_lossy().to_string();

    #[cfg(windows)]
    {
        let exe_path = std::env::current_exe()
            .map_err(|e| format!("获取当前启动器路径失败: {e}"))?;
        self_update::spawn_windows_silent_installer(
            &path,
            &exe_path,
            std::process::id(),
            Some(&app),
        )?;
        state
            .logger
            .info(format!("已触发 Windows 启动器静默升级并自动重启: {path_str}"));
        let app_exit = app.clone();
        tokio::spawn(async move {
            tokio::time::sleep(std::time::Duration::from_millis(450)).await;
            app_exit.exit(0);
        });
        return Ok(path_str);
    }

    #[cfg(not(windows))]
    {
        app.opener()
            .open_path(path_str.clone(), None::<&str>)
            .map_err(|e| format!("拉起安装程序失败: {e}"))?;
        Ok(path_str)
    }
}

#[tauri::command]
fn dismiss_onboarding(state: State<'_, AppState>) -> Result<(), String> {
    let mut cfg = state.config.lock().map_err(|_| "配置锁异常".to_string())?;
    cfg.onboarding_dismissed = true;
    cfg.save()
}

#[tauri::command]
fn launch_game(app: AppHandle, state: State<'_, AppState>, mode: String) -> Result<u32, String> {
    let cfg = snapshot_config(&state)?;
    let lm = match mode.as_str() {
        "main" => LaunchMode::Main,
        "deck" => LaunchMode::Deck {
            category: None,
            deck: None,
        },
        "replay" => LaunchMode::Replay { file: None },
        other => return Err(format!("不支持的启动模式: {other}")),
    };
    let on_exit = make_game_exit_callback(app, &mode, false, None);
    launch_game_advanced_with_exit(
        &cfg.versions_dir(),
        &cfg.resources_dir(),
        &cfg.overlays_dir(),
        &cfg.userdata_dir(),
        cfg.enable_prerelease,
        &cfg.pics_mode,
        cfg.enable_sc_official,
        &lm,
        &state.tracker,
        &state.logger,
        Some(on_exit),
    )
}

#[tauri::command]
fn detect_mycard_paths() -> Vec<String> {
    detect_mycard_dirs()
}

#[tauri::command]
fn import_mycard_data(state: State<'_, AppState>, source_dir: String) -> Result<ImportReport, String> {
    let cfg = snapshot_config(&state)?;
    let report = import_mycard_userdata(&PathBuf::from(&source_dir), &cfg.userdata_dir())?;
    if let Ok(mut guard) = state.config.lock() {
        guard.last_mycard_dir = Some(source_dir);
        let _ = guard.save();
    }
    state.logger.info(format!(
        "导入完成: 卡组 +{} (跳过 {}), 录像 +{} (跳过 {})",
        report.decks_copied, report.decks_skipped, report.replays_copied, report.replays_skipped
    ));
    Ok(report)
}

#[tauri::command]
fn sync_htmod_to_mycard_cmd(
    state: State<'_, AppState>,
    target_dir: String,
) -> Result<CompatSyncReport, String> {
    let cfg = snapshot_config(&state)?;
    let report = sync_htmod_to_mycard(&cfg.versions_dir(), &PathBuf::from(&target_dir))?;
    if let Ok(mut guard) = state.config.lock() {
        guard.last_mycard_dir = Some(target_dir);
        let _ = guard.save();
    }
    state.logger.info(format!(
        "已轻量同步 HTmod 至萌卡目录 {} (贴图 {} 个, 字体 {} 个)",
        report.target_dir, report.textures_copied, report.fonts_copied
    ));
    Ok(report)
}

#[tauri::command]
fn load_system_conf_cmd(state: State<'_, AppState>) -> Result<SystemConfValues, String> {
    let cfg = snapshot_config(&state)?;
    Ok(load_system_conf(&cfg.userdata_dir()))
}

#[tauri::command]
fn save_system_conf_cmd(state: State<'_, AppState>, values: SystemConfValues) -> Result<(), String> {
    let cfg = snapshot_config(&state)?;
    save_system_conf_patch(&cfg.userdata_dir(), &values)?;
    state.logger.info("已保序增量写入 userdata/system.conf");
    Ok(())
}

#[tauri::command]
fn reset_system_conf_defaults_cmd() -> SystemConfValues {
    htmod_recommended_defaults()
}

#[tauri::command]
async fn migrate_data_root_cmd(
    app: AppHandle,
    state: State<'_, AppState>,
    new_root: String,
) -> Result<String, String> {
    let cfg = snapshot_config(&state)?;
    let lock_path = cfg.sync_lock_path();
    let tracker = Arc::clone(&state.tracker);
    let logger = Arc::clone(&state.logger);
    let _guard = tracker.acquire_sync_guard(&lock_path)?;

    let old_root = cfg.data_root.clone();
    let new_path = PathBuf::from(new_root.trim());

    logger.info(format!(
        "开始迁移数据目录: {} -> {}",
        old_root.display(),
        new_path.display()
    ));

    let old_c = old_root.clone();
    let new_c = new_path.clone();
    let app_c = app.clone();
    let (files, bytes) = tokio::task::spawn_blocking(move || {
        migrate_data_directories(&old_c, &new_c, Some(&app_c))
    })
    .await
    .map_err(|e| format!("迁移线程异常: {e}"))??;

    {
        let mut guard = state.config.lock().map_err(|_| "配置锁异常".to_string())?;
        guard.data_root = new_path.clone();
        guard.ensure_dirs()?;
        guard.save()?;
        logger.set_logs_dir(&guard.logs_dir());
    }

    drop(_guard);
    cleanup_old_data_directories(&old_root);

    logger.info(format!(
        "数据目录迁移完成: {files} 个文件 ({bytes} 字节) -> {}",
        new_path.display()
    ));
    Ok(new_path.to_string_lossy().to_string())
}

#[tauri::command]
fn get_diagnostics_cmd(state: State<'_, AppState>) -> Result<DiagnosticsInfo, String> {
    let cfg = snapshot_config(&state)?;
    let kernel = load_current_kernel(&cfg.versions_dir());
    let resources = load_active_resources(&cfg.resources_dir());
    let err_log = read_tail_lines(&cfg.userdata_dir().join("error.log"), 200);

    Ok(DiagnosticsInfo {
        platform: current_platform().to_string(),
        launcher_version: env!("CARGO_PKG_VERSION").to_string(),
        data_root: cfg.data_root.to_string_lossy().to_string(),
        config_file: config::config_file_path().to_string_lossy().to_string(),
        versions_dir: cfg.versions_dir().to_string_lossy().to_string(),
        resources_dir: cfg.resources_dir().to_string_lossy().to_string(),
        userdata_dir: cfg.userdata_dir().to_string_lossy().to_string(),
        logs_dir: cfg.logs_dir().to_string_lossy().to_string(),
        system_conf_path: system_conf::system_conf_path(&cfg.userdata_dir())
            .to_string_lossy()
            .to_string(),
        kernel_meta: kernel.map(|k| k.meta),
        resources,
        launcher_logs: state.logger.recent(250),
        game_error_log: err_log,
    })
}

fn split_deck_rel(rel_path: &str) -> (Option<String>, Option<String>) {
    let norm = rel_path.replace('\\', "/");
    if norm.trim().is_empty() {
        return (None, None);
    }
    match norm.rsplit_once('/') {
        Some((cat, fname)) => {
            let deck = fname
                .strip_suffix(".ydk")
                .or_else(|| fname.strip_suffix(".YDK"))
                .unwrap_or(fname);
            (Some(cat.to_string()), Some(deck.to_string()))
        }
        None => {
            let deck = norm
                .strip_suffix(".ydk")
                .or_else(|| norm.strip_suffix(".YDK"))
                .unwrap_or(&norm);
            (None, Some(deck.to_string()))
        }
    }
}

#[tauri::command]
async fn mycard_restore_session_cmd(
    state: State<'_, AppState>,
) -> Result<MyCardAccountInfo, String> {
    if let Ok(guard) = state.mycard_session.lock() {
        if let Some(session) = guard.as_ref() {
            return Ok(MyCardAccountInfo {
                logged_in: true,
                username: Some(session.username.clone()),
                saved_in_keyring: true,
            });
        }
    }
    if let Some(session) = arena_restore_session().await {
        let username = session.username.clone();
        if let Ok(mut guard) = state.mycard_session.lock() {
            *guard = Some(session);
        }
        state.logger.info(format!("已从系统钥匙串恢复 MyCard 登录: {username}"));
        return Ok(MyCardAccountInfo {
            logged_in: true,
            username: Some(username),
            saved_in_keyring: true,
        });
    }
    Ok(MyCardAccountInfo {
        logged_in: false,
        username: None,
        saved_in_keyring: false,
    })
}

#[tauri::command]
async fn mycard_login_cmd(
    state: State<'_, AppState>,
    account: String,
    password: String,
) -> Result<MyCardAccountInfo, String> {
    let (session, saved) = arena_login(&account, &password).await?;
    let username = session.username.clone();
    if let Ok(mut guard) = state.mycard_session.lock() {
        *guard = Some(session);
    }
    state
        .logger
        .info(format!("MyCard 登录成功: {username} (keyring={saved})"));
    Ok(MyCardAccountInfo {
        logged_in: true,
        username: Some(username),
        saved_in_keyring: saved,
    })
}

#[tauri::command]
fn mycard_logout_cmd(state: State<'_, AppState>) {
    state.match_cancel.notify_waiters();
    state.matching_active.store(false, Ordering::SeqCst);
    if let Ok(mut guard) = state.mycard_session.lock() {
        *guard = None;
    }
    clear_session_keyring();
    state.logger.info("已退出 MyCard 登录并清除钥匙串会话");
}

#[tauri::command]
async fn mycard_get_arena_profile_cmd(
    username: String,
    limit: Option<usize>,
) -> Result<ArenaProfile, String> {
    fetch_arena_profile(&username, limit.unwrap_or(20)).await
}

#[tauri::command]
async fn get_enriched_match_history_cmd(
    state: State<'_, AppState>,
    username: String,
    limit: Option<usize>,
) -> Result<EnrichedArenaProfile, String> {
    let cfg = snapshot_config(&state)?;
    let arena = fetch_arena_profile(&username, limit.unwrap_or(0)).await?;
    let (official, pre) = resolve_active_snapshots(&cfg)
        .map(|(o, p)| (Some(o), p))
        .unwrap_or((None, None));
    let userdata = cfg.userdata_dir();
    let overlays = cfg.overlays_dir();
    let enable_sc = cfg.enable_sc_official;

    tokio::task::spawn_blocking(move || {
        build_enriched_arena_profile(
            arena,
            &userdata,
            official.as_deref(),
            pre.as_deref(),
            &overlays,
            enable_sc,
        )
    })
    .await
    .map_err(|e| format!("合并战绩线程异常: {e}"))
}

#[tauri::command]
fn save_match_override_cmd(
    state: State<'_, AppState>,
    match_key: String,
    patch: MatchOverride,
) -> Result<(), String> {
    let cfg = snapshot_config(&state)?;
    save_match_override(&cfg.userdata_dir(), &match_key, patch)
}

#[tauri::command]
async fn get_cards_preview_cmd(
    state: State<'_, AppState>,
    card_ids: Vec<u32>,
    include_images: Option<bool>,
) -> Result<Vec<CardPreviewInfo>, String> {
    let cfg = snapshot_config(&state)?;
    let (official, pre) = resolve_active_snapshots(&cfg)?;
    let overlays = cfg.overlays_dir();
    let pics_mode = cfg.pics_mode.clone();
    let enable_sc = cfg.enable_sc_official;
    let want_img = include_images.unwrap_or(true);

    tokio::task::spawn_blocking(move || {
        resolve_card_previews(
            &card_ids,
            &official,
            pre.as_deref(),
            &overlays,
            &pics_mode,
            enable_sc,
            want_img,
        )
    })
    .await
    .map_err(|e| format!("读取卡图预览线程异常: {e}"))
}

#[tauri::command]
fn export_match_deck_cmd(
    state: State<'_, AppState>,
    name: String,
    main: Vec<u32>,
    extra: Vec<u32>,
) -> Result<String, String> {
    let cfg = snapshot_config(&state)?;
    let file = export_match_deck_to_ydk(&cfg.userdata_dir(), &name, &main, &extra)?;
    state.logger.info(format!("已导出对局卡组至 userdata/deck/{file}"));
    Ok(file)
}

#[tauri::command]
async fn mycard_start_match_cmd(
    app: AppHandle,
    state: State<'_, AppState>,
    arena: String,
    deck_rel_path: String,
) -> Result<u32, String> {
    let session = state
        .mycard_session
        .lock()
        .map_err(|_| "会话锁异常".to_string())?
        .clone()
        .ok_or_else(|| "请先登录 MyCard 账号后再开始匹配。".to_string())?;

    if state
        .matching_active
        .compare_exchange(false, true, Ordering::SeqCst, Ordering::SeqCst)
        .is_err()
    {
        return Err("当前已经在匹配队列中。".to_string());
    }

    let cfg = snapshot_config(&state)?;
    let (official, pre) = match resolve_active_snapshots(&cfg) {
        Ok(pair) => pair,
        Err(e) => {
            state.matching_active.store(false, Ordering::SeqCst);
            return Err(e);
        }
    };

    if arena != "entertain" {
        let check = validate_deck_legality(
            &cfg.userdata_dir(),
            &official,
            pre.as_deref(),
            &cfg.overlays_dir(),
            cfg.enable_sc_official,
            &deck_rel_path,
            None,
        );
        match check {
            Ok(v) if !v.valid => {
                state.matching_active.store(false, Ordering::SeqCst);
                let first = v
                    .issues
                    .first()
                    .map(|i| i.message.clone())
                    .unwrap_or_else(|| "卡组不符合禁卡表规则".to_string());
                return Err(format!("竞技匹配卡组未通过校验：{first}"));
            }
            Err(e) => {
                state.matching_active.store(false, Ordering::SeqCst);
                return Err(e);
            }
            _ => {}
        }
    }

    if let Ok(mut guard) = state.config.lock() {
        guard.last_arena_deck = Some(deck_rel_path.clone());
        let _ = guard.save();
    }

    let _ = app.emit(
        "match-status",
        MatchStatusEvent {
            status: "matching".to_string(),
            message: if arena == "entertain" {
                "正在娱乐匹配队列中等待对手…".to_string()
            } else {
                "正在竞技匹配队列中等待对手…".to_string()
            },
            room: None,
        },
    );

    let cancel = Arc::clone(&state.match_cancel);
    let res = arena_start_match(&session, &arena, cancel).await;
    state.matching_active.store(false, Ordering::SeqCst);

    let room = match res {
        Ok(r) => r,
        Err(err) if err == "CANCELLED" => {
            let _ = app.emit(
                "match-status",
                MatchStatusEvent {
                    status: "cancelled".to_string(),
                    message: "已取消匹配。".to_string(),
                    room: None,
                },
            );
            return Err("已取消匹配。".to_string());
        }
        Err(err) => {
            let _ = app.emit(
                "match-status",
                MatchStatusEvent {
                    status: "error".to_string(),
                    message: err.clone(),
                    room: None,
                },
            );
            return Err(err);
        }
    };

    let (deck_category, deck) = split_deck_rel(&deck_rel_path);
    let _ = app.emit(
        "match-status",
        MatchStatusEvent {
            status: "matched".to_string(),
            message: format!("匹配成功！正在拉起决斗客户端进入 {}:{}…", room.address, room.port),
            room: Some(format!("{}:{}", room.address, room.port)),
        },
    );

    let auto_classify = cfg.auto_classify_mycard_replays;
    let userdata_for_exit = cfg.userdata_dir();
    let pre_snapshot = snapshot_root_replay_names(&userdata_for_exit);
    let match_started_sec = chrono::Utc::now().timestamp();
    let match_host = room.address.clone();
    let match_user = session.username.clone();
    let exit_logger = Arc::clone(&state.logger);
    let arena_for_exit = arena.clone();
    let app_for_exit = app.clone();
    let on_exit: Box<dyn FnOnce(u32, Option<i32>) + Send> = Box::new(move |pid, exit_code| {
        if auto_classify {
            match auto_classify_new_mycard_replays(
                &userdata_for_exit,
                &pre_snapshot,
                match_started_sec,
                &match_host,
                &match_user,
            ) {
                Ok(n) if n > 0 => {
                    exit_logger.info(format!("已自动将 {n} 个 MyCard 匹配录像归类至「MyCard匹配」"));
                }
                Err(e) => {
                    exit_logger.warn(format!("自动归类 MyCard 录像失败: {e}"));
                }
                _ => {}
            }
        }
        if let Some(win) = app_for_exit.get_webview_window("main") {
            let _ = win.unminimize();
            let _ = win.set_focus();
        }
        let _ = app_for_exit.emit(
            "game-exited",
            GameExitedEvent {
                pid,
                mode: "arena".to_string(),
                is_arena: true,
                arena: Some(arena_for_exit),
                exit_code,
            },
        );
    });
    let pid = launch_game_advanced_with_exit(
        &cfg.versions_dir(),
        &cfg.resources_dir(),
        &cfg.overlays_dir(),
        &cfg.userdata_dir(),
        cfg.enable_prerelease,
        &cfg.pics_mode,
        cfg.enable_sc_official,
        &LaunchMode::JoinServer {
            host: room.address,
            port: room.port,
            password: room.password,
            username: session.username,
            deck_category,
            deck,
            auto_watch: false,
        },
        &state.tracker,
        &state.logger,
        Some(on_exit),
    )?;
    Ok(pid)
}

#[tauri::command]
fn set_last_arena_deck_cmd(
    state: State<'_, AppState>,
    deck_rel_path: String,
) -> Result<(), String> {
    let mut cfg = state.config.lock().map_err(|_| "配置锁异常".to_string())?;
    let trimmed = deck_rel_path.trim().to_string();
    cfg.last_arena_deck = if trimmed.is_empty() {
        None
    } else {
        Some(trimmed)
    };
    cfg.save()
}

#[tauri::command]
fn mycard_cancel_match_cmd(state: State<'_, AppState>) {
    state.match_cancel.notify_waiters();
    state.matching_active.store(false, Ordering::SeqCst);
}

#[tauri::command]
fn list_local_decks_cmd(state: State<'_, AppState>) -> Result<Vec<DeckSummary>, String> {
    let cfg = snapshot_config(&state)?;
    Ok(list_local_decks(&cfg.userdata_dir()))
}

#[tauri::command]
fn validate_deck_cmd(
    state: State<'_, AppState>,
    rel_path: String,
    lflist_title: Option<String>,
) -> Result<DeckValidationResult, String> {
    let cfg = snapshot_config(&state)?;
    let (official, pre) = resolve_active_snapshots(&cfg)?;
    validate_deck_legality(
        &cfg.userdata_dir(),
        &official,
        pre.as_deref(),
        &cfg.overlays_dir(),
        cfg.enable_sc_official,
        &rel_path,
        lflist_title.as_deref(),
    )
}

#[tauri::command]
fn list_local_replays_cmd(state: State<'_, AppState>) -> Result<Vec<ReplaySummary>, String> {
    let cfg = snapshot_config(&state)?;
    Ok(list_local_replays(&cfg.userdata_dir()))
}

#[tauri::command]
async fn list_enriched_replays_cmd(
    state: State<'_, AppState>,
    my_username: Option<String>,
) -> Result<Vec<EnrichedReplaySummary>, String> {
    let cfg = snapshot_config(&state)?;
    let (official, pre) = resolve_active_snapshots(&cfg)
        .map(|(o, p)| (Some(o), p))
        .unwrap_or((None, None));
    let userdata = cfg.userdata_dir();
    let overlays = cfg.overlays_dir();
    let enable_sc = cfg.enable_sc_official;

    tokio::task::spawn_blocking(move || {
        list_enriched_replays(
            &userdata,
            official.as_deref(),
            pre.as_deref(),
            &overlays,
            enable_sc,
            my_username.as_deref(),
        )
    })
    .await
    .map_err(|e| format!("读取本地录像索引线程异常: {e}"))
}

#[tauri::command]
fn delete_local_decks_cmd(
    state: State<'_, AppState>,
    rel_paths: Vec<String>,
) -> Result<usize, String> {
    let cfg = snapshot_config(&state)?;
    let deleted = delete_local_decks(&cfg.userdata_dir(), &rel_paths)?;
    state.logger.info(format!("已删除 {deleted} 套本地卡组"));
    Ok(deleted)
}

#[tauri::command]
fn delete_local_replays_cmd(
    state: State<'_, AppState>,
    file_names: Vec<String>,
) -> Result<usize, String> {
    let cfg = snapshot_config(&state)?;
    let deleted = delete_local_replays(&cfg.userdata_dir(), &file_names)?;
    state.logger.info(format!("已删除 {deleted} 个本地录像"));
    Ok(deleted)
}

#[tauri::command]
fn list_deck_categories_cmd(state: State<'_, AppState>) -> Result<Vec<String>, String> {
    let cfg = snapshot_config(&state)?;
    Ok(list_deck_categories(&cfg.userdata_dir()))
}

#[tauri::command]
fn create_deck_category_cmd(state: State<'_, AppState>, name: String) -> Result<String, String> {
    let cfg = snapshot_config(&state)?;
    let created = create_deck_category(&cfg.userdata_dir(), &name)?;
    state.logger.info(format!("已新建卡组分类: {created}"));
    Ok(created)
}

#[tauri::command]
fn rename_deck_category_cmd(
    state: State<'_, AppState>,
    old_name: String,
    new_name: String,
) -> Result<String, String> {
    let cfg = snapshot_config(&state)?;
    let renamed = rename_deck_category(&cfg.userdata_dir(), &old_name, &new_name)?;
    state.logger.info(format!("已重命名卡组分类: {old_name} -> {renamed}"));
    Ok(renamed)
}

#[tauri::command]
fn delete_deck_category_cmd(state: State<'_, AppState>, name: String) -> Result<usize, String> {
    let cfg = snapshot_config(&state)?;
    let moved = delete_deck_category(&cfg.userdata_dir(), &name)?;
    state
        .logger
        .info(format!("已删除卡组分类 {name}（{moved} 套卡组已移回未分类）"));
    Ok(moved)
}

#[tauri::command]
fn move_decks_to_category_cmd(
    state: State<'_, AppState>,
    rel_paths: Vec<String>,
    target_category: Option<String>,
) -> Result<usize, String> {
    let cfg = snapshot_config(&state)?;
    let moved = move_decks_to_category(
        &cfg.userdata_dir(),
        &rel_paths,
        target_category.as_deref(),
    )?;
    state.logger.info(format!(
        "已移动 {moved} 套卡组至分类 {:?}",
        target_category.as_deref().unwrap_or("未分类")
    ));
    Ok(moved)
}

#[tauri::command]
fn list_replay_categories_cmd(state: State<'_, AppState>) -> Result<Vec<String>, String> {
    let cfg = snapshot_config(&state)?;
    Ok(list_replay_categories(&cfg.userdata_dir()))
}

#[tauri::command]
fn create_replay_category_cmd(state: State<'_, AppState>, name: String) -> Result<String, String> {
    let cfg = snapshot_config(&state)?;
    let created = create_replay_category(&cfg.userdata_dir(), &name)?;
    state.logger.info(format!("已新建录像分类: {created}"));
    Ok(created)
}

#[tauri::command]
fn rename_replay_category_cmd(
    state: State<'_, AppState>,
    old_name: String,
    new_name: String,
) -> Result<String, String> {
    let cfg = snapshot_config(&state)?;
    let renamed = rename_replay_category(&cfg.userdata_dir(), &old_name, &new_name)?;
    state.logger.info(format!("已重命名录像分类: {old_name} -> {renamed}"));
    Ok(renamed)
}

#[tauri::command]
fn delete_replay_category_cmd(state: State<'_, AppState>, name: String) -> Result<usize, String> {
    let cfg = snapshot_config(&state)?;
    let moved = delete_replay_category(&cfg.userdata_dir(), &name)?;
    state
        .logger
        .info(format!("已删除录像分类 {name}（{moved} 个录像已移回未分类）"));
    Ok(moved)
}

#[tauri::command]
fn move_replays_to_category_cmd(
    state: State<'_, AppState>,
    rel_paths: Vec<String>,
    target_category: Option<String>,
) -> Result<usize, String> {
    let cfg = snapshot_config(&state)?;
    let moved = move_replays_to_category(
        &cfg.userdata_dir(),
        &rel_paths,
        target_category.as_deref(),
    )?;
    state.logger.info(format!(
        "已移动 {moved} 个录像至分类 {:?}",
        target_category.as_deref().unwrap_or("未分类")
    ));
    Ok(moved)
}

#[tauri::command]
fn set_auto_classify_mycard_replays_cmd(
    state: State<'_, AppState>,
    enabled: bool,
) -> Result<(), String> {
    let mut cfg = state.config.lock().map_err(|_| "配置锁异常".to_string())?;
    cfg.auto_classify_mycard_replays = enabled;
    cfg.save()?;
    state.logger.info(format!(
        "MyCard 匹配录像自动归类已{}",
        if enabled { "开启" } else { "关闭" }
    ));
    Ok(())
}

#[tauri::command]
async fn organize_existing_mycard_replays_cmd(
    state: State<'_, AppState>,
    my_username: Option<String>,
) -> Result<usize, String> {
    let cfg = snapshot_config(&state)?;
    let userdata = cfg.userdata_dir();
    let moved = tokio::task::spawn_blocking(move || {
        organize_existing_mycard_replays(&userdata, my_username.as_deref())
    })
    .await
    .map_err(|e| format!("整理历史录像线程异常: {e}"))??;
    state.logger.info(format!("已一键归类 {moved} 个历史 MyCard 录像至「MyCard匹配」"));
    Ok(moved)
}

#[tauri::command]
#[allow(clippy::too_many_arguments)]
fn launch_server_room_cmd(
    app: AppHandle,
    state: State<'_, AppState>,
    host: String,
    port: u16,
    password: Option<String>,
    room_options: Option<SrvproRoomOptions>,
    nickname: Option<String>,
    deck_rel_path: Option<String>,
    auto_watch: Option<bool>,
    mycard_action: Option<u8>,
) -> Result<u32, String> {
    let cfg = snapshot_config(&state)?;
    let session = state
        .mycard_session
        .lock()
        .ok()
        .and_then(|g| g.clone());
    let sys_name = load_system_conf(&cfg.userdata_dir()).nickname;
    let is_mycard = is_mycard_auth_host(&host);
    let ai_bot_opt = room_options
        .as_ref()
        .and_then(|o| o.ai_bot.as_deref())
        .map(str::to_string);

    let (username, final_password) = if is_mycard && ai_bot_opt.is_some() {
        let name = nickname
            .as_deref()
            .map(str::trim)
            .filter(|s| !s.is_empty())
            .map(str::to_string)
            .or_else(|| session.as_ref().map(|s| s.username.clone()))
            .unwrap_or(sys_name);
        let pw = build_mycard_ai_password(ai_bot_opt.as_deref().unwrap_or(""));
        (name, pw)
    } else if is_mycard {
        let sess = session
            .ok_or_else(|| "连接 MyCard 服务器需要先在右上角登录 MyCard 账号。".to_string())?;
        let action = mycard_action.unwrap_or_else(|| {
            if auto_watch.unwrap_or(false) {
                3
            } else if room_options.is_some() {
                1
            } else {
                3
            }
        });
        let pw = if action == 1 || action == 2 {
            let opts_ref = room_options.as_ref();
            let mode = match opts_ref
                .map(|o| o.mode.to_ascii_uppercase())
                .as_deref()
            {
                Some("M") => 1u8,
                Some("T") => 2u8,
                _ => 0u8,
            };
            let mut rule = match opts_ref
                .and_then(|o| o.rule_ot.as_deref())
                .map(|s| s.trim().to_ascii_uppercase())
                .as_deref()
            {
                Some("TCG") => 1u8,
                Some("OT") => 2u8,
                Some("SC") => 3u8,
                _ => 0u8,
            };
            if opts_ref.map(|o| o.no_banlist).unwrap_or(false) {
                // In mycard/srvpro, options.rule == 2 forces options.lflist = -1 (无禁限).
                rule = 2u8;
            }
            let default_lp = if mode == 2 { 16000u16 } else { 8000u16 };
            let start_lp = opts_ref
                .and_then(|o| o.start_lp)
                .map(|v| v.clamp(100, 65000) as u16)
                .unwrap_or(default_lp);
            let mc_opts = MyCardCreateRoomOpts {
                mode,
                rule,
                duel_rule: 5,
                no_check_deck: opts_ref.map(|o| o.no_check_deck).unwrap_or(false),
                no_shuffle_deck: opts_ref.map(|o| o.no_shuffle_deck).unwrap_or(false),
                start_lp,
                start_hand: opts_ref.and_then(|o| o.start_hand).unwrap_or(5),
                draw_count: opts_ref.and_then(|o| o.draw_count).unwrap_or(1),
            };
            let raw_title = opts_ref
                .map(|o| o.room_name.trim())
                .filter(|s| !s.is_empty())
                .or_else(|| password.as_deref().map(str::trim).filter(|s| !s.is_empty()))
                .map(str::to_string)
                .unwrap_or_else(|| format!("{}的房间", sess.username));
            encode_mycard_room_password(&sess.secret, action, &raw_title, Some(&mc_opts))?
        } else {
            let payload = password
                .as_deref()
                .map(str::trim)
                .filter(|s| !s.is_empty())
                .or_else(|| {
                    room_options
                        .as_ref()
                        .map(|o| o.room_name.trim())
                        .filter(|s| !s.is_empty())
                })
                .ok_or_else(|| "请输入要加入的 MyCard 房间名或房间号。".to_string())?;
            encode_mycard_room_password(&sess.secret, action, payload, None)?
        };
        // MyCard srvpro resolves u16Secret strictly by client.name == account username.
        (sess.username, pw)
    } else {
        let name = nickname
            .as_deref()
            .map(str::trim)
            .filter(|s| !s.is_empty())
            .map(str::to_string)
            .or_else(|| session.as_ref().map(|s| s.username.clone()))
            .unwrap_or(sys_name);
        let pw = if let Some(opts) = room_options {
            build_srvpro_password(&opts)
        } else {
            password.unwrap_or_default()
        };
        (name, pw)
    };

    let (deck_category, deck) = deck_rel_path
        .as_deref()
        .map(split_deck_rel)
        .unwrap_or((None, None));

    let on_exit = make_game_exit_callback(app, "lobby", false, None);
    launch_game_advanced_with_exit(
        &cfg.versions_dir(),
        &cfg.resources_dir(),
        &cfg.overlays_dir(),
        &cfg.userdata_dir(),
        cfg.enable_prerelease,
        &cfg.pics_mode,
        cfg.enable_sc_official,
        &LaunchMode::JoinServer {
            host,
            port,
            password: final_password,
            username,
            deck_category,
            deck,
            auto_watch: auto_watch.unwrap_or(false),
        },
        &state.tracker,
        &state.logger,
        Some(on_exit),
    )
}

#[tauri::command]
fn get_deck_cards_cmd(
    state: State<'_, AppState>,
    rel_path: String,
) -> Result<decks_replays::DeckCardsDetail, String> {
    let cfg = snapshot_config(&state)?;
    let (official_snapshot, prerelease_snapshot) = resolve_active_snapshots(&cfg)?;
    decks_replays::get_deck_cards(
        &cfg.userdata_dir(),
        &official_snapshot,
        prerelease_snapshot.as_deref(),
        &cfg.overlays_dir(),
        cfg.enable_sc_official,
        &rel_path,
    )
}

#[allow(clippy::too_many_arguments)]
#[tauri::command]
fn launch_practice_duel_cmd(
    app: AppHandle,
    state: State<'_, AppState>,
    deck_rel: String,
    turn: u8,
    p0_hand: Vec<u32>,
    handtrap_mode: bool,
    handtraps: Vec<u32>,
    username: Option<String>,
) -> Result<u32, String> {
    let cfg = snapshot_config(&state)?;
    let listener = std::net::TcpListener::bind("127.0.0.1:0")
        .map_err(|e| format!("分配本地演牌端口失败: {e}"))?;
    let port = listener
        .local_addr()
        .map_err(|e| format!("获取本地演牌端口失败: {e}"))?
        .port();
    drop(listener);

    let (deck_category, deck) = split_deck_rel(&deck_rel);
    let p1_hand: Vec<u32> = if handtrap_mode {
        handtraps.iter().copied().filter(|&c| c > 0).take(5).collect()
    } else {
        Vec::new()
    };
    let pro_version = kernel::load_current_kernel(&cfg.versions_dir())
        .map(|k| k.meta.pro_version as u16)
        .unwrap_or(0);
    let display_name = username
        .map(|s| s.trim().to_string())
        .filter(|s| !s.is_empty())
        .unwrap_or_else(|| "Player".to_string());

    let bot_name = if handtrap_mode {
        "手坑抗压木桩".to_string()
    } else {
        "空过演牌木桩".to_string()
    };
    let bot_cfg = practice_bot::PracticeBotConfig {
        port,
        bot_name,
        handtrap_mode,
        handtraps,
        pro_version,
    };

    let on_exit = make_game_exit_callback(app, "practice", false, None);
    let pid = launch_game_advanced_with_exit(
        &cfg.versions_dir(),
        &cfg.resources_dir(),
        &cfg.overlays_dir(),
        &cfg.userdata_dir(),
        cfg.enable_prerelease,
        &cfg.pics_mode,
        cfg.enable_sc_official,
        &LaunchMode::Practice {
            port,
            turn: turn.min(2),
            p0_hand,
            p1_hand,
            username: display_name,
            deck_category,
            deck,
        },
        &state.tracker,
        &state.logger,
        Some(on_exit),
    )?;

    practice_bot::spawn_practice_bot(bot_cfg);
    Ok(pid)
}

#[tauri::command]
fn launch_deck_file_cmd(
    app: AppHandle,
    state: State<'_, AppState>,
    rel_path: Option<String>,
) -> Result<u32, String> {
    let cfg = snapshot_config(&state)?;
    let (category, deck) = rel_path
        .as_deref()
        .map(split_deck_rel)
        .unwrap_or((None, None));
    let on_exit = make_game_exit_callback(app, "deck", false, None);
    launch_game_advanced_with_exit(
        &cfg.versions_dir(),
        &cfg.resources_dir(),
        &cfg.overlays_dir(),
        &cfg.userdata_dir(),
        cfg.enable_prerelease,
        &cfg.pics_mode,
        cfg.enable_sc_official,
        &LaunchMode::Deck { category, deck },
        &state.tracker,
        &state.logger,
        Some(on_exit),
    )
}

#[tauri::command]
fn launch_replay_file_cmd(
    app: AppHandle,
    state: State<'_, AppState>,
    file_name: Option<String>,
) -> Result<u32, String> {
    let cfg = snapshot_config(&state)?;
    let on_exit = make_game_exit_callback(app, "replay", false, None);
    launch_game_advanced_with_exit(
        &cfg.versions_dir(),
        &cfg.resources_dir(),
        &cfg.overlays_dir(),
        &cfg.userdata_dir(),
        cfg.enable_prerelease,
        &cfg.pics_mode,
        cfg.enable_sc_official,
        &LaunchMode::Replay { file: file_name },
        &state.tracker,
        &state.logger,
        Some(on_exit),
    )
}

#[tauri::command]
fn save_custom_servers_cmd(
    state: State<'_, AppState>,
    servers: Vec<CustomServerEntry>,
) -> Result<(), String> {
    let mut cfg = state.config.lock().map_err(|_| "配置锁异常".to_string())?;
    cfg.custom_servers = servers;
    cfg.save()
}

#[tauri::command]
fn open_path_in_os(app: AppHandle, path: String) -> Result<(), String> {
    app.opener()
        .open_path(path, None::<&str>)
        .map_err(|e| format!("打开路径失败: {e}"))
}

#[cfg_attr(mobile, tauri::mobile_entry_point)]
pub fn run() {
    let cfg = LauncherConfig::load_or_default();
    let _ = cfg.ensure_dirs();
    let logger = Arc::new(AppLogger::new(&cfg.logs_dir()));
    logger.info(format!(
        "YGOPro-HTmod 启动器已初始化 (platform={}, data_root={})",
        current_platform(),
        cfg.data_root.display()
    ));
    sc_overlay::repair_polluted_sc_overlay_if_needed(&cfg.overlays_dir(), &logger);
    let tracker = Arc::new(ProcessTracker::default());
    let pics_cancel = Arc::new(AtomicBool::new(false));
    let match_cancel = Arc::new(Notify::new());
    let matching_active = Arc::new(AtomicBool::new(false));
    let initial_versions_dir = cfg.versions_dir();
    let setup_logger = Arc::clone(&logger);

    tauri::Builder::default()
        .plugin(tauri_plugin_dialog::init())
        .plugin(tauri_plugin_opener::init())
        .manage(AppState {
            config: Mutex::new(cfg),
            logger,
            tracker,
            pics_cancel,
            mycard_session: Mutex::new(None),
            match_cancel,
            matching_active,
        })
        .setup(move |app| {
            let builder = WebviewWindowBuilder::new(app, "main", WebviewUrl::App("index.html".into()))
                .title("YGOPro-HTmod")
                .inner_size(1120.0, 700.0)
                .min_inner_size(920.0, 580.0)
                .visible(false)
                .center();

            #[cfg(target_os = "macos")]
            let builder = builder
                .decorations(true)
                .title_bar_style(tauri::TitleBarStyle::Overlay)
                .hidden_title(true);

            #[cfg(not(target_os = "macos"))]
            let builder = builder.decorations(false);

            let window = builder.build()?;
            if let Some(monitor) = window
                .current_monitor()
                .ok()
                .flatten()
                .or_else(|| window.primary_monitor().ok().flatten())
            {
                let scale = monitor.scale_factor().max(1.0);
                let work = monitor.work_area().size;
                let work_w = work.width as f64 / scale;
                let work_h = work.height as f64 / scale;
                let target_w = 1120.0_f64.min((work_w * 0.88).max(720.0));
                let target_h = 700.0_f64.min((work_h * 0.88).max(520.0));
                let min_w = 920.0_f64.min(target_w);
                let min_h = 580.0_f64.min(target_h);
                let _ = window.set_min_size(Some(tauri::LogicalSize::new(min_w, min_h)));
                let _ = window.set_size(tauri::LogicalSize::new(target_w, target_h));
                let _ = window.center();
            }
            let _ = window.show();

            bootstrap_bundled_kernel(app.handle(), &initial_versions_dir, &setup_logger);
            Ok(())
        })
        .invoke_handler(tauri::generate_handler![
            get_app_overview,
            check_resource_updates,
            start_resource_sync,
            set_prerelease_enabled,
            set_sc_official_enabled,
            update_sc_overlay_cmd,
            set_pics_mode,
            sync_pics_overlay_cmd,
            cancel_pics_overlay_cmd,
            set_custom_mirror_prefix,
            probe_update_mirrors_cmd,
            check_htmod_update_cmd,
            apply_htmod_kernel_update_cmd,
            rollback_htmod_kernel_cmd,
            download_and_open_launcher_installer_cmd,
            mycard_restore_session_cmd,
            mycard_login_cmd,
            mycard_logout_cmd,
            mycard_get_arena_profile_cmd,
            get_enriched_match_history_cmd,
            save_match_override_cmd,
            get_cards_preview_cmd,
            export_match_deck_cmd,
            mycard_start_match_cmd,
            mycard_cancel_match_cmd,
            set_last_arena_deck_cmd,
            list_local_decks_cmd,
            validate_deck_cmd,
            list_local_replays_cmd,
            list_enriched_replays_cmd,
            delete_local_decks_cmd,
            delete_local_replays_cmd,
            list_deck_categories_cmd,
            create_deck_category_cmd,
            rename_deck_category_cmd,
            delete_deck_category_cmd,
            move_decks_to_category_cmd,
            list_replay_categories_cmd,
            create_replay_category_cmd,
            rename_replay_category_cmd,
            delete_replay_category_cmd,
            move_replays_to_category_cmd,
            set_auto_classify_mycard_replays_cmd,
            organize_existing_mycard_replays_cmd,
            launch_server_room_cmd,
            get_deck_cards_cmd,
            launch_practice_duel_cmd,
            launch_deck_file_cmd,
            launch_replay_file_cmd,
            save_custom_servers_cmd,
            dismiss_onboarding,
            launch_game,
            detect_mycard_paths,
            import_mycard_data,
            sync_htmod_to_mycard_cmd,
            load_system_conf_cmd,
            save_system_conf_cmd,
            reset_system_conf_defaults_cmd,
            migrate_data_root_cmd,
            get_diagnostics_cmd,
            open_path_in_os,
        ])
        .run(tauri::generate_context!())
        .expect("error while running YGOPro-HTmod launcher");
}
