import { useCallback, useEffect, useRef, useState } from "react";
import { api } from "./api/tauri";
import { TitleBar } from "./components/TitleBar";
import { Sidebar } from "./components/Sidebar";
import { PlayPage } from "./pages/PlayPage";
import { ConsolePage } from "./pages/ConsolePage";
import { SettingsPage } from "./pages/SettingsPage";
import { DiagnosticsPage } from "./pages/DiagnosticsPage";
import type {
  AppOverview,
  NavPage,
  SelfUpdateCheckResult,
  SyncProgressEvent,
} from "./types/api";

export function App() {
  const [page, setPage] = useState<NavPage>("console");
  const [overview, setOverview] = useState<AppOverview | null>(null);
  const [syncing, setSyncing] = useState(false);
  const [syncProgress, setSyncProgress] = useState<SyncProgressEvent | null>(null);
  const [selfUpdateInfo, setSelfUpdateInfo] = useState<SelfUpdateCheckResult | null>(null);

  const initializedRouteRef = useRef(false);
  const autoCheckDoneRef = useRef(false);
  const htmodCheckDoneRef = useRef(false);
  const syncingRef = useRef(false);

  const refresh = useCallback(async (): Promise<AppOverview | null> => {
    try {
      const data = await api.getAppOverview();
      setOverview(data);
      return data;
    } catch {
      return null;
    }
  }, []);

  const handleStartSync = useCallback(
    async (seedDir?: string, alsoImportUserdata?: boolean) => {
      if (syncingRef.current) return;
      syncingRef.current = true;
      setSyncing(true);
      setSyncProgress({
        stage: "init",
        message: "正在连接 MyCard 官方资源接口…",
        current: 0,
        total: 0,
        bytes_downloaded: 0,
        bytes_total: 0,
        speed_bps: 0,
        mirror: "sapi.moecube.com",
      });
      try {
        await api.startResourceSync(seedDir, alsoImportUserdata);
        await refresh();
      } catch (err) {
        setSyncProgress({
          stage: "error",
          message: `同步失败：${String(err)}`,
          current: 0,
          total: 0,
          bytes_downloaded: 0,
          bytes_total: 0,
          speed_bps: 0,
          mirror: "",
        });
      } finally {
        syncingRef.current = false;
        setSyncing(false);
      }
    },
    [refresh]
  );

  const handleTogglePrerelease = useCallback(async () => {
    if (!overview) return;
    const next = !overview.enable_prerelease;
    await api.setPrereleaseEnabled(next);
    const updated = await refresh();
    if (next && updated && updated.resources_ready && !updated.resources.prerelease_snapshot) {
      const seedDir =
        updated.last_mycard_dir || updated.detected_mycard_dirs[0] || undefined;
      void handleStartSync(seedDir, false);
    }
  }, [overview, refresh, handleStartSync]);

  useEffect(() => {
    refresh().then((data) => {
      if (!data) return;
      if (!initializedRouteRef.current) {
        initializedRouteRef.current = true;
        setPage(data.resources_ready ? "play" : "console");
      }
      if (
        !autoCheckDoneRef.current &&
        data.resources_ready &&
        !data.is_syncing &&
        data.running_game_count === 0
      ) {
        autoCheckDoneRef.current = true;
        api
          .checkResourceUpdates()
          .then((res) => {
            if (res.official_needs_update || res.prerelease_needs_update) {
              const seedDir =
                data.last_mycard_dir || data.detected_mycard_dirs[0] || undefined;
              void handleStartSync(seedDir, false);
            }
          })
          .catch(() => {});
      }
      if (!htmodCheckDoneRef.current) {
        htmodCheckDoneRef.current = true;
        api
          .checkHtmodUpdate()
          .then((res) => setSelfUpdateInfo(res))
          .catch(() => {});
      }
    });
    const timer = window.setInterval(() => {
      void refresh();
    }, 3500);
    return () => window.clearInterval(timer);
  }, [refresh, handleStartSync]);

  useEffect(() => {
    let unlisten: (() => void) | undefined;
    api
      .onSyncProgress((evt) => {
        setSyncProgress(evt);
      })
      .then((fn) => {
        unlisten = fn;
      })
      .catch(() => {});
    return () => {
      unlisten?.();
    };
  }, []);

  const handleSelectArenaDeck = useCallback((deckRelPath: string) => {
    setOverview((prev) =>
      prev ? { ...prev, last_arena_deck: deckRelPath.trim() || null } : prev
    );
    api.setLastArenaDeck(deckRelPath).catch(() => {});
  }, []);

  const hasHtmodUpdate = Boolean(
    selfUpdateInfo &&
      (selfUpdateInfo.kernel_update_available ||
        selfUpdateInfo.assets_update_available ||
        selfUpdateInfo.launcher_update_available)
  );

  return (
    <div className="app-shell">
      <TitleBar
        platform={overview?.platform ?? "windows"}
        launcherVersion={overview?.launcher_version ?? "0.2.4"}
        htmodVersion={overview?.kernel_meta?.htmod_version}
      />

      <div className="app-body">
        <Sidebar
          active={page}
          onSelect={setPage}
          overview={overview}
          hasUpdate={hasHtmodUpdate}
        />

        <main className={`main-content ${page === "play" ? "main-content--fit" : ""}`}>
          {!overview ? (
            <div className="page">
              <p className="page-subtitle">正在初始化启动器状态…</p>
            </div>
          ) : (
            <>
              <div style={{ display: page === "play" ? "contents" : "none" }}>
                <PlayPage
                  overview={overview}
                  syncProgress={syncProgress}
                  syncing={syncing}
                  onRefresh={async () => {
                    await refresh();
                  }}
                  onNavigate={setPage}
                  onSelectArenaDeck={handleSelectArenaDeck}
                />
              </div>
              {page === "settings" ? (
                <SettingsPage
                  overview={overview}
                  onRefresh={async () => {
                    await refresh();
                  }}
                />
              ) : page === "console" ? (
                <ConsolePage
                  overview={overview}
                  syncProgress={syncProgress}
                  syncing={syncing}
                  initialSelfUpdateInfo={selfUpdateInfo}
                  onSelfUpdateInfoChange={setSelfUpdateInfo}
                  onStartSync={handleStartSync}
                  onTogglePrerelease={handleTogglePrerelease}
                  onRefresh={async () => {
                    await refresh();
                  }}
                  onNavigate={setPage}
                />
              ) : page === "diagnostics" ? (
                <DiagnosticsPage />
              ) : null}
            </>
          )}
        </main>
      </div>
    </div>
  );
}

export default App;
