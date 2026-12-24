import { useEffect, useState } from "react";
import {
  Swords,
  X,
  CheckCircle2,
  AlertCircle,
  Layers,
  History,
  Pencil,
  EyeOff,
  Hand,
} from "lucide-react";
import { api } from "../api/tauri";
import { MatchDetailModal } from "./MatchDetailModal";
import { MatchEditModal } from "./MatchEditModal";
import type {
  AppOverview,
  DeckSummary,
  DeckValidationResult,
  EnrichedArenaProfile,
  EnrichedMatchRecord,
  MatchStatusEvent,
  MyCardAccountInfo,
  PtTrendPoint,
} from "../types/api";

interface ArenaTabProps {
  overview: AppOverview;
  account: MyCardAccountInfo;
  accountProfile: EnrichedArenaProfile | null;
  loadingAccountProfile: boolean;
  onRefreshProfile: () => Promise<void>;
  onOpenLogin: () => void;
  onRefreshOverview: () => Promise<void>;
}

function formatCompactTime(raw: string): string {
  return raw.replace(/^\d{4}-/, "");
}

function gameResultShort(res: string): { text: string; cls: string } {
  if (res === "win") return { text: "胜", cls: "match-game-tile__res--win" };
  if (res === "lose") return { text: "负", cls: "match-game-tile__res--lose" };
  if (res === "draw") return { text: "平", cls: "" };
  return { text: "—", cls: "" };
}

function sourceTagLabel(source: string): string {
  if (source === "telemetry") return "HT自动";
  if (source === "replay") return "录像解析";
  return "MC战绩";
}

function PtTrendChart({ points }: { points: PtTrendPoint[] }) {
  const [hoverIdx, setHoverIdx] = useState<number | null>(null);
  if (points.length < 2) {
    return (
      <div
        className="pt-chart-box"
        style={{
          display: "flex",
          alignItems: "center",
          justifyContent: "center",
          color: "var(--text-muted)",
          fontSize: 12,
          flex: 1,
          minHeight: 136,
          height: "auto",
        }}
      >
        对局数不足 2 场，暂无 PT 曲线
      </div>
    );
  }

  const w = 460;
  const h = 152;
  const padX = 32;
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
    <div className="pt-chart-box" style={{ position: "relative", flex: 1, minHeight: 136, height: "auto" }}>
      <svg viewBox={`0 0 ${w} ${h}`} style={{ width: "100%", height: "100%", display: "block" }}>
        <defs>
          <linearGradient id="ptAreaGrad" x1="0" y1="0" x2="0" y2="1">
            <stop offset="0%" stopColor="#38BDF8" stopOpacity="0.32" />
            <stop offset="100%" stopColor="#38BDF8" stopOpacity="0.02" />
          </linearGradient>
        </defs>
        <text x={2} y={padY + 4} fontSize={10} fill="#64748b">
          {Math.round(maxPt)}
        </text>
        <text x={2} y={h - padY} fontSize={10} fill="#64748b">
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
            right: 10,
            fontSize: 11,
            padding: "2px 7px",
            borderRadius: 6,
            background: "rgba(15, 23, 42, 0.94)",
            border: "1px solid var(--cyan-border-l4)",
            color: "var(--cyan-soft)",
          }}
        >
          {formatCompactTime(coords[hoverIdx].time)} · {coords[hoverIdx].pt.toFixed(1)} (
          {coords[hoverIdx].delta >= 0 ? `+${coords[hoverIdx].delta.toFixed(1)}` : coords[hoverIdx].delta.toFixed(1)})
        </div>
      )}
    </div>
  );
}

