import { invoke } from "@tauri-apps/api/core";
import { listen, type UnlistenFn } from "@tauri-apps/api/event";
import type {
  ActiveResourcesPointer,
  AppOverview,
  CompatSyncReport,
  DiagnosticsInfo,
  ImportReport,
  MigrationProgressEvent,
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
