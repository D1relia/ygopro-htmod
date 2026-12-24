import { useEffect, useMemo, useRef, useState } from "react";
import {
  Swords,
  X,
  CheckCircle2,
  AlertCircle,
  Layers,
  History,
  Pencil,
  Hand,
} from "lucide-react";
import { api } from "../api/tauri";
import { MatchDetailModal } from "./MatchDetailModal";
import { MatchEditModal } from "./MatchEditModal";
import type {
  AppOverview,
  ArenaUpdateWave,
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
  updateWave: ArenaUpdateWave;
  onRefreshProfile: () => Promise<void>;
  onOpenLogin: () => void;
  onRefreshOverview: () => Promise<void>;
  onSelectArenaDeck: (deckRelPath: string) => void;
}

function formatCompactTime(raw: string): string {
  return raw.replace(/^\d{4}-/, "");
}

function formatAxisDate(raw: string): string {
  const m = raw.match(/^\d{4}-(\d{2}-\d{2})/);
  return m ? m[1] : raw.slice(0, 5);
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

function useAnimatedValue(target: number, durationMs = 700): number {
  const [val, setVal] = useState(target);
  const curRef = useRef(target);

  useEffect(() => {
    const from = curRef.current;
    if (!Number.isFinite(target) || !Number.isFinite(from) || Math.abs(target - from) < 1e-4) {
      curRef.current = target;
      setVal(target);
      return;
    }
    const start = performance.now();
    let raf = 0;
    const tick = (now: number) => {
      const t = Math.min(1, (now - start) / durationMs);
      const eased = t === 1 ? 1 : 1 - Math.pow(2, -10 * t);
      const next = from + (target - from) * eased;
      curRef.current = next;
      setVal(next);
      if (t < 1) {
        raf = requestAnimationFrame(tick);
      }
    };
    raf = requestAnimationFrame(tick);
    return () => cancelAnimationFrame(raf);
  }, [target, durationMs]);

  return val;
}

function buildMonotonePath(coords: Array<{ x: number; y: number }>): string {
  if (coords.length === 0) return "";
  if (coords.length === 1) return `M${coords[0].x.toFixed(1)},${coords[0].y.toFixed(1)}`;
  if (coords.length === 2) {
    return `M${coords[0].x.toFixed(1)},${coords[0].y.toFixed(1)} L${coords[1].x.toFixed(1)},${coords[1].y.toFixed(1)}`;
  }

  const n = coords.length;
  const dx: number[] = [];
  const dy: number[] = [];
  const m: number[] = [];
  for (let i = 0; i < n - 1; i++) {
    dx.push(coords[i + 1].x - coords[i].x);
    dy.push(coords[i + 1].y - coords[i].y);
    m.push(dx[i] !== 0 ? dy[i] / dx[i] : 0);
  }

  const tangents: number[] = [m[0]];
  for (let i = 1; i < n - 1; i++) {
    if (m[i - 1] * m[i] <= 0) {
      tangents.push(0);
    } else {
      tangents.push((m[i - 1] + m[i]) * 0.5);
    }
  }
  tangents.push(m[n - 2]);

  for (let i = 0; i < n - 1; i++) {
    if (Math.abs(m[i]) < 1e-6) {
      tangents[i] = 0;
      tangents[i + 1] = 0;
    } else {
      const a = tangents[i] / m[i];
      const b = tangents[i + 1] / m[i];
      const s = a * a + b * b;
      if (s > 9) {
        const t = 3 / Math.sqrt(s);
        tangents[i] = t * a * m[i];
        tangents[i + 1] = t * b * m[i];
      }
    }
  }

  let d = `M${coords[0].x.toFixed(1)},${coords[0].y.toFixed(1)}`;
  for (let i = 0; i < n - 1; i++) {
    const seg = dx[i] / 3;
    const cp1x = coords[i].x + seg;
    const cp1y = coords[i].y + tangents[i] * seg;
    const cp2x = coords[i + 1].x - seg;
    const cp2y = coords[i + 1].y - tangents[i + 1] * seg;
    d += ` C${cp1x.toFixed(1)},${cp1y.toFixed(1)} ${cp2x.toFixed(1)},${cp2y.toFixed(1)} ${coords[i + 1].x.toFixed(1)},${coords[i + 1].y.toFixed(1)}`;
  }
  return d;
}

function PtTrendChart({
  points,
  addedCount,
  waveSeq,
}: {
  points: PtTrendPoint[];
  addedCount: number;
  waveSeq: number;
}) {
  const [hoverIdx, setHoverIdx] = useState<number | null>(null);
  const canvasRef = useRef<HTMLDivElement | null>(null);
  const [size, setSize] = useState<{ w: number; h: number }>({ w: 460, h: 190 });

  useEffect(() => {
    const el = canvasRef.current;
    if (!el) return;
    const update = () => {
      const rect = el.getBoundingClientRect();
      if (rect.width > 80 && rect.height > 60) {
        setSize({ w: Math.round(rect.width), h: Math.round(rect.height) });
      }
    };
    update();
    if (typeof ResizeObserver === "undefined") return;
    const ro = new ResizeObserver(update);
    ro.observe(el);
    return () => ro.disconnect();
  }, []);

  const rawMin = points.length ? Math.min(...points.map((p) => p.pt)) : 0;
  const rawMax = points.length ? Math.max(...points.map((p) => p.pt)) : 0;
  const firstPt = points.length ? points[0].pt - points[0].delta : 0;
  const lastPt = points.length ? points[points.length - 1].pt : 0;
  const netDelta = lastPt - firstPt;

  const animNetDelta = useAnimatedValue(netDelta, 720);
  const animMax = useAnimatedValue(rawMax, 720);
  const animMin = useAnimatedValue(rawMin, 720);
  const animCount = useAnimatedValue(points.length, 640);

  if (points.length < 2) {
    return (
      <div
        className="pt-chart-box"
        style={{
          alignItems: "center",
          justifyContent: "center",
          color: "var(--text-muted)",
          fontSize: 12,
        }}
      >
        当月对局数不足 2 场，暂无 D.P. 曲线
      </div>
    );
  }

  const rawSpan = rawMax - rawMin;
  const padVal = Math.max(8, rawSpan * 0.14);
  const axisMin = rawMin - padVal;
  const axisMax = rawMax + padVal;
  const axisSpan = Math.max(10, axisMax - axisMin);
  const midVal = (rawMin + rawMax) * 0.5;

  let peakIdx = 0;
  let troughIdx = 0;
  for (let i = 1; i < points.length; i++) {
    if (points[i].pt > points[peakIdx].pt) peakIdx = i;
    if (points[i].pt < points[troughIdx].pt) troughIdx = i;
  }

  const { w, h } = size;
  const padL = 42;
  const padR = 14;
  const padT = 16;
  const padB = 24;
  const plotW = Math.max(60, w - padL - padR);
  const plotH = Math.max(50, h - padT - padB);
  const baselineY = padT + plotH;

  const toY = (val: number) => padT + ((axisMax - val) / axisSpan) * plotH;
  const coords = points.map((p, i) => ({
    x: padL + (i / (points.length - 1)) * plotW,
    y: toY(p.pt),
    ...p,
  }));

  const linePath = buildMonotonePath(coords);
  const areaPath = `${linePath} L${coords[coords.length - 1].x.toFixed(1)},${baselineY.toFixed(1)} L${coords[0].x.toFixed(1)},${baselineY.toFixed(1)} Z`;

  const hasNewSegment = addedCount > 0 && waveSeq > 0;
  const newStartIdx = hasNewSegment
    ? Math.max(0, coords.length - 1 - addedCount)
    : coords.length - 1;
  const newSegmentPath = hasNewSegment
    ? buildMonotonePath(coords.slice(newStartIdx))
    : "";
  const lastCoord = coords[coords.length - 1];
  const lastPositive = lastCoord.delta >= 0;
  const accentColor = lastPositive ? "#34D399" : "#FB5A68";

  const yTicks = [rawMax, midVal, rawMin];
  const xTickIndices =
    points.length >= 5
      ? [0, Math.floor((points.length - 1) / 2), points.length - 1]
      : [0, points.length - 1];
  const firstBaseY = Math.min(baselineY, Math.max(padT, toY(points[0].pt)));
  const activeCoord = hoverIdx !== null ? coords[hoverIdx] : null;
  const tooltipOnLeft = activeCoord ? activeCoord.x > w * 0.62 : false;
  const denseMode = points.length > 60;

  const handleMouseMove = (e: React.MouseEvent<SVGRectElement>) => {
    const rect = e.currentTarget.getBoundingClientRect();
    const relX = e.clientX - rect.left;
    const ratio = Math.max(0, Math.min(1, relX / Math.max(1, rect.width)));
    const idx = Math.round(ratio * (points.length - 1));
    setHoverIdx(idx);
  };

  return (
    <div className="pt-chart-box">
      <div className="pt-stats-strip">
        <div className="pt-stat-chip">
          <span className="pt-stat-chip__label">净变化</span>
          <span
            className={`pt-stat-chip__val ${
              netDelta >= 0 ? "pt-stat-chip__val--pos" : "pt-stat-chip__val--neg"
            }`}
          >
            {animNetDelta >= 0 ? `+${animNetDelta.toFixed(1)}` : animNetDelta.toFixed(1)}
          </span>
        </div>
        <div className="pt-stat-chip">
          <span className="pt-stat-chip__label">最高 D.P.</span>
          <span className="pt-stat-chip__val pt-stat-chip__val--cyan">{animMax.toFixed(1)}</span>
        </div>
        <div className="pt-stat-chip">
          <span className="pt-stat-chip__label">最低 D.P.</span>
          <span className="pt-stat-chip__val">{animMin.toFixed(1)}</span>
        </div>
        <div className="pt-stat-chip">
          <span className="pt-stat-chip__label">当月场次</span>
          <span className="pt-stat-chip__val">{Math.round(animCount)} 场</span>
        </div>
      </div>

      <div ref={canvasRef} className="pt-chart-canvas">
        <svg viewBox={`0 0 ${w} ${h}`} style={{ width: "100%", height: "100%", display: "block" }}>
          <defs>
            <linearGradient id="ptAreaGrad" x1="0" y1="0" x2="0" y2="1">
              <stop offset="0%" stopColor="#38BDF8" stopOpacity="0.34" />
              <stop offset="55%" stopColor="#38BDF8" stopOpacity="0.12" />
              <stop offset="100%" stopColor="#38BDF8" stopOpacity="0.01" />
            </linearGradient>
            <filter id="ptGlow" x="-20%" y="-20%" width="140%" height="140%">
              <feGaussianBlur stdDeviation="2.2" result="blur" />
              <feMerge>
                <feMergeNode in="blur" />
                <feMergeNode in="SourceGraphic" />
              </feMerge>
            </filter>
          </defs>

          {yTicks.map((val, idx) => {
            const y = toY(val);
            return (
              <g key={idx}>
                <line
                  x1={padL}
                  y1={y}
                  x2={w - padR}
                  y2={y}
                  stroke="rgba(148, 163, 184, 0.14)"
                  strokeDasharray="3 4"
                />
                <text
                  x={padL - 7}
                  y={y + 3.5}
                  fontSize={10.5}
                  textAnchor="end"
                  fill="#64748b"
                  style={{ fontVariantNumeric: "tabular-nums" }}
                >
                  {Math.round(val)}
                </text>
              </g>
            );
          })}

          <line
            x1={padL}
            y1={firstBaseY}
            x2={w - padR}
            y2={firstBaseY}
            stroke="rgba(56, 189, 248, 0.25)"
            strokeDasharray="2 3"
          />

          <path d={areaPath} fill="url(#ptAreaGrad)" />
          <path
            d={linePath}
            fill="none"
            stroke="#38BDF8"
            strokeWidth={2.2}
            strokeLinecap="round"
            strokeLinejoin="round"
            filter="url(#ptGlow)"
          />

          {hasNewSegment && newSegmentPath && (
            <path
              key={`seg-${waveSeq}`}
              d={newSegmentPath}
              fill="none"
              stroke={accentColor}
              strokeWidth={3.1}
              strokeLinecap="round"
              strokeLinejoin="round"
              pathLength={1}
              className="pt-new-segment"
            />
          )}

          {activeCoord && (
            <line
              x1={activeCoord.x}
              y1={padT}
              x2={activeCoord.x}
              y2={baselineY}
              stroke="rgba(224, 244, 255, 0.35)"
              strokeDasharray="3 3"
            />
          )}

          {xTickIndices.map((idx, i) => {
            const c = coords[idx];
            const anchor = i === 0 ? "start" : i === xTickIndices.length - 1 ? "end" : "middle";
            return (
              <text
                key={`${idx}-${i}`}
                x={c.x}
                y={h - 6}
                fontSize={10}
                textAnchor={anchor}
                fill="#64748b"
                style={{ fontVariantNumeric: "tabular-nums" }}
              >
                {formatAxisDate(c.time)}
              </text>
            );
          })}

          {coords.map((c, idx) => {
            const isHover = hoverIdx === idx;
            const isLast = idx === coords.length - 1;
            const isPeak = idx === peakIdx;
            const isTrough = idx === troughIdx;
            const shouldDraw = !denseMode || isHover || isLast || isPeak || isTrough;
            if (!shouldDraw) return null;

            const dotR = isHover ? 5.2 : isLast ? 4.3 : isPeak || isTrough ? 3.6 : 2.2;
            const fillColor = isPeak
              ? "#34D399"
              : isTrough
              ? "#FB5A68"
              : c.delta >= 0
              ? "#38BDF8"
              : "#FB5A68";
            return (
              <g key={idx}>
                {isLast && hasNewSegment && (
                  <>
                    <circle
                      key={`r1-${waveSeq}`}
                      cx={c.x}
                      cy={c.y}
                      r={5}
                      fill="none"
                      stroke={accentColor}
                      strokeWidth={2}
                      className="pt-ripple-ring"
                    />
                    <circle
                      key={`r2-${waveSeq}`}
                      cx={c.x}
                      cy={c.y}
                      r={5}
                      fill="none"
                      stroke={accentColor}
                      strokeWidth={1.4}
                      className="pt-ripple-ring pt-ripple-ring--delay"
                    />
                  </>
                )}
                {isLast && (
                  <circle
                    cx={c.x}
                    cy={c.y}
                    r={8}
                    fill={hasNewSegment ? (lastPositive ? "rgba(52, 211, 153, 0.2)" : "rgba(251, 90, 104, 0.2)") : "rgba(56, 189, 248, 0.18)"}
                    stroke={hasNewSegment ? accentColor : "rgba(56, 189, 248, 0.48)"}
                    strokeWidth={1}
                  />
                )}
                <circle
                  key={isLast && hasNewSegment ? `pop-${waveSeq}` : undefined}
                  cx={c.x}
                  cy={c.y}
                  r={dotR}
                  fill={fillColor}
                  stroke="#0b1120"
                  strokeWidth={1.4}
                  className={isLast && hasNewSegment ? "pt-dot-pop" : undefined}
                />
              </g>
            );
          })}

          <rect
            x={padL}
            y={padT}
            width={plotW}
            height={plotH}
            fill="transparent"
            style={{ cursor: "crosshair" }}
            onMouseMove={handleMouseMove}
            onMouseLeave={() => setHoverIdx(null)}
          />
        </svg>

        {activeCoord && (
          <div
            className="pt-chart-tooltip"
            style={tooltipOnLeft ? { left: padL + 6 } : { right: padR + 4 }}
          >
            <div style={{ color: "var(--text-secondary)", fontSize: 10 }}>
              {formatCompactTime(activeCoord.time)}
            </div>
            <div style={{ color: "var(--cyan-soft)", fontWeight: 700 }}>
              D.P. {activeCoord.pt.toFixed(1)}{" "}
              <span
                style={{
                  color: activeCoord.delta >= 0 ? "var(--emerald)" : "var(--crimson)",
                }}
              >
                ({activeCoord.delta >= 0 ? `+${activeCoord.delta.toFixed(1)}` : activeCoord.delta.toFixed(1)})
              </span>
            </div>
          </div>
        )}
      </div>
    </div>
  );
}

export function ArenaTab({
  overview,
  account,
  accountProfile,
  loadingAccountProfile,
  updateWave,
  onRefreshProfile,
  onOpenLogin,
  onRefreshOverview,
  onSelectArenaDeck,
}: ArenaTabProps) {
  const [arenaMode, setArenaMode] = useState<"athletic" | "entertain">("athletic");
  const [decks, setDecks] = useState<DeckSummary[]>([]);
  const [selectedCategory, setSelectedCategory] = useState<string>("__ALL__");
  const [selectedDeck, setSelectedDeck] = useState<string>(overview.last_arena_deck ?? "");
  const [validation, setValidation] = useState<DeckValidationResult | null>(null);
  const deckInitRef = useRef(false);
  const historyScrollRef = useRef<HTMLDivElement | null>(null);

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
  const newKeySet = useMemo(
    () => new Set(updateWave.newMatchKeys),
    [updateWave.newMatchKeys]
  );

  useEffect(() => {
    if (updateWave.newMatchKeys.length > 0 && historyScrollRef.current) {
      historyScrollRef.current.scrollTo({ top: 0, behavior: "smooth" });
    }
  }, [updateWave.seq, updateWave.newMatchKeys.length]);

  const now = new Date();
  const currentYm = `${now.getFullYear()}-${String(now.getMonth() + 1).padStart(2, "0")}`;
  const isCurrentMonthTrend =
    Boolean(accountProfile?.trend.length) &&
    accountProfile!.trend.every((p) => p.time.startsWith(currentYm));
  const trendBadgeText = isCurrentMonthTrend
    ? `${now.getMonth() + 1} 月 · ${accountProfile!.trend.length} 场`
    : `近期 · ${accountProfile?.trend.length ?? 0} 场`;

  const categories = useMemo(() => {
    const named = new Set<string>();
    let hasRoot = false;
    for (const d of decks) {
      if (d.category) named.add(d.category);
      else hasRoot = true;
    }
    const sorted = Array.from(named).sort((a, b) => a.localeCompare(b, "zh-CN"));
    return { sorted, hasRoot };
  }, [decks]);

  const filteredDecks = useMemo(() => {
    if (selectedCategory === "__ALL__") return decks;
    if (selectedCategory === "__ROOT__") return decks.filter((d) => !d.category);
    return decks.filter((d) => d.category === selectedCategory);
  }, [decks, selectedCategory]);

  const commitDeckSelection = (relPath: string) => {
    setSelectedDeck(relPath);
    onSelectArenaDeck(relPath);
  };

  useEffect(() => {
    api
      .listLocalDecks()
      .then((list) => {
        setDecks(list);
        if (!deckInitRef.current && list.length > 0) {
          deckInitRef.current = true;
          const saved = list.find((d) => d.rel_path === overview.last_arena_deck);
          if (saved) {
            setSelectedCategory(saved.category || "__ROOT__");
            setSelectedDeck(saved.rel_path);
          } else if (list[0]) {
            setSelectedCategory(list[0].category || "__ROOT__");
            setSelectedDeck(list[0].rel_path);
            onSelectArenaDeck(list[0].rel_path);
          }
        }
      })
      .catch(() => {});
  }, [overview.last_arena_deck, onSelectArenaDeck]);

  const handleCategoryChange = (cat: string) => {
    setSelectedCategory(cat);
    const nextList =
      cat === "__ALL__"
        ? decks
        : cat === "__ROOT__"
        ? decks.filter((d) => !d.category)
        : decks.filter((d) => d.category === cat);
    if (nextList.length > 0 && !nextList.some((d) => d.rel_path === selectedDeck)) {
      commitDeckSelection(nextList[0].rel_path);
    } else if (nextList.length === 0) {
      commitDeckSelection("");
    }
  };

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
                竞技匹配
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

          <div className="deck-picker-row">
            <select
              className="select"
              value={selectedCategory}
              onChange={(e) => handleCategoryChange(e.target.value)}
              disabled={matching || decks.length === 0}
              aria-label="卡组分类"
            >
              <option value="__ALL__">全部分类</option>
              {categories.hasRoot && <option value="__ROOT__">未分类</option>}
              {categories.sorted.map((cat) => (
                <option key={cat} value={cat}>
                  {cat}
                </option>
              ))}
            </select>
            <select
              className="select"
              value={selectedDeck}
              onChange={(e) => commitDeckSelection(e.target.value)}
              disabled={matching}
              aria-label="选择卡组"
            >
              {filteredDecks.length === 0 && (
                <option value="">该分类下暂无卡组</option>
              )}
              {filteredDecks.map((d) => (
                <option key={d.rel_path} value={d.rel_path}>
                  {selectedCategory === "__ALL__" && d.category ? `[${d.category}] ` : ""}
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
              {isCurrentMonthTrend ? `${now.getMonth() + 1} 月 D.P. 走势` : "D.P. 走势"}
            </h2>
            {accountProfile && accountProfile.trend.length > 0 && (
              <span className="badge badge--cyan">{trendBadgeText}</span>
            )}
          </div>

          {!accountProfile ? (
            <div
              className="pt-chart-box"
              style={{
                alignItems: "center",
                justifyContent: "center",
                color: "var(--text-muted)",
                fontSize: 12,
                textAlign: "center",
              }}
            >
              {loadingAccountProfile ? "正在加载 D.P. 走势…" : "登录 MyCard 后展示当月 D.P. 走势。"}
            </div>
          ) : (
            <PtTrendChart
              points={accountProfile.trend}
              addedCount={updateWave.addedTrendCount}
              waveSeq={updateWave.seq}
            />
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
          <div ref={historyScrollRef} className="history-scroll">
            <div className="match-list">
              {recentMatches.map((rec) => {
                const isWin = rec.result === "胜利";
                const isLose = rec.result === "败北";
                const isEntering = newKeySet.has(rec.match_key);
                const cardCls = [
                  "match-card",
                  isWin
                    ? "match-card--win"
                    : isLose
                    ? "match-card--lose"
                    : "match-card--draw",
                  isEntering ? "match-card--entering" : "",
                  isEntering && isWin
                    ? "match-card--entering-win"
                    : isEntering && isLose
                    ? "match-card--entering-lose"
                    : "",
                ]
                  .filter(Boolean)
                  .join(" ");
                const hasDecks = Boolean(rec.my_deck_name || rec.opp_deck_name);
                const dpText = rec.has_delta
                  ? `D.P. ${rec.delta >= 0 ? `+${rec.delta.toFixed(1)}` : rec.delta.toFixed(1)}`
                  : null;
                const scoreText =
                  rec.my_score !== null && rec.opp_score !== null
                    ? `${rec.my_score}-${rec.opp_score}`
                    : null;

                return (
                  <article
                    key={isEntering ? `${rec.match_key}-w${updateWave.seq}` : rec.match_key}
                    className={cardCls}
                  >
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
                          className={`badge ${
                            isWin
                              ? "badge--emerald"
                              : isLose
                              ? "badge--crimson"
                              : "badge--cyan"
                          }`}
                          style={{ padding: "1px 7px", fontSize: 10.5, fontWeight: 700 }}
                        >
                          {isWin ? "WIN" : isLose ? "LOSE" : "DRAW"}
                        </span>
                        {rec.games.length > 0 && (
                          <button
                            className="btn btn--xs match-hand-btn"
                            onClick={() => setDetailTarget({ record: rec, gameIdx: 0 })}
                            title="查看双方起手与完整卡组"
                          >
                            <Hand size={11} />
                            起手
                          </button>
                        )}
                        <button
                          className="btn btn--xs match-icon-btn"
                          onClick={() => setEditTarget(rec)}
                          title="编辑卡组标签或修正小局"
                        >
                          <Pencil size={11} />
                        </button>
                      </div>
                    </div>

                    <div className="match-card__meta">
                      <div className="match-meta-row">
                        <span className="match-source-tag">{sourceTagLabel(rec.source)}</span>
                        {hasDecks && (
                          <span className="match-meta-text" title={rec.opponent}>
                            {rec.opponent}
                          </span>
                        )}
                        {scoreText && <span className="match-meta-score">{scoreText}</span>}
                        {dpText && (
                          <span
                            className={
                              rec.delta >= 0 ? "match-dp match-dp--pos" : "match-dp match-dp--neg"
                            }
                          >
                            {dpText}
                          </span>
                        )}
                      </div>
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
