import { useCallback, useEffect, useState } from "react";
import {
  Play,
  Swords,
  Globe,
  Layers,
  LogIn,
  LogOut,
  User,
  FolderSync,
  RefreshCw,
} from "lucide-react";
import { api, formatBytes } from "../api/tauri";
import { MyCardLoginModal } from "../components/MyCardLoginModal";
import { ArenaTab } from "../components/ArenaTab";
import { LobbyTab } from "../components/LobbyTab";
import { DecksReplaysTab } from "../components/DecksReplaysTab";
import type {
  AppOverview,
  EnrichedArenaProfile,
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
  const [accountProfile, setAccountProfile] = useState<EnrichedArenaProfile | null>(null);
  const [loadingProfile, setLoadingProfile] = useState(false);
  const [avatarFailed, setAvatarFailed] = useState(false);
  const [showLogin, setShowLogin] = useState(false);
  const [launchingMain, setLaunchingMain] = useState(false);

  useEffect(() => {
    api.mycardRestoreSession().then(setAccount).catch(() => {});
  }, []);

  const refreshAccountProfile = useCallback(async (username?: string | null) => {
    const target = username?.trim();
    if (!target) {
      setAccountProfile(null);
      return;
    }
    setLoadingProfile(true);
    try {
      const p = await api.getEnrichedMatchHistory(target, 100);
      setAccountProfile(p);
    } catch {
      // keep previous profile on transient network error
    } finally {
      setLoadingProfile(false);
    }
  }, []);

  useEffect(() => {
    setAvatarFailed(false);
    if (account.logged_in && account.username) {
      void refreshAccountProfile(account.username);
    } else {
      setAccountProfile(null);
    }
  }, [account.logged_in, account.username, refreshAccountProfile]);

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
    setAccountProfile(null);
  };

  const avatarUrl = account.username
    ? `https://sapi.moecube.com:444/avatar/avatar/${encodeURIComponent(account.username)}/100/ygomobile.png`
    : "";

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
    <div className={`page page--wide ${subTab === "arena" ? "play-page--fit" : ""}`}>
      <div className="play-top-grid">
        <div className="play-top-left">
          <div className="play-title-row">
            <h1 className="page-title">决斗</h1>
            <button
              className="btn btn--primary"
              style={{ padding: "6px 14px", fontSize: 12.5 }}
              disabled={!canLaunch || launchingMain}
              onClick={handleLaunchMain}
            >
              <Play size={13} fill="currentColor" />
              {launchingMain ? "启动中…" : "启动客户端"}
            </button>
          </div>

          <div className="subtabs-bar subtabs-bar--full">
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
        </div>

        <aside className="mc-profile-card">
          {account.logged_in && account.username ? (
            <>
              <div className="mc-profile-head">
                <div className="mc-profile-user">
                  {!avatarFailed ? (
                    <img
                      className="mc-avatar"
                      src={avatarUrl}
                      alt={account.username}
                      onError={() => setAvatarFailed(true)}
                    />
                  ) : (
                    <div className="mc-avatar mc-avatar--fallback">
                      {account.username.slice(0, 1).toUpperCase()}
                    </div>
                  )}
                  <div className="mc-profile-name" title={account.username}>
                    {account.username}
                  </div>
                </div>
                <div className="mc-profile-actions">
                  <button
                    className="btn btn--xs"
                    disabled={loadingProfile}
                    onClick={() => void refreshAccountProfile(account.username)}
                    title="刷新战绩"
                  >
                    <RefreshCw size={12} />
                    刷新
                  </button>
                  <button
                    className="btn btn--xs"
                    onClick={handleLogout}
                    title="退出登录"
                  >
                    <LogOut size={12} />
                    退出
                  </button>
                </div>
              </div>

              <div className="mc-profile-metrics">
                <div className="mc-metric">
                  <div className="mc-metric__label">当前 PT</div>
                  <div className="mc-metric__val mc-metric__val--cyan">
                    {accountProfile
                      ? accountProfile.stats.pt.toFixed(1)
                      : loadingProfile
                      ? "…"
                      : "--"}
                  </div>
                </div>
                <div className="mc-metric">
                  <div className="mc-metric__label">排名</div>
                  <div className="mc-metric__val">
                    {accountProfile
                      ? accountProfile.stats.arena_rank > 0
                        ? `#${accountProfile.stats.arena_rank}`
                        : "未上榜"
                      : loadingProfile
                      ? "…"
                      : "--"}
                  </div>
                </div>
                <div className="mc-metric">
                  <div className="mc-metric__label">胜率</div>
                  <div className="mc-metric__val mc-metric__val--emerald">
                    {accountProfile
                      ? `${accountProfile.stats.athletic_wl_ratio}%`
                      : loadingProfile
                      ? "…"
                      : "--"}
                  </div>
                </div>
                <div className="mc-metric">
                  <div className="mc-metric__label">胜 / 负 / 平</div>
                  <div className="mc-metric__val">
                    {accountProfile
                      ? `${accountProfile.stats.athletic_win}/${accountProfile.stats.athletic_lose}/${accountProfile.stats.athletic_draw}`
                      : loadingProfile
                      ? "…"
                      : "--"}
                  </div>
                </div>
              </div>
            </>
          ) : (
            <>
              <div className="mc-profile-head">
                <div className="mc-profile-user">
                  <div className="mc-avatar mc-avatar--fallback">
                    <User size={18} />
                  </div>
                  <div style={{ minWidth: 0 }}>
                    <div className="mc-profile-name">MyCard 账号</div>
                    <div className="mc-profile-sub">未登录</div>
                  </div>
                </div>
                <button
                  className="btn btn--primary btn--xs"
                  style={{ padding: "6px 11px", fontSize: 12 }}
                  onClick={() => setShowLogin(true)}
                >
                  <LogIn size={13} />
                  登录 MyCard
                </button>
              </div>

              <div className="mc-profile-metrics">
                <div className="mc-metric">
                  <div className="mc-metric__label">当前 PT</div>
                  <div className="mc-metric__val mc-metric__val--cyan">--</div>
                </div>
                <div className="mc-metric">
                  <div className="mc-metric__label">排名</div>
                  <div className="mc-metric__val">--</div>
                </div>
                <div className="mc-metric">
                  <div className="mc-metric__label">胜率</div>
                  <div className="mc-metric__val mc-metric__val--emerald">--</div>
                </div>
                <div className="mc-metric">
                  <div className="mc-metric__label">胜 / 负 / 平</div>
                  <div className="mc-metric__val">--</div>
                </div>
              </div>
            </>
          )}
        </aside>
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

      {subTab === "arena" ? (
        <ArenaTab
          overview={overview}
          account={account}
          accountProfile={accountProfile}
          loadingAccountProfile={loadingProfile}
          onRefreshProfile={() => refreshAccountProfile(account.username)}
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
