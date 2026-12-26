import { useCallback, useEffect, useRef, useState } from "react";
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
  ArenaUpdateWave,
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
  onSelectArenaDeck: (deckRelPath: string) => void;
}

type PlaySubTab = "arena" | "lobby" | "decks";

function useAnimatedNumber(target: number | null, durationMs = 760): number | null {
  const [display, setDisplay] = useState<number | null>(target);
  const currentRef = useRef<number | null>(target);
  const rafRef = useRef<number | null>(null);

  useEffect(() => {
    if (rafRef.current !== null) {
      cancelAnimationFrame(rafRef.current);
      rafRef.current = null;
    }
    if (target === null || !Number.isFinite(target)) {
      currentRef.current = target;
      setDisplay(target);
      return;
    }
    const from = currentRef.current;
    if (from === null || !Number.isFinite(from) || Math.abs(target - from) < 1e-4) {
      currentRef.current = target;
      setDisplay(target);
      return;
    }
    const start = performance.now();
    const step = (now: number) => {
      const t = Math.min(1, (now - start) / durationMs);
      const eased = t === 1 ? 1 : 1 - Math.pow(2, -10 * t);
      const val = from + (target - from) * eased;
      currentRef.current = val;
      setDisplay(val);
      if (t < 1) {
        rafRef.current = requestAnimationFrame(step);
      } else {
        rafRef.current = null;
      }
    };
    rafRef.current = requestAnimationFrame(step);
    return () => {
      if (rafRef.current !== null) {
        cancelAnimationFrame(rafRef.current);
        rafRef.current = null;
      }
    };
  }, [target, durationMs]);

  return display;
}

function useMemoRatio(raw?: string): number | null {
  if (!raw) return null;
  const n = Number.parseFloat(raw);
  return Number.isFinite(n) ? n : null;
}

function computeAddedTrendCount(
  prev: EnrichedArenaProfile,
  next: EnrichedArenaProfile
): number {
  const prevLen = prev.trend.length;
  const nextLen = next.trend.length;
  if (nextLen === 0) return 0;
  if (prevLen === 0) return Math.min(nextLen, 1);
  const prevLast = prev.trend[prevLen - 1];
  let matchIdx = -1;
  for (let i = nextLen - 1; i >= 0; i--) {
    const p = next.trend[i];
    if (p.time === prevLast.time && Math.abs(p.pt - prevLast.pt) < 0.01) {
      matchIdx = i;
      break;
    }
  }
  if (matchIdx >= 0) {
    return nextLen - 1 - matchIdx;
  }
  if (nextLen > prevLen) {
    return nextLen - prevLen;
  }
  const nextLast = next.trend[nextLen - 1];
  if (nextLast.time !== prevLast.time || Math.abs(nextLast.pt - prevLast.pt) >= 0.01) {
    return 1;
  }
  return 0;
}

