import { invoke } from "@tauri-apps/api/core";
import { listen, type UnlistenFn } from "@tauri-apps/api/event";
import type {
  ActiveResourcesPointer,
  AppOverview,
  ArenaProfile,
  CardPreviewInfo,
  CompatSyncReport,
  CustomServerEntry,
  DeckCardsDetail,
  DeckSummary,
  DeckValidationResult,
  DiagnosticsInfo,
  EnrichedArenaProfile,
  EnrichedReplaySummary,
  GameExitedEvent,
  ImportReport,
  MatchOverridePatch,
  MatchStatusEvent,
  MigrationProgressEvent,
  MirrorLatency,
  MyCardAccountInfo,
  OverlayProgressEvent,
  PicsSyncReport,
  ReplaySummary,
  ScOverlayReport,
  SelfUpdateCheckResult,
  SelfUpdateProgressEvent,
  SrvproRoomOptions,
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

  // Phase 3: MyCard Arena, Lobby, Decks & Replays
  mycardRestoreSession: () => invoke<MyCardAccountInfo>("mycard_restore_session_cmd"),
  mycardLogin: (account: string, password: string) =>
    invoke<MyCardAccountInfo>("mycard_login_cmd", { account, password }),
  mycardLogout: () => invoke<void>("mycard_logout_cmd"),
  mycardGetArenaProfile: (username: string, limit = 20) =>
    invoke<ArenaProfile>("mycard_get_arena_profile_cmd", { username, limit }),
  getEnrichedMatchHistory: (username: string, limit = 0) =>
    invoke<EnrichedArenaProfile>("get_enriched_match_history_cmd", { username, limit }),
  saveMatchOverride: (matchKey: string, patch: MatchOverridePatch) =>
    invoke<void>("save_match_override_cmd", { matchKey, patch }),
  getCardsPreview: (cardIds: number[], includeImages = true) =>
    invoke<CardPreviewInfo[]>("get_cards_preview_cmd", { cardIds, includeImages }),
  exportMatchDeck: (name: string, main: number[], extra: number[]) =>
    invoke<string>("export_match_deck_cmd", { name, main, extra }),
  mycardStartMatch: (arena: "athletic" | "entertain", deckRelPath: string) =>
    invoke<number>("mycard_start_match_cmd", { arena, deckRelPath }),
  mycardCancelMatch: () => invoke<void>("mycard_cancel_match_cmd"),
  setLastArenaDeck: (deckRelPath: string) =>
    invoke<void>("set_last_arena_deck_cmd", { deckRelPath }),
  listLocalDecks: () => invoke<DeckSummary[]>("list_local_decks_cmd"),
  validateDeck: (relPath: string, lflistTitle?: string) =>
    invoke<DeckValidationResult>("validate_deck_cmd", {
      relPath,
      lflistTitle: lflistTitle || null,
    }),
  listLocalReplays: () => invoke<ReplaySummary[]>("list_local_replays_cmd"),
  listEnrichedReplays: (myUsername?: string | null) =>
    invoke<EnrichedReplaySummary[]>("list_enriched_replays_cmd", {
      myUsername: myUsername ?? null,
    }),
  deleteLocalDecks: (relPaths: string[]) =>
    invoke<number>("delete_local_decks_cmd", { relPaths }),
  deleteLocalReplays: (fileNames: string[]) =>
    invoke<number>("delete_local_replays_cmd", { fileNames }),
  listDeckCategories: () => invoke<string[]>("list_deck_categories_cmd"),
  createDeckCategory: (name: string) =>
    invoke<string>("create_deck_category_cmd", { name }),
  renameDeckCategory: (oldName: string, newName: string) =>
    invoke<string>("rename_deck_category_cmd", { oldName, newName }),
  deleteDeckCategory: (name: string) =>
    invoke<number>("delete_deck_category_cmd", { name }),
  moveDecksToCategory: (relPaths: string[], targetCategory?: string | null) =>
    invoke<number>("move_decks_to_category_cmd", {
      relPaths,
      targetCategory: targetCategory || null,
    }),
  listReplayCategories: () => invoke<string[]>("list_replay_categories_cmd"),
  createReplayCategory: (name: string) =>
    invoke<string>("create_replay_category_cmd", { name }),
  renameReplayCategory: (oldName: string, newName: string) =>
    invoke<string>("rename_replay_category_cmd", { oldName, newName }),
  deleteReplayCategory: (name: string) =>
    invoke<number>("delete_replay_category_cmd", { name }),
  moveReplaysToCategory: (relPaths: string[], targetCategory?: string | null) =>
    invoke<number>("move_replays_to_category_cmd", {
      relPaths,
      targetCategory: targetCategory || null,
    }),
  setAutoClassifyMycardReplays: (enabled: boolean) =>
    invoke<void>("set_auto_classify_mycard_replays_cmd", { enabled }),
  organizeExistingMycardReplays: (myUsername?: string | null) =>
    invoke<number>("organize_existing_mycard_replays_cmd", {
      myUsername: myUsername ?? null,
    }),
  launchServerRoom: (params: {
    host: string;
    port: number;
    password?: string;
    roomOptions?: SrvproRoomOptions;
    nickname?: string;
    deckRelPath?: string;
    autoWatch?: boolean;
    mycardAction?: 1 | 2 | 3 | 5;
  }) =>
    invoke<number>("launch_server_room_cmd", {
      host: params.host,
      port: params.port,
      password: params.password ?? null,
      roomOptions: params.roomOptions ?? null,
      nickname: params.nickname ?? null,
      deckRelPath: params.deckRelPath ?? null,
      autoWatch: params.autoWatch ?? false,
      mycardAction: params.mycardAction ?? null,
    }),
  launchDeckFile: (relPath?: string) =>
    invoke<number>("launch_deck_file_cmd", { relPath: relPath || null }),
  getDeckCards: (relPath: string) =>
    invoke<DeckCardsDetail>("get_deck_cards_cmd", { relPath }),
  launchPracticeDuel: (params: {
    deckRel: string;
    turn: 0 | 1 | 2;
    p0Hand: number[];
    handtrapMode: boolean;
    handtraps: number[];
    username?: string;
  }) =>
    invoke<number>("launch_practice_duel_cmd", {
      deckRel: params.deckRel,
      turn: params.turn,
      p0Hand: params.p0Hand,
      handtrapMode: params.handtrapMode,
      handtraps: params.handtraps,
      username: params.username ?? null,
    }),
  launchReplayFile: (fileName?: string) =>
    invoke<number>("launch_replay_file_cmd", { fileName: fileName || null }),
  saveCustomServers: (servers: CustomServerEntry[]) =>
    invoke<void>("save_custom_servers_cmd", { servers }),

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
  onMatchStatus: (handler: (evt: MatchStatusEvent) => void): Promise<UnlistenFn> =>
    listen<MatchStatusEvent>("match-status", (e) => handler(e.payload)),
  onGameExited: (handler: (evt: GameExitedEvent) => void): Promise<UnlistenFn> =>
    listen<GameExitedEvent>("game-exited", (e) => handler(e.payload)),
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
