import { useCallback, useEffect, useState } from "react";
import {
  Swords,
  X,
  RefreshCw,
  Search,
  CheckCircle2,
  AlertCircle,
  Layers,
} from "lucide-react";
import { api } from "../api/tauri";
import type {
  AppOverview,
  ArenaProfile,
  DeckSummary,
  DeckValidationResult,
  MatchStatusEvent,
  MyCardAccountInfo,
  PtTrendPoint,
} from "../types/api";

interface ArenaTabProps {
  overview: AppOverview;
  account: MyCardAccountInfo;
  onOpenLogin: () => void;
  onRefreshOverview: () => Promise<void>;
}

function PtTrendChart({ points }: { points: PtTrendPoint[] }) {
  const [hoverIdx, setHoverIdx] = useState<number | null>(null);
  if (points.length < 2) {
    return (
      <div
        className="pt-chart-box"
        style={{ display: "flex", alignItems: "center", justifyContent: "center", color: "var(--text-muted)", fontSize: 12 }}
      >
        对局数不足 2 场，暂无 PT 曲线
      </div>
    );
  }

  const w = 720;
  const h = 128;
  const padX = 28;
  const padY = 16;
  const pts = points.map((p) => p.pt);
  const minPt = Math.min(...pts);
  const maxPt = Math.max(...pts);
  const span = Math.max(10, maxPt - minPt);

  const coords = points.map((p, i) => {
    const x = padX + (i / (points.length - 1)) * (w - padX * 2);
    const y = h - padY - ((p.pt - minPt) / span) * (h - padY * 2);
    return { x, y, ...p };
  });

  const linePath = coords.map((c, i) => `${i === 0 ? "M" : "L"}${c.x.toFixed(1)},${c.y.toFixed(1)}`).join(" ");
  const areaPath = `${linePath} L${coords[coords.length - 1].x.toFixed(1)},${h - padY} L${coords[0].x.toFixed(1)},${h - padY} Z`;

  return (
    <div className="pt-chart-box" style={{ position: "relative" }}>
      <svg viewBox={`0 0 ${w} ${h}`} style={{ width: "100%", height: "100%" }}>
        <defs>
          <linearGradient id="ptAreaGrad" x1="0" y1="0" x2="0" y2="1">
            <stop offset="0%" stopColor="#38BDF8" stopOpacity="0.32" />
            <stop offset="100%" stopColor="#38BDF8" stopOpacity="0.02" />
          </linearGradient>
        </defs>
        <text x={4} y={padY + 4} fontSize={10} fill="#64748b">
          {Math.round(maxPt)}
        </text>
        <text x={4} y={h - padY} fontSize={10} fill="#64748b">
          {Math.round(minPt)}
        </text>
        <path d={areaPath} fill="url(#ptAreaGrad)" />
        <path d={linePath} fill="none" stroke="#38BDF8" strokeWidth={2.2} strokeLinejoin="round" />
        {coords.map((c, idx) => (
          <circle
            key={idx}
            cx={c.x}
            cy={c.y}
            r={hoverIdx === idx ? 5 : 3}
            fill={c.delta >= 0 ? "#38BDF8" : "#FB5A68"}
            stroke="#0F172A"
            strokeWidth={1.5}
            style={{ cursor: "pointer" }}
            onMouseEnter={() => setHoverIdx(idx)}
            onMouseLeave={() => setHoverIdx(null)}
          />
        ))}
      </svg>
      {hoverIdx !== null && coords[hoverIdx] && (
        <div
          style={{
            position: "absolute",
            top: 6,
            right: 12,
            fontSize: 11.5,
            padding: "2px 8px",
            borderRadius: 6,
            background: "rgba(15, 23, 42, 0.92)",
            border: "1px solid var(--cyan-border-l4)",
            color: "var(--cyan-soft)",
          }}
        >
          {coords[hoverIdx].time} · PT {coords[hoverIdx].pt.toFixed(1)} (
          {coords[hoverIdx].delta >= 0 ? `+${coords[hoverIdx].delta.toFixed(1)}` : coords[hoverIdx].delta.toFixed(1)})
        </div>
      )}
    </div>
  );
}