export function PlayPage({
  overview,
  syncProgress,
  syncing,
  onRefresh,
  onNavigate,
  onSelectArenaDeck,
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
  const [updateWave, setUpdateWave] = useState<ArenaUpdateWave>({
    seq: 0,
    newMatchKeys: [],
    addedTrendCount: 0,
    ptDelta: 0,
    rankDelta: 0,
  });
  const [dpBadge, setDpBadge] = useState<{ text: string; pos: boolean; key: number } | null>(null);
  const [cardPulse, setCardPulse] = useState<"win" | "lose" | null>(null);

  const prevProfileRef = useRef<EnrichedArenaProfile | null>(null);
  const waveSeqRef = useRef(0);
  const clearWaveTimerRef = useRef<number | null>(null);
  const pollTimersRef = useRef<number[]>([]);
  const mountedRef = useRef(true);

  const clearPollTimers = useCallback(() => {
    for (const id of pollTimersRef.current) {
      window.clearTimeout(id);
    }
    pollTimersRef.current = [];
  }, []);

  useEffect(() => {
    mountedRef.current = true;
    return () => {
      mountedRef.current = false;
      clearPollTimers();
      if (clearWaveTimerRef.current !== null) {
        window.clearTimeout(clearWaveTimerRef.current);
      }
    };
  }, [clearPollTimers]);

  useEffect(() => {
    api.mycardRestoreSession().then(setAccount).catch(() => {});
  }, []);

  const refreshAccountProfile = useCallback(
    async (username?: string | null): Promise<EnrichedArenaProfile | null> => {
      const target = username?.trim();
      if (!target) {
        prevProfileRef.current = null;
        setAccountProfile(null);
        return null;
      }
      setLoadingProfile(true);
      try {
        const next = await api.getEnrichedMatchHistory(target, 0);
        if (!mountedRef.current) return next;
        const prev = prevProfileRef.current;
        if (prev && prev.stats.username === next.stats.username) {
          const prevKeys = new Set(prev.matches.map((m) => m.match_key));
          const newMatchKeys = next.matches
            .filter((m) => !prevKeys.has(m.match_key))
            .map((m) => m.match_key);
          const addedTrendCount = computeAddedTrendCount(prev, next);
          const ptDelta = next.stats.pt - prev.stats.pt;
          const rankDelta =
            prev.stats.arena_rank > 0 && next.stats.arena_rank > 0
              ? prev.stats.arena_rank - next.stats.arena_rank
              : 0;
          const statsChanged =
            Math.abs(ptDelta) >= 0.05 ||
            next.stats.athletic_all !== prev.stats.athletic_all ||
            rankDelta !== 0;

          if (newMatchKeys.length > 0 || addedTrendCount > 0 || statsChanged) {
            waveSeqRef.current += 1;
            const seq = waveSeqRef.current;
            setUpdateWave({
              seq,
              newMatchKeys,
              addedTrendCount,
              ptDelta,
              rankDelta,
            });
            if (Math.abs(ptDelta) >= 0.05) {
              setDpBadge({
                text: ptDelta >= 0 ? `+${ptDelta.toFixed(1)}` : ptDelta.toFixed(1),
                pos: ptDelta >= 0,
                key: seq,
              });
              setCardPulse(ptDelta >= 0 ? "win" : "lose");
            } else if (newMatchKeys.length > 0) {
              const firstRes = next.matches[0]?.result;
              setCardPulse(firstRes === "胜利" ? "win" : firstRes === "败北" ? "lose" : null);
            }
            if (clearWaveTimerRef.current !== null) {
              window.clearTimeout(clearWaveTimerRef.current);
            }
            clearWaveTimerRef.current = window.setTimeout(() => {
              if (!mountedRef.current) return;
              setDpBadge(null);
              setCardPulse(null);
              setUpdateWave((cur) =>
                cur.seq === seq ? { ...cur, newMatchKeys: [], addedTrendCount: 0 } : cur
              );
            }, 3000);
          }
        }
        prevProfileRef.current = next;
        setAccountProfile(next);
        return next;
      } catch {
        // keep previous profile on transient network error
        return null;
      } finally {
        if (mountedRef.current) {
          setLoadingProfile(false);
        }
      }
    },
    []
  );

  useEffect(() => {
    setAvatarFailed(false);
    clearPollTimers();
    if (account.logged_in && account.username) {
      void refreshAccountProfile(account.username);
    } else {
      prevProfileRef.current = null;
      setAccountProfile(null);
      setDpBadge(null);
      setCardPulse(null);
    }
  }, [account.logged_in, account.username, refreshAccountProfile, clearPollTimers]);

  // Listen for game process exit: refresh running count and auto-poll post-match results
  useEffect(() => {
    let unlisten: (() => void) | undefined;
    api
      .onGameExited((evt) => {
        void onRefresh();
        if (evt.is_arena && account.logged_in && account.username) {
          const uname = account.username;
          const baselineTopKey = prevProfileRef.current?.matches[0]?.match_key ?? null;
          const baselineAll = prevProfileRef.current?.stats.athletic_all ?? -1;
          const baselinePt = prevProfileRef.current?.stats.pt ?? NaN;
          setSubTab("arena");
          clearPollTimers();

          let stopped = false;
          const delays = [650, 2650, 5650, 9650];
          delays.forEach((ms) => {
            const tid = window.setTimeout(async () => {
              if (stopped || !mountedRef.current) return;
              const next = await refreshAccountProfile(uname);
              if (!next) return;
              const nextTopKey = next.matches[0]?.match_key ?? null;
              const changed =
                (baselineTopKey !== null && nextTopKey !== baselineTopKey) ||
                (baselineAll >= 0 && next.stats.athletic_all !== baselineAll) ||
                (Number.isFinite(baselinePt) && Math.abs(next.stats.pt - baselinePt) >= 0.05);
              if (changed) {
                stopped = true;
                clearPollTimers();
              }
            }, ms);
            pollTimersRef.current.push(tid);
          });
        }
      })
      .then((fn) => {
        unlisten = fn;
      })
      .catch(() => {});
    return () => {
      unlisten?.();
    };
  }, [account.logged_in, account.username, onRefresh, refreshAccountProfile, clearPollTimers]);

  const parsedRatio = useMemoRatio(accountProfile?.stats.athletic_wl_ratio);
  const animDp = useAnimatedNumber(accountProfile ? accountProfile.stats.pt : null, 820);
  const animRank = useAnimatedNumber(
    accountProfile && accountProfile.stats.arena_rank > 0
      ? accountProfile.stats.arena_rank
      : null,
    760
  );
  const animRatio = useAnimatedNumber(parsedRatio, 760);
  const animWin = useAnimatedNumber(
    accountProfile ? accountProfile.stats.athletic_win : null,
    700
  );
  const animLose = useAnimatedNumber(
    accountProfile ? accountProfile.stats.athletic_lose : null,
    700
  );
  const animDraw = useAnimatedNumber(
    accountProfile ? accountProfile.stats.athletic_draw : null,
    700
  );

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
    clearPollTimers();
    await api.mycardLogout();
    prevProfileRef.current = null;
    setAccount({ logged_in: false, username: null, saved_in_keyring: false });
    setAccountProfile(null);
    setDpBadge(null);
    setCardPulse(null);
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

  const profilePulseClass =
    cardPulse === "win"
      ? "mc-profile-card--pulse-win"
      : cardPulse === "lose"
      ? "mc-profile-card--pulse-lose"
      : "";

  return (
    <div
      className={`page page--wide ${
        subTab === "arena" || subTab === "decks" ? "play-page--fit" : ""
      }`}
    >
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
              匹配对战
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

        <aside className={`mc-profile-card ${profilePulseClass}`}>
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
                <div className="mc-metric" style={{ position: "relative" }}>
                  <div className="mc-metric__label">当前 D.P.</div>
                  <div className="mc-metric__val mc-metric__val--cyan">
                    {animDp !== null
                      ? animDp.toFixed(1)
                      : loadingProfile
                      ? "…"
                      : "--"}
                  </div>
                  {dpBadge && (
                    <span
                      key={dpBadge.key}
                      className={`dp-float-badge ${
                        dpBadge.pos ? "dp-float-badge--pos" : "dp-float-badge--neg"
                      }`}
                    >
                      {dpBadge.text}
                    </span>
                  )}
                </div>
                <div className="mc-metric">
                  <div className="mc-metric__label">排名</div>
                  <div className="mc-metric__val">
                    {accountProfile
                      ? accountProfile.stats.arena_rank > 0
                        ? `#${Math.round(animRank ?? accountProfile.stats.arena_rank)}`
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
                      ? animRatio !== null
                        ? `${animRatio.toFixed(2)}%`
                        : `${accountProfile.stats.athletic_wl_ratio}%`
                      : loadingProfile
                      ? "…"
                      : "--"}
                  </div>
                </div>
                <div className="mc-metric">
                  <div className="mc-metric__label">胜 / 负 / 平</div>
                  <div className="mc-metric__val">
                    {accountProfile
                      ? `${Math.round(animWin ?? accountProfile.stats.athletic_win)}/${Math.round(
                          animLose ?? accountProfile.stats.athletic_lose
                        )}/${Math.round(animDraw ?? accountProfile.stats.athletic_draw)}`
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
                  <div className="mc-metric__label">当前 D.P.</div>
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
          updateWave={updateWave}
          onRefreshProfile={async () => {
            await refreshAccountProfile(account.username);
          }}
          onOpenLogin={() => setShowLogin(true)}
          onRefreshOverview={onRefresh}
          onSelectArenaDeck={onSelectArenaDeck}
        />
      ) : subTab === "lobby" ? (
        <LobbyTab overview={overview} onRefreshOverview={onRefresh} />
      ) : (
        <DecksReplaysTab
          overview={overview}
          myUsername={account.username}
          onRefreshOverview={onRefresh}
        />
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
