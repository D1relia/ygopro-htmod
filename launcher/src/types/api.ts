export type NavPage = "play" | "settings" | "console" | "diagnostics";

export interface KernelVersionMeta {
  app: string;
  htmod_version: string;
  pro_version: number;
  pro_version_hex: string;
  platform: string;
  arch: string;
  simd: string;
  capabilities: string[];
}

export interface ActiveResourcesPointer {
  official_version: string | null;
  official_snapshot: string | null;
  prerelease_version: string | null;
  prerelease_snapshot: string | null;
  previous_official_snapshot: string | null;
  previous_prerelease_snapshot: string | null;
  updated_at: string | null;
}

export interface AppOverview {
  platform: string;
  launcher_version: string;
  data_root: string;
  enable_prerelease: boolean;
  last_mycard_dir: string | null;
  onboarding_dismissed: boolean;
  kernel_ready: boolean;
  kernel_build_id: string | null;
  kernel_meta: KernelVersionMeta | null;
  resources: ActiveResourcesPointer;
  resources_ready: boolean;
  detected_mycard_dirs: string[];
  running_game_count: number;
  is_syncing: boolean;
}

export interface UpdateCheckResult {
  official_local: string | null;
  official_remote: string;
  official_needs_update: boolean;
  prerelease_local: string | null;
  prerelease_remote: string | null;
  prerelease_needs_update: boolean;
}

export interface SyncProgressEvent {
  stage: string;
  message: string;
  current: number;
  total: number;
  bytes_downloaded: number;
  bytes_total: number;
  speed_bps: number;
  mirror: string;
}

export interface MigrationProgressEvent {
  stage: string;
  message: string;
  current: number;
  total: number;
  bytes_copied: number;
  bytes_total: number;
}

export interface ImportReport {
  source_dir: string;
  decks_copied: number;
  decks_skipped: number;
  replays_copied: number;
  replays_skipped: number;
}

export interface CompatSyncReport {
  target_dir: string;
  kernel_updated: boolean;
  textures_copied: number;
  fonts_copied: number;
  macos_resigned: boolean;
}

export interface SystemConfValues {
  modern_ui: boolean;
  resolution_preset: number;
  antialias: number;
  use_d3d: boolean;
  quick_animation: number;
  draw_field_spell: number;
  field_spell_alpha: number;
  enable_pendulum_scale: number;
  enable_sound: boolean;
  sound_volume: number;
  enable_music: boolean;
  music_volume: number;
  music_mode: number;
  control_mode: number;
  automonsterpos: number;
  autospellpos: number;
  autochain: number;
  waitchain: number;
  showchain: number;
  auto_save_replay: number;
  swap_yes_no_button: boolean;
  confirm_card_select: boolean;
  ask_mset: number;
  prefer_expansion_script: number;
  nickname: string;
  hide_player_name: number;
  locale: string;
}

export interface LogEntry {
  timestamp: string;
  level: string;
  message: string;
}

export interface DiagnosticsInfo {
  platform: string;
  launcher_version: string;
  data_root: string;
  config_file: string;
  versions_dir: string;
  resources_dir: string;
  userdata_dir: string;
  logs_dir: string;
  system_conf_path: string;
  kernel_meta: KernelVersionMeta | null;
  resources: ActiveResourcesPointer;
  launcher_logs: LogEntry[];
  game_error_log: string;
}