export function ArenaTab({ overview, account, onOpenLogin, onRefreshOverview }: ArenaTabProps) {
  const [arenaMode, setArenaMode] = useState<"athletic" | "entertain">("athletic");
  const [decks, setDecks] = useState<DeckSummary[]>([]);
  const [selectedDeck, setSelectedDeck] = useState<string>(overview.last_arena_deck ?? "");
  const [validation, setValidation] = useState<DeckValidationResult | null>(null);

  const [matching, setMatching] = useState(false);
  const [matchElapsed, setMatchElapsed] = useState(0);
  const [matchStatus, setMatchStatus] = useState<MatchStatusEvent | null>(null);

  const [queryUser, setQueryUser] = useState("");
  const [profile, setProfile] = useState<ArenaProfile | null>(null);
  const [loadingProfile, setLoadingProfile] = useState(false);

  const canPlay = overview.kernel_ready && overview.resources_ready;

  useEffect(() => {
    api.listLocalDecks().then((list) => {
      setDecks(list);
      if (!selectedDeck && list.length > 0) {
        setSelectedDeck(list[0].rel_path);
      }
    }).catch(() => {});
  }, [selectedDeck]);

  useEffect(() => {
    if (!selectedDeck || !overview.resources_ready) {
      setValidation(null);
      return;
    }
    api.validateDeck(selectedDeck).then(setValidation).catch(() => setValidation(null));
  }, [selectedDeck, overview.resources_ready]);

  const loadProfile = useCallback(async (username: string) => {
    if (!username.trim()) return;
    setLoadingProfile(true);
    try {
      const p = await api.mycardGetArenaProfile(username.trim(), 20);
      setProfile(p);
    } catch {
      // keep previous profile
    } finally {
      setLoadingProfile(false);
    }
  }, []);

  useEffect(() => {
    if (account.logged_in && account.username) {
      setQueryUser(account.username);
      void loadProfile(account.username);
    }
  }, [account.logged_in, account.username, loadProfile]);

  useEffect(() => {
    let unlisten: (() => void) | undefined;
    api.onMatchStatus((evt) => {
      setMatchStatus(evt);
      if (evt.status !== "matching") {
        setMatching(false);
      }
    }).then((fn) => { unlisten = fn; }).catch(() => {});
    return () => { unlisten?.(); };
  }, []);

  useEffect(() => {
    if (!matching) {
      setMatchElapsed(0);
      return;
    }
    const id = window.setInterval(() => setMatchElapsed((v) => v + 1), 1000);
    return () => window.clearInterval(id);
  }, [matching]);

  const handleStartMatch = async () => {
    if (!account.logged_in) {
      onOpenLogin();
      return;
    }
    if (!selectedDeck) {
      setMatchStatus({ status: "error", message: "请先选择一套出战卡组。", room: null });
      return;
    }
    setMatching(true);
    setMatchStatus({ status: "matching", message: "正在连接 MyCard 匹配队列…", room: null });
    try {
      await api.mycardStartMatch(arenaMode, selectedDeck);
      await onRefreshOverview();
    } catch (err) {
      const msg = String(err);
      if (!msg.includes("已取消")) {
        setMatchStatus({ status: "error", message: msg, room: null });
      }
      setMatching(false);
    }
  };

  const handleCancelMatch = async () => {
    await api.mycardCancelMatch();
    setMatching(false);
  };

  const formatTimer = (sec: number) => {
    const m = Math.floor(sec / 60).toString().padStart(2, "0");
    const s = (sec % 60).toString().padStart(2, "0");
    return `${m}:${s}`;
  };

  return (
    <div style={{ display: "flex", flexDirection: "column", gap: 12 }}>
      <section className="glass-card glass-card--hero">
        <div className="row-between" style={{ marginBottom: 10 }}>
          <h2 className="card-title" style={{ margin: 0 }}>
            <Swords size={16} color="#38BDF8" />
            MyCard 匹配
          </h2>
          <div className="tabs">
            <button
              className={`tab-btn ${arenaMode === "athletic" ? "tab-btn--active" : ""}`}
              onClick={() => setArenaMode("athletic")}
              disabled={matching}
            >
              竞技匹配 (PT)
            </button>
            <button
              className={`tab-btn ${arenaMode === "entertain" ? "tab-btn--active" : ""}`}
              onClick={() => setArenaMode("entertain")}
              disabled={matching}
            >
              娱乐匹配
            </button>
          </div>
        </div>

        <div className="row-gap" style={{ flexWrap: "nowrap", marginBottom: 10 }}>
          <select
            className="select"
            value={selectedDeck}
            onChange={(e) => setSelectedDeck(e.target.value)}
            disabled={matching}
            style={{ flex: 1 }}
          >
            {decks.length === 0 && <option value="">未找到本地卡组 (userdata/deck)</option>}
            {decks.map((d) => (
              <option key={d.rel_path} value={d.rel_path}>
                {d.category ? `[${d.category}] ` : ""}
                {d.name} ({d.main_count}/{d.extra_count}/{d.side_count})
              </option>
            ))}
          </select>
          <button
            className="btn"
            style={{ flexShrink: 0 }}
            disabled={!canPlay || !selectedDeck}
            onClick={() => api.launchDeckFile(selectedDeck).catch(() => {})}
          >
            <Layers size={14} />
            编辑
          </button>
          {matching ? (
            <button className="btn btn--danger" style={{ flexShrink: 0 }} onClick={handleCancelMatch}>
              <X size={14} />
              取消 ({formatTimer(matchElapsed)})
            </button>
          ) : (
            <button
              className="btn btn--primary"
              style={{ flexShrink: 0, minWidth: 120 }}
              disabled={!canPlay || (arenaMode === "athletic" && validation !== null && !validation.valid)}
              onClick={handleStartMatch}
            >
              <Swords size={15} />
              {account.logged_in ? "开始匹配" : "登录并匹配"}
            </button>
          )}
        </div>

        {validation && (
          <div style={{ marginBottom: matchStatus ? 8 : 0 }}>
            {validation.valid ? (
              <span className="badge badge--emerald">
                <CheckCircle2 size={12} />
                符合 {validation.lflist_title}（{validation.main_count}/{validation.extra_count}/{validation.side_count}）
              </span>
            ) : (
              <div className="issue-list">
                {validation.issues.map((iss, i) => (
                  <div key={i} className="issue-item">
                    <AlertCircle size={12} style={{ verticalAlign: "middle", marginRight: 5 }} />
                    {iss.message}
                  </div>
                ))}
              </div>
            )}
          </div>
        )}

        {matchStatus && (
          <div
            className={`banner ${
              matchStatus.status === "error"
                ? "banner--error"
                : matchStatus.status === "matched"
                ? "banner--ok"
                : "banner--info"
            }`}
          >
            {matchStatus.message}
          </div>
        )}
      </section>

      <section className="glass-card">
        <div className="row-between" style={{ marginBottom: 10 }}>
          <h2 className="card-title" style={{ margin: 0 }}>
            战绩与 PT 走势
          </h2>
          <div className="row-gap" style={{ flexWrap: "nowrap" }}>
            <input
              className="input"
              style={{ width: 170, padding: "5px 9px" }}
              value={queryUser}
              onChange={(e) => setQueryUser(e.target.value)}
              placeholder="查询玩家用户名"
              onKeyDown={(e) => {
                if (e.key === "Enter") void loadProfile(queryUser);
              }}
            />
            <button
              className="btn"
              style={{ padding: "5px 10px" }}
              disabled={loadingProfile || !queryUser.trim()}
              onClick={() => void loadProfile(queryUser)}
            >
              {loadingProfile ? <RefreshCw size={13} /> : <Search size={13} />}
              查询
            </button>
          </div>
        </div>

        {!profile ? (
          <div style={{ fontSize: 12.5, color: "var(--text-muted)", padding: "12px 0" }}>
            登录后自动展示本人 PT 与战绩，或在右上角输入任意玩家昵称查询公开数据。
          </div>
        ) : (
          <div style={{ display: "flex", flexDirection: "column", gap: 10 }}>
            <div className="stats-strip">
              <div className="stat-tile">
                <div className="stat-tile__label">当前 PT</div>
                <div className="stat-tile__val stat-tile__val--cyan">
                  {profile.stats.pt.toFixed(1)}
                </div>
              </div>
              <div className="stat-tile">
                <div className="stat-tile__label">竞技排名</div>
                <div className="stat-tile__val">
                  {profile.stats.arena_rank > 0 ? `#${profile.stats.arena_rank}` : "未上榜"}
                </div>
              </div>
              <div className="stat-tile">
                <div className="stat-tile__label">竞技胜率</div>
                <div className="stat-tile__val stat-tile__val--emerald">
                  {profile.stats.athletic_wl_ratio}%
                </div>
              </div>
              <div className="stat-tile">
                <div className="stat-tile__label">胜 / 负 / 平</div>
                <div className="stat-tile__val" style={{ fontSize: 15, paddingTop: 4 }}>
                  {profile.stats.athletic_win} / {profile.stats.athletic_lose} / {profile.stats.athletic_draw}
                </div>
              </div>
            </div>

            <PtTrendChart points={profile.trend} />

            {profile.history.length > 0 && (
              <div style={{ maxHeight: 200, overflowY: "auto" }}>
                <table className="compact-table">
                  <thead>
                    <tr>
                      <th>时间</th>
                      <th>对手</th>
                      <th>结果</th>
                      <th>PT 变动</th>
                    </tr>
                  </thead>
                  <tbody>
                    {profile.history.slice(0, 12).map((row, idx) => (
                      <tr key={idx}>
                        <td style={{ color: "var(--text-muted)" }}>{row.time}</td>
                        <td>{row.opponent}</td>
                        <td>
                          <span
                            className={`badge ${
                              row.result === "胜利"
                                ? "badge--emerald"
                                : row.result === "败北"
                                ? "badge--crimson"
                                : "badge--cyan"
                            }`}
                          >
                            {row.result}
                          </span>
                        </td>
                        <td
                          style={{
                            color: !row.has_delta
                              ? "var(--text-muted)"
                              : row.delta >= 0
                              ? "var(--emerald)"
                              : "var(--crimson)",
                            fontVariantNumeric: "tabular-nums",
                          }}
                        >
                          {row.has_delta
                            ? row.delta >= 0
                              ? `+${row.delta.toFixed(1)}`
                              : row.delta.toFixed(1)
                            : "-"}
                        </td>
                      </tr>
                    ))}
                  </tbody>
                </table>
              </div>
            )}
          </div>
        )}
      </section>
    </div>
  );
}
