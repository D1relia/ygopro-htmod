pub mod config;
pub mod kernel;
pub mod locks;
pub mod logger;
pub mod migration;
pub mod mycard_compat;
pub mod mycard_sync;
pub mod pics_overlay;
pub mod sc_overlay;
pub mod self_update;
pub mod system_conf;

use config::LauncherConfig;
use kernel::{bootstrap_bundled_kernel, launch_game_process, load_current_kernel, KernelVersionMeta};
use locks::ProcessTracker;
use logger::{read_tail_lines, AppLogger, LogEntry};
use migration::{cleanup_old_data_directories, migrate_data_directories};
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
use tauri::{AppHandle, Manager, State, WebviewUrl, WebviewWindowBuilder};
use tauri_plugin_opener::OpenerExt;

pub struct AppState {
    pub config: Mutex<LauncherConfig>,
    pub logger: Arc<AppLogger>,
    pub tracker: Arc<ProcessTracker>,
    pub pics_cancel: Arc<AtomicBool>,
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
    pub last_mycard_dir: Option<String>,
    pub onboarding_dismissed: bool,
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
        last_mycard_dir: cfg.last_mycard_dir.clone(),
        onboarding_dismissed: cfg.onboarding_dismissed,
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
                    if let Err(err) = update_sc_overlay(
                        &official_dir,
                        pre_dir.as_deref(),
                        &cfg.overlays_dir(),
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

#[tauri::command]
async fn update_sc_overlay_cmd(
    app: AppHandle,
    state: State<'_, AppState>,
) -> Result<ScOverlayReport, String> {
    let cfg = snapshot_config(&state)?;
    let (official, pre) = resolve_active_snapshots(&cfg)?;
    let logger = Arc::clone(&state.logger);
    update_sc_overlay(&official, pre.as_deref(), &cfg.overlays_dir(), Some(&app), &logger).await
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
    app.opener()
        .open_path(path_str.clone(), None::<&str>)
        .map_err(|e| format!("拉起安装程序失败: {e}"))?;
    Ok(path_str)
}

#[tauri::command]
fn dismiss_onboarding(state: State<'_, AppState>) -> Result<(), String> {
    let mut cfg = state.config.lock().map_err(|_| "配置锁异常".to_string())?;
    cfg.onboarding_dismissed = true;
    cfg.save()
}

#[tauri::command]
fn launch_game(state: State<'_, AppState>, mode: String) -> Result<u32, String> {
    let cfg = snapshot_config(&state)?;
    launch_game_process(
        &cfg.versions_dir(),
        &cfg.resources_dir(),
        &cfg.overlays_dir(),
        &cfg.userdata_dir(),
        cfg.enable_prerelease,
        &cfg.pics_mode,
        cfg.enable_sc_official,
        &mode,
        &state.tracker,
        &state.logger,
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
    let tracker = Arc::new(ProcessTracker::default());
    let pics_cancel = Arc::new(AtomicBool::new(false));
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
        })
        .setup(move |app| {
            let builder = WebviewWindowBuilder::new(app, "main", WebviewUrl::App("index.html".into()))
                .title("YGOPro-HTmod")
                .inner_size(940.0, 600.0)
                .min_inner_size(760.0, 500.0)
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
                let target_w = 940.0_f64.min((work_w * 0.84).max(680.0));
                let target_h = 600.0_f64.min((work_h * 0.84).max(460.0));
                let min_w = 760.0_f64.min(target_w);
                let min_h = 500.0_f64.min(target_h);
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