export function ArenaTab({
  overview,
  account,
  accountProfile,
  loadingAccountProfile,
  onRefreshProfile,
  onOpenLogin,
  onRefreshOverview,
}: ArenaTabProps) {
  const [arenaMode, setArenaMode] = useState<"athletic" | "entertain">("athletic");
  const [decks, setDecks] = useState<DeckSummary[]>([]);
  const [selectedDeck, setSelectedDeck] = useState<string>(overview.last_arena_deck ?? "");
  const [validation, setValidation] = useState<DeckValidationResult | null>(null);

  const [matching, setMatching] = useState(false);
  const [matchElapsed, setMatchElapsed] = useState(0);
  const [matchStatus, setMatchStatus] = useState<MatchStatusEvent | null>(null);

  const [detailTarget, setDetailTarget] = useState<{
    record: EnrichedMatchRecord;
    gameIdx: number;
  } | null>(null);
  const [editTarget, setEditTarget] = useState<EnrichedMatchRecord | null>(null);

  const canPlay = overview.kernel_ready && overview.resources_ready;
  const recentMatches = (accountProfile?.matches ?? []).slice(0, 20);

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

  const handleHideMatch = async (rec: EnrichedMatchRecord) => {
    try {
      await api.saveMatchOverride(rec.match_key, {
        my_deck_name: rec.my_deck_name || null,
        opp_deck_name: rec.opp_deck_name || null,
        note: rec.note,
        hidden: true,
      });
      await onRefreshProfile();
    } catch {
      // ignore
    }
  };

  const formatTimer = (sec: number) => {
    const m = Math.floor(sec / 60).toString().padStart(2, "0");
    const s = (sec % 60).toString().padStart(2, "0");
    return `${m}:${s}`;
  };

  return (
    <div className="arena-split">
      <div className="arena-left-col">
        <section className="glass-card glass-card--hero" style={{ padding: "12px 14px" }}>
          <div className="row-between" style={{ marginBottom: 8 }}>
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

          <div className="row-gap" style={{ flexWrap: "nowrap", marginBottom: 8 }}>
            <select
              className="select"
              value={selectedDeck}
              onChange={(e) => setSelectedDeck(e.target.value)}
              disabled={matching}
              style={{ flex: 1, minWidth: 0 }}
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
          </div>

          <div className="row-between" style={{ gap: 8 }}>
            <div style={{ minWidth: 0 }}>
              {validation && validation.valid ? (
                <span className="badge badge--emerald">
                  <CheckCircle2 size={12} />
                  符合 {validation.lflist_title}（{validation.main_count}/{validation.extra_count}/{validation.side_count}）
                </span>
              ) : validation && !validation.valid ? (
                <span className="badge badge--crimson">
                  <AlertCircle size={12} />
                  卡组不符合禁卡表
                </span>
              ) : (
                <span className="badge badge--cyan">选择出战卡组</span>
              )}
            </div>

            {matching ? (
              <button className="btn btn--danger" style={{ flexShrink: 0 }} onClick={handleCancelMatch}>
                <X size={14} />
                取消 ({formatTimer(matchElapsed)})
              </button>
            ) : (
              <button
                className="btn btn--primary"
                style={{ flexShrink: 0, minWidth: 124 }}
                disabled={!canPlay || (arenaMode === "athletic" && validation !== null && !validation.valid)}
                onClick={handleStartMatch}
              >
                <Swords size={15} />
                {account.logged_in ? "开始匹配" : "登录并匹配"}
              </button>
            )}
          </div>

          {validation && !validation.valid && (
            <div className="issue-list" style={{ marginTop: 8 }}>
              {validation.issues.map((iss, i) => (
                <div key={i} className="issue-item">
                  <AlertCircle size={12} style={{ verticalAlign: "middle", marginRight: 5 }} />
                  {iss.message}
                </div>
              ))}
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
              style={{ marginTop: 8 }}
            >
              {matchStatus.message}
            </div>
          )}
        </section>

        <section
          className="glass-card"
          style={{
            flex: 1,
            display: "flex",
            flexDirection: "column",
            gap: 8,
            padding: "12px 14px",
            minHeight: 0,
          }}
        >
          <div className="row-between" style={{ gap: 8 }}>
            <h2 className="card-title" style={{ margin: 0 }}>
              PT 走势
            </h2>
            {accountProfile && accountProfile.trend.length > 0 && (
              <span className="badge badge--cyan">近 {accountProfile.trend.length} 场</span>
            )}
          </div>

          {!accountProfile ? (
            <div
              className="pt-chart-box"
              style={{
                display: "flex",
                alignItems: "center",
                justifyContent: "center",
                color: "var(--text-muted)",
                fontSize: 12,
                flex: 1,
                minHeight: 136,
                height: "auto",
                textAlign: "center",
              }}
            >
              {loadingAccountProfile ? "正在加载 PT 走势…" : "登录 MyCard 后展示当前账号的 PT 走势。"}
            </div>
          ) : (
            <PtTrendChart points={accountProfile.trend} />
          )}
        </section>
      </div>

      <section className="glass-card history-panel">
        <div className="row-between" style={{ marginBottom: 8 }}>
          <h2 className="card-title" style={{ margin: 0 }}>
            <History size={16} color="#38BDF8" />
            近期战绩
          </h2>
          <span className="badge badge--cyan">{recentMatches.length} / 20 场</span>
        </div>

        {loadingAccountProfile && !accountProfile ? (
          <div style={{ flex: 1, display: "flex", alignItems: "center", justifyContent: "center", fontSize: 12.5, color: "var(--text-muted)", padding: "24px 0" }}>
            正在加载近期战绩…
          </div>
        ) : !accountProfile ? (
          <div style={{ flex: 1, display: "flex", alignItems: "center", justifyContent: "center", fontSize: 12.5, color: "var(--text-muted)", padding: "24px 0", textAlign: "center" }}>
            登录后自动加载最近 20 场竞技战绩
          </div>
        ) : recentMatches.length === 0 ? (
          <div style={{ flex: 1, display: "flex", alignItems: "center", justifyContent: "center", fontSize: 12.5, color: "var(--text-muted)", padding: "24px 0" }}>
            暂无近期竞技对局记录
          </div>
        ) : (
          <div className="history-scroll">
            <div className="match-list">
              {recentMatches.map((rec) => {
                const isWin = rec.result === "胜利";
                const isLose = rec.result === "败北";
                const cardCls = isWin
                  ? "match-card match-card--win"
                  : isLose
                  ? "match-card match-card--lose"
                  : "match-card match-card--draw";
                const hasDecks = Boolean(rec.my_deck_name || rec.opp_deck_name);
                const dpText = rec.has_delta
                  ? `D.P. ${rec.delta >= 0 ? `+${rec.delta.toFixed(1)}` : rec.delta.toFixed(1)}`
                  : null;
                const scoreText =
                  rec.my_score !== null && rec.opp_score !== null
                    ? `${rec.my_score}-${rec.opp_score}`
                    : null;

                return (
                  <article key={rec.match_key} className={cardCls}>
                    <div className="match-card__head">
                      <div className="match-card__title">
                        {hasDecks ? (
                          <>
                            <span className="match-deck--me" title={rec.my_deck_name || "我方卡组"}>
                              {rec.my_deck_name || "我方卡组"}
                            </span>
                            <span className="match-vs">VS</span>
                            <span className="match-deck--opp" title={rec.opp_deck_name || "未知卡组"}>
                              {rec.opp_deck_name || "未知卡组"}
                            </span>
                          </>
                        ) : (
                          <span className="match-card__opp-plain" title={rec.opponent}>
                            {rec.opponent}
                          </span>
                        )}
                      </div>

                      <div className="match-card__actions">
                        <span
                          className={`match-card__outcome ${
                            isWin
                              ? "match-card__outcome--win"
                              : isLose
                              ? "match-card__outcome--lose"
                              : "match-card__outcome--draw"
                          }`}
                        >
                          {isWin ? "WIN" : isLose ? "LOSE" : "DRAW"}
                        </span>
                        {rec.games.length > 0 && (
                          <button
                            className="btn btn--xs"
                            style={{ padding: "2px 7px" }}
                            onClick={() => setDetailTarget({ record: rec, gameIdx: 0 })}
                            title="查看双方起手与完整卡组"
                          >
                            <Hand size={11} />
                            起手
                          </button>
                        )}
                        <button
                          className="btn btn--xs"
                          style={{ padding: "2px 6px" }}
                          onClick={() => setEditTarget(rec)}
                          title="编辑卡组标签或修正小局"
                        >
                          <Pencil size={11} />
                        </button>
                        <button
                          className="btn btn--xs"
                          style={{ padding: "2px 6px" }}
                          onClick={() => void handleHideMatch(rec)}
                          title="隐藏此条战绩"
                        >
                          <EyeOff size={11} />
                        </button>
                      </div>
                    </div>

                    <div className="match-card__meta">
                      <span className="match-meta-pill">
                        {sourceTagLabel(rec.source)}
                        {hasDecks ? ` · ${rec.opponent}` : ""}
                        {scoreText ? ` · ${scoreText}` : ""}
                        {dpText ? ` · ${dpText}` : ""}
                      </span>
                      <span className="match-card__time" title={rec.time}>
                        {formatCompactTime(rec.time)}
                      </span>
                    </div>

                    {rec.note && <div className="match-card__note">{rec.note}</div>}

                    {rec.games.length > 0 && (
                      <div className="match-games-grid">
                        {rec.games.map((g, idx) => {
                          const r = gameResultShort(g.result);
                          return (
                            <button
                              key={`${rec.match_key}-g${g.game_index}-${idx}`}
                              type="button"
                              className="match-game-tile"
                              onClick={() => setDetailTarget({ record: rec, gameIdx: idx })}
                              title="点击查看本小局双方起手与录像"
                            >
                              <span className="match-game-tile__top">
                                G{g.game_index} · {g.went_first ? "先攻" : "后攻"}
                              </span>
                              <span className={`match-game-tile__res ${r.cls}`}>{r.text}</span>
                            </button>
                          );
                        })}
                      </div>
                    )}
                  </article>
                );
              })}
            </div>
          </div>
        )}
      </section>

      {detailTarget && (
        <MatchDetailModal
          matchRecord={detailTarget.record}
          initialGameIdx={detailTarget.gameIdx}
          canPlay={canPlay}
          onClose={() => setDetailTarget(null)}
        />
      )}

      {editTarget && (
        <MatchEditModal
          matchRecord={editTarget}
          onClose={() => setEditTarget(null)}
          onSaved={onRefreshProfile}
        />
      )}
    </div>
  );
}
