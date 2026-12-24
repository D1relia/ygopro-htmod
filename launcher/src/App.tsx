import { useCallback, useEffect, useState } from "react";
import { api } from "./api/tauri";
import { TitleBar } from "./components/TitleBar";
import { Sidebar } from "./components/Sidebar";
import { HomePage } from "./pages/HomePage";
import { CompatPage } from "./pages/CompatPage";
import { SettingsPage } from "./pages/SettingsPage";
import { DiagnosticsPage } from "./pages/DiagnosticsPage";
import type { AppOverview, NavPage, SyncProgressEvent } from "./types/api";

export function App() {
  const [page, setPage] = useState<NavPage>("home");
  const [overview, setOverview] = useState<AppOverview | null>(null);
  const [syncing, setSyncing] = useState(false);
  const [syncProgress, setSyncProgress] = useState<SyncProgressEvent | null>(null);

  const refresh = useCallback(async () => {
    try {
      const data = await api.getAppOverview();
      setOverview(data);
    } catch {
      // keep existing state on transient error
    }
  }, []);

  useEffect(() => {
    refresh();
    const timer = window.setInterval(() => {
      refresh();
    }, 3500);
    return () => window.clearInterval(timer);
  }, [refresh]);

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

  const handleStartSync = async (seedDir?: string, alsoImportUserdata?: boolean) => {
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
      setSyncing(false);
    }
  };

  return (
    <div className="app-shell">
      <TitleBar
        platform={overview?.platform ?? "windows"}
        launcherVersion={overview?.launcher_version ?? "0.1.0"}
        htmodVersion={overview?.kernel_meta?.htmod_version}
      />

      <div className="app-body">
        <Sidebar active={page} onSelect={setPage} overview={overview} />

        <main className="main-content">
          {!overview ? (
            <div className="page">
              <p className="page-subtitle">正在初始化启动器状态…</p>
            </div>
          ) : page === "home" ? (
            <HomePage
              overview={overview}
              syncProgress={syncProgress}
              syncing={syncing}
              onStartSync={handleStartSync}
              onRefresh={refresh}
              onNavigate={setPage}
            />
          ) : page === "compat" ? (
            <CompatPage overview={overview} onRefresh={refresh} />
          ) : page === "settings" ? (
            <SettingsPage overview={overview} onRefresh={refresh} />
          ) : (
            <DiagnosticsPage />
          )}
        </main>
      </div>
    </div>
  );
}

export default App;
