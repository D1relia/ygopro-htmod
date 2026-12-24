import { useEffect, useState } from "react";
import {
  Play,
  Swords,
  Globe,
  Layers,
  LogIn,
  LogOut,
  User,
  FolderSync,
} from "lucide-react";
import { api, formatBytes } from "../api/tauri";
import { MyCardLoginModal } from "../components/MyCardLoginModal";
import { ArenaTab } from "../components/ArenaTab";
import { LobbyTab } from "../components/LobbyTab";
import { DecksReplaysTab } from "../components/DecksReplaysTab";
import type {
  AppOverview,
  MyCardAccountInfo,
  NavPage,
  SyncProgressEvent,
} from "../types/api";

interface PlayPageProps {
  overview: AppOverview;
  syncProgress: SyncProgressEvent | null;
  syncing: boolean;
  onRefresh: () => Promise<void>;
  onNavigate: (page: NavPage) => void;
}

type PlaySubTab = "arena" | "lobby" | "decks";

export function PlayPage({
  overview,
  syncProgress,
  syncing,
  onRefresh,
  onNavigate,
}: PlayPageProps) {
  const [subTab, setSubTab] = useState<PlaySubTab>("arena");
  const [account, setAccount] = useState<MyCardAccountInfo>({
    logged_in: false,
    username: null,
    saved_in_keyring: false,
  });
  const [showLogin, setShowLogin] = useState(false);
  const [launchingMain, setLaunchingMain] = useState(false);

  useEffect(() => {
    api.mycardRestoreSession().then(setAccount).catch(() => {});
  }, []);

  const canLaunch = overview.kernel_ready && overview.resources_ready;

  const handleLaunchMain = async () => {
    setLaunchingMain(true);
    try {
      await api.launchGame("main");
      await onRefresh();
    } catch {
      // ignore error
    } finally {
      setLaunchingMain(false);
    }
  };

  const handleLogout = async () => {
    await api.mycardLogout();
    setAccount({ logged_in: false, username: null, saved_in_keyring: false });
  };

  const progressPct = (() => {
    if (!syncProgress) return 0;
    if (syncProgress.stage === "done") return 100;
    if (syncProgress.bytes_total > 0) {
      return Math.min(100, Math.round((syncProgress.bytes_downloaded / syncProgress.bytes_total) * 100));
    }
    if (syncProgress.total > 0) {
      return Math.min(100, Math.round((syncProgress.current / syncProgress.total) * 100));
    }
    return 0;
  })();

  return (
    <div className="page">
      <div className="page-header">
        <div className="row-gap">
          <h1 className="page-title">决斗主页</h1>
          <div className="row-gap" style={{ gap: 6 }}>
            <span className={`badge ${overview.resources_ready ? "badge--emerald" : "badge--crimson"}`}>
              正式 {overview.resources.official_version ?? "待同步"}
            </span>
            {overview.enable_prerelease && (
              <span
                className={`badge ${
                  overview.resources.prerelease_snapshot ? "badge--emerald" : "badge--crimson"
                }`}
              >
                先行 {overview.resources.prerelease_version ?? "待同步"}
              </span>
            )}
            {overview.enable_sc_official && (
              <span className={`badge ${overview.sc_overlay_ready ? "badge--cyan" : "badge--crimson"}`}>
                简中官译
              </span>
            )}
            {overview.pics_mode !== "default" && (
              <span className="badge badge--cyan">
                {overview.pics_mode === "jp" ? "OCG卡图" : "简中卡图"}
              </span>
            )}
          </div>
        </div>

        <div className="row-gap">
          {account.logged_in ? (
            <div className="row-gap" style={{ gap: 6 }}>
              <span className="badge badge--cyan" style={{ padding: "5px 10px" }}>
                <User size={12} />
                {account.username}
              </span>
              <button
                className="btn"
                style={{ padding: "5px 10px", fontSize: 12 }}
                onClick={handleLogout}
              >
                <LogOut size={13} />
                退出
              </button>
            </div>
          ) : (
            <button
              className="btn"
              style={{ padding: "5px 11px", fontSize: 12 }}
              onClick={() => setShowLogin(true)}
            >
              <LogIn size={13} />
              登录 MyCard
            </button>
          )}
          <button
            className="btn btn--primary"
            style={{ padding: "6px 13px", fontSize: 12.5 }}
            disabled={!canLaunch || launchingMain}
            onClick={handleLaunchMain}
          >
            <Play size={13} fill="currentColor" />
            {launchingMain ? "启动中…" : "启动客户端"}
          </button>
        </div>
      </div>

      {!canLaunch && (
        <div className="banner banner--info row-between">
          <span>内核或 MyCard 游戏资源尚未就绪，请先前往控制台完成初始化。</span>
          <button className="btn btn--primary" onClick={() => onNavigate("console")}>
            <FolderSync size={13} />
            前往控制台
          </button>
        </div>
      )}

      {(syncing || (syncProgress && syncProgress.stage !== "done")) && syncProgress && (
        <div className="progress-box" style={{ marginTop: 0 }}>
          <div className="row-between" style={{ fontSize: 12 }}>
            <span>{syncProgress.message}</span>
            <span style={{ color: "var(--cyan-soft)" }}>
              {syncProgress.bytes_total > 0
                ? `${formatBytes(syncProgress.bytes_downloaded)} / ${formatBytes(
                    syncProgress.bytes_total
                  )}`
                : syncProgress.total > 0
                ? `${syncProgress.current} / ${syncProgress.total}`
                : ""}
            </span>
          </div>
          <div className="progress-track">
            <div className="progress-bar" style={{ width: `${progressPct}%` }} />
          </div>
        </div>
      )}

      <div className="subtabs-bar">
        <button
          className={`subtab-btn ${subTab === "arena" ? "subtab-btn--active" : ""}`}
          onClick={() => setSubTab("arena")}
        >
          <Swords size={14} />
          竞技匹配
        </button>
        <button
          className={`subtab-btn ${subTab === "lobby" ? "subtab-btn--active" : ""}`}
          onClick={() => setSubTab("lobby")}
        >
          <Globe size={14} />
          社区大厅
        </button>
        <button
          className={`subtab-btn ${subTab === "decks" ? "subtab-btn--active" : ""}`}
          onClick={() => setSubTab("decks")}
        >
          <Layers size={14} />
          卡组与录像
        </button>
      </div>

      {subTab === "arena" ? (
        <ArenaTab
          overview={overview}
          account={account}
          onOpenLogin={() => setShowLogin(true)}
          onRefreshOverview={onRefresh}
        />
      ) : subTab === "lobby" ? (
        <LobbyTab overview={overview} onRefreshOverview={onRefresh} />
      ) : (
        <DecksReplaysTab overview={overview} onRefreshOverview={onRefresh} />
      )}

      {showLogin && (
        <MyCardLoginModal
          onClose={() => setShowLogin(false)}
          onSuccess={(info) => {
            setAccount(info);
            setShowLogin(false);
          }}
        />
      )}
    </div>
  );
}
