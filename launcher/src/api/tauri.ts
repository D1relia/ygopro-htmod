import { invoke } from "@tauri-apps/api/core";
import { listen, type UnlistenFn } from "@tauri-apps/api/event";
import type {
  ActiveResourcesPointer,
  AppOverview,
  CompatSyncReport,
  DiagnosticsInfo,
  ImportReport,
  MigrationProgressEvent,
  MirrorLatency,
  OverlayProgressEvent,
  PicsSyncReport,
  ScOverlayReport,
  SelfUpdateCheckResult,
  SelfUpdateProgressEvent,
  SyncProgressEvent,
  SystemConfValues,
  UpdateCheckResult,
} from "../types/api";

export const api = {
  getAppOverview: () => invoke<AppOverview>("get_app_overview"),
  checkResourceUpdates: () => invoke<UpdateCheckResult>("check_resource_updates"),
  startResourceSync: (seedMycardDir?: string, alsoImportUserdata?: boolean) =>
    invoke<ActiveResourcesPointer>("start_resource_sync", {
      seedMycardDir: seedMycardDir || null,
      alsoImportUserdata: Boolean(alsoImportUserdata),
    }),
  setPrereleaseEnabled: (enabled: boolean) =>
    invoke<void>("set_prerelease_enabled", { enabled }),
  setScOfficialEnabled: (enabled: boolean) =>
    invoke<void>("set_sc_official_enabled", { enabled }),
  updateScOverlay: () => invoke<ScOverlayReport>("update_sc_overlay_cmd"),
  setPicsMode: (mode: "default" | "jp" | "sc") =>
    invoke<void>("set_pics_mode", { mode }),
  syncPicsOverlay: (lang: "jp" | "sc", scope: "decks" | "all") =>
    invoke<PicsSyncReport>("sync_pics_overlay_cmd", { lang, scope }),
  cancelPicsOverlay: () => invoke<void>("cancel_pics_overlay_cmd"),
  setCustomMirrorPrefix: (prefix: string | null) =>
    invoke<void>("set_custom_mirror_prefix", { prefix }),
  probeUpdateMirrors: () => invoke<MirrorLatency[]>("probe_update_mirrors_cmd"),
  checkHtmodUpdate: () => invoke<SelfUpdateCheckResult>("check_htmod_update_cmd"),
  applyHtmodKernelUpdate: () => invoke<string>("apply_htmod_kernel_update_cmd"),
  rollbackHtmodKernel: () => invoke<string>("rollback_htmod_kernel_cmd"),
  downloadAndOpenLauncherInstaller: () =>
    invoke<string>("download_and_open_launcher_installer_cmd"),
  dismissOnboarding: () => invoke<void>("dismiss_onboarding"),
  launchGame: (mode: "main" | "deck" | "replay") =>
    invoke<number>("launch_game", { mode }),
  detectMycardPaths: () => invoke<string[]>("detect_mycard_paths"),
  importMycardData: (sourceDir: string) =>
    invoke<ImportReport>("import_mycard_data", { sourceDir }),
  syncHtmodToMycard: (targetDir: string) =>
    invoke<CompatSyncReport>("sync_htmod_to_mycard_cmd", { targetDir }),
  loadSystemConf: () => invoke<SystemConfValues>("load_system_conf_cmd"),
  saveSystemConf: (values: SystemConfValues) =>
    invoke<void>("save_system_conf_cmd", { values }),
  resetSystemConfDefaults: () =>
    invoke<SystemConfValues>("reset_system_conf_defaults_cmd"),
  migrateDataRoot: (newRoot: string) =>
    invoke<string>("migrate_data_root_cmd", { newRoot }),
  getDiagnostics: () => invoke<DiagnosticsInfo>("get_diagnostics_cmd"),
  openPath: (path: string) => invoke<void>("open_path_in_os", { path }),

  onSyncProgress: (handler: (evt: SyncProgressEvent) => void): Promise<UnlistenFn> =>
    listen<SyncProgressEvent>("sync-progress", (e) => handler(e.payload)),
  onMigrationProgress: (
    handler: (evt: MigrationProgressEvent) => void
  ): Promise<UnlistenFn> =>
    listen<MigrationProgressEvent>("migration-progress", (e) => handler(e.payload)),
  onOverlayProgress: (
    handler: (evt: OverlayProgressEvent) => void
  ): Promise<UnlistenFn> =>
    listen<OverlayProgressEvent>("overlay-progress", (e) => handler(e.payload)),
  onSelfUpdateProgress: (
    handler: (evt: SelfUpdateProgressEvent) => void
  ): Promise<UnlistenFn> =>
    listen<SelfUpdateProgressEvent>("self-update-progress", (e) => handler(e.payload)),
};

export function formatBytes(bytes: number): string {
  if (!Number.isFinite(bytes) || bytes <= 0) return "0 B";
  const units = ["B", "KB", "MB", "GB"];
  let idx = 0;
  let value = bytes;
  while (value >= 1024 && idx < units.length - 1) {
    value /= 1024;
    idx += 1;
  }
  return `${value.toFixed(idx === 0 ? 0 : 1)} ${units[idx]}`;
}
