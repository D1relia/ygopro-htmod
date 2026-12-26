import { useEffect, useMemo, useState } from "react";
import { X, Play, Download, ChevronDown, ChevronUp, Layers } from "lucide-react";
import { api } from "../api/tauri";
import type { CardPreviewInfo, EnrichedMatchRecord } from "../types/api";

interface MatchDetailModalProps {
  matchRecord: EnrichedMatchRecord;
  initialGameIdx?: number;
  canPlay: boolean;
  onClose: () => void;
}

function resultText(res: string): { label: string; cls: string } {
  if (res === "win") return { label: "胜", cls: "badge--emerald" };
  if (res === "lose") return { label: "负", cls: "badge--crimson" };
  if (res === "draw") return { label: "平", cls: "badge--cyan" };
  return { label: "待确认", cls: "badge--cyan" };
}

function groupDeckCounts(ids: number[]): { id: number; count: number }[] {
  const map = new Map<number, number>();
  for (const id of ids) {
    if (id > 0) map.set(id, (map.get(id) ?? 0) + 1);
  }
  return Array.from(map.entries()).map(([id, count]) => ({ id, count }));
}

export function MatchDetailModal({
  matchRecord,
  initialGameIdx = 0,
  canPlay,
  onClose,
}: MatchDetailModalProps) {
  const [gameIdx, setGameIdx] = useState(
    Math.min(initialGameIdx, Math.max(0, matchRecord.games.length - 1))
  );
  const [handPreviews, setHandPreviews] = useState<Map<number, CardPreviewInfo>>(new Map());
  const [deckNames, setDeckNames] = useState<Map<number, CardPreviewInfo>>(new Map());
  const [loadingHands, setLoadingHands] = useState(false);
  const [showDecks, setShowDecks] = useState(false);
  const [deckSide, setDeckSide] = useState<"opp" | "me">("opp");
  const [notice, setNotice] = useState<{ kind: "ok" | "error"; text: string } | null>(null);

  const activeGame = matchRecord.games[gameIdx] ?? null;

  useEffect(() => {
    if (!activeGame) return;
    const ids = [...activeGame.my_hand, ...activeGame.opp_hand];
    if (ids.length === 0) return;
    setLoadingHands(true);
    api
      .getCardsPreview(ids, true)
      .then((items) => {
        const next = new Map<number, CardPreviewInfo>();
        for (const item of items) next.set(item.id, item);
        setHandPreviews(next);
      })
      .catch(() => {})
      .finally(() => setLoadingHands(false));
  }, [activeGame]);

  useEffect(() => {
    if (!showDecks || !activeGame) return;
    const ids = [
      ...activeGame.my_main,
      ...activeGame.my_extra,
      ...activeGame.opp_main,
      ...activeGame.opp_extra,
    ];
    if (ids.length === 0) return;
    api
      .getCardsPreview(ids, false)
      .then((items) => {
        const next = new Map<number, CardPreviewInfo>();
        for (const item of items) next.set(item.id, item);
        setDeckNames(next);
      })
      .catch(() => {});
  }, [showDecks, activeGame]);

  const deckGrouped = useMemo(() => {
    if (!activeGame) return { main: [], extra: [] };
    const main = deckSide === "opp" ? activeGame.opp_main : activeGame.my_main;
    const extra = deckSide === "opp" ? activeGame.opp_extra : activeGame.my_extra;
    return {
      main: groupDeckCounts(main),
      extra: groupDeckCounts(extra),
    };
  }, [activeGame, deckSide]);

  const handleExportOppDeck = async () => {
    if (!activeGame) return;
    setNotice(null);
    const baseName = `${matchRecord.opp_deck_name || matchRecord.opponent}_G${activeGame.game_index}`;
    try {
      const saved = await api.exportMatchDeck(baseName, activeGame.opp_main, activeGame.opp_extra);
      setNotice({ kind: "ok", text: `已保存对手卡组至 userdata/deck/${saved}` });
    } catch (e) {
      setNotice({ kind: "error", text: String(e) });
    }
  };

  const renderHandRow = (title: string, badgeCls: string, cards: number[]) => (
    <div style={{ display: "flex", flexDirection: "column", gap: 6 }}>
      <div className="row-between">
        <span className={`badge ${badgeCls}`}>{title}</span>
        <span style={{ fontSize: 11.5, color: "var(--text-muted)" }}>{cards.length} 张</span>
      </div>
      {cards.length === 0 ? (
        <div
          style={{
            padding: "12px 10px",
            borderRadius: "var(--radius-sm)",
            background: "rgba(11, 17, 32, 0.5)",
            border: "1px solid var(--cyan-border-l5)",
            fontSize: 12,
            color: "var(--text-muted)",
            textAlign: "center",
          }}
        >
          该局暂无起手数据
        </div>
      ) : (
        <div className="hand-grid">
          {cards.map((cid, i) => {
            const info = handPreviews.get(cid);
            return (
              <div key={`${cid}-${i}`} className="hand-card" title={info?.name ?? `#${cid}`}>
                <div className="hand-card__art">
                  {info?.image_data_url ? (
                    <img src={info.image_data_url} alt={info.name} />
                  ) : (
                    <div className="hand-card__placeholder">
                      {loadingHands ? "…" : info?.type_label || `#${cid}`}
                    </div>
                  )}
                </div>
                <div className="hand-card__name">{info?.name ?? `#${cid}`}</div>
              </div>
            );
          })}
        </div>
      )}
    </div>
  );

  return (
    <div className="modal-backdrop" onClick={onClose}>
      <div className="modal-card modal-card--wide" onClick={(e) => e.stopPropagation()}>
        <div className="row-between" style={{ marginBottom: 10 }}>
          <div style={{ minWidth: 0 }}>
            <div className="row-gap" style={{ gap: 6 }}>
              <span className="match-deck--me" style={{ fontSize: 15 }}>
                {matchRecord.my_deck_name || "我方卡组"}
              </span>
              <span className="match-vs">VS</span>
              <span className="match-deck--opp" style={{ fontSize: 15 }}>
                {matchRecord.opp_deck_name || matchRecord.opponent}
              </span>
            </div>
            <div style={{ fontSize: 11.5, color: "var(--text-muted)", marginTop: 2 }}>
              {matchRecord.source === "replay_third_party"
                ? matchRecord.opponent
                : `对手：${matchRecord.opponent}`}
              {" · "}
              {matchRecord.time}
              {matchRecord.has_delta
                ? ` · D.P. ${matchRecord.delta >= 0 ? `+${matchRecord.delta.toFixed(1)}` : matchRecord.delta.toFixed(1)}`
                : ""}
            </div>
          </div>
          <button className="btn btn--xs" onClick={onClose} title="关闭">
            <X size={14} />
          </button>
        </div>

        <div className="row-between" style={{ marginBottom: 12, gap: 8 }}>
          <div className="tabs">
            {matchRecord.games.map((g, idx) => {
              const r = resultText(g.result);
              return (
                <button
                  key={idx}
                  className={`tab-btn ${idx === gameIdx ? "tab-btn--active" : ""}`}
                  onClick={() => {
                    setGameIdx(idx);
                    setNotice(null);
                  }}
                >
                  G{g.game_index} · {g.went_first ? "先攻" : "后攻"}
                  {g.result !== "unknown" ? ` (${r.label})` : ""}
                </button>
              );
            })}
          </div>

          <div className="row-gap" style={{ gap: 6 }}>
            {activeGame && activeGame.opp_main.length > 0 && (
              <button className="btn btn--xs" onClick={() => void handleExportOppDeck()}>
                <Download size={12} />
                保存对手卡组
              </button>
            )}
            {activeGame?.replay_file && (
              <button
                className="btn btn--primary btn--xs"
                disabled={!canPlay}
                onClick={() => api.launchReplayFile(activeGame.replay_file!).catch(() => {})}
              >
                <Play size={12} fill="currentColor" />
                播放录像
              </button>
            )}
          </div>
        </div>

        {notice && (
          <div className={`banner banner--${notice.kind}`} style={{ marginBottom: 10 }}>
            {notice.text}
          </div>
        )}

        {activeGame && (
          <div style={{ display: "flex", flexDirection: "column", gap: 12 }}>
            {renderHandRow(
              matchRecord.source === "replay_third_party"
                ? "P1 起手（先攻）"
                : `我方起手（${activeGame.went_first ? "先攻" : "后攻"}）`,
              "badge--cyan",
              activeGame.my_hand
            )}
            {renderHandRow(
              matchRecord.source === "replay_third_party"
                ? "P2 起手（后攻）"
                : `对手起手（${activeGame.went_first ? "后攻" : "先攻"}）`,
              "badge--crimson",
              activeGame.opp_hand
            )}

            {(activeGame.my_main.length > 0 || activeGame.opp_main.length > 0) && (
              <div
                style={{
                  borderTop: "1px solid var(--cyan-border-l5)",
                  paddingTop: 10,
                }}
              >
                <div className="row-between" style={{ marginBottom: showDecks ? 8 : 0 }}>
                  <button
                    className="btn btn--xs"
                    onClick={() => setShowDecks((v) => !v)}
                  >
                    <Layers size={12} />
                    {showDecks ? "收起完整卡组" : "查看本局完整卡组"}
                    {showDecks ? <ChevronUp size={12} /> : <ChevronDown size={12} />}
                  </button>
                  {showDecks && (
                    <div className="tabs">
                      <button
                        className={`tab-btn ${deckSide === "opp" ? "tab-btn--active" : ""}`}
                        style={{ padding: "3px 9px", fontSize: 11.5 }}
                        onClick={() => setDeckSide("opp")}
                      >
                        对手 ({activeGame.opp_main.length}/{activeGame.opp_extra.length})
                      </button>
                      <button
                        className={`tab-btn ${deckSide === "me" ? "tab-btn--active" : ""}`}
                        style={{ padding: "3px 9px", fontSize: 11.5 }}
                        onClick={() => setDeckSide("me")}
                      >
                        我方 ({activeGame.my_main.length}/{activeGame.my_extra.length})
                      </button>
                    </div>
                  )}
                </div>

                {showDecks && (
                  <div className="deck-preview-scroll">
                    <div className="deck-section-label">主卡组</div>
                    <div className="deck-chip-grid">
                      {deckGrouped.main.map(({ id, count }) => (
                        <span key={id} className="deck-chip" title={`#${id}`}>
                          <span className="deck-chip__name">
                            {deckNames.get(id)?.name ?? `#${id}`}
                          </span>
                          <span className="deck-chip__cnt">×{count}</span>
                        </span>
                      ))}
                    </div>
                    {deckGrouped.extra.length > 0 && (
                      <>
                        <div className="deck-section-label" style={{ marginTop: 8 }}>
                          额外卡组
                        </div>
                        <div className="deck-chip-grid">
                          {deckGrouped.extra.map(({ id, count }) => (
                            <span key={id} className="deck-chip" title={`#${id}`}>
                              <span className="deck-chip__name">
                                {deckNames.get(id)?.name ?? `#${id}`}
                              </span>
                              <span className="deck-chip__cnt">×{count}</span>
                            </span>
                          ))}
                        </div>
                      </>
                    )}
                  </div>
                )}
              </div>
            )}
          </div>
        )}
      </div>
    </div>
  );
}
