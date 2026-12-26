import { useEffect, useMemo, useState } from "react";
import { Dices, Play, RotateCcw, Search, ShieldAlert, Sparkles, X } from "lucide-react";
import { api } from "../api/tauri";
import type { CardPreviewInfo, DeckCardEntry, DeckSummary } from "../types/api";

interface CustomHandPracticeModalProps {
  decks: DeckSummary[];
  initialDeckRel: string;
  username: string;
  onClose: () => void;
  onLaunched: (pid: number, handtrapMode: boolean) => void;
}

const HANDTRAP_OPTIONS: { id: number; name: string; defaultOn: boolean }[] = [
  { id: 14558127, name: "灰流丽", defaultOn: true },
  { id: 10045474, name: "无限泡影", defaultOn: true },
  { id: 23434538, name: "增殖的G", defaultOn: false },
  { id: 24224830, name: "墓穴的指名者", defaultOn: false },
  { id: 27204311, name: "尼比鲁", defaultOn: false },
  { id: 97268402, name: "效果遮蒙者", defaultOn: false },
  { id: 94145021, name: "锁鸟", defaultOn: false },
];

export function CustomHandPracticeModal({
  decks,
  initialDeckRel,
  username,
  onClose,
  onLaunched,
}: CustomHandPracticeModalProps) {
  const [deckRel, setDeckRel] = useState<string>(() => {
    if (initialDeckRel && decks.some((d) => d.rel_path === initialDeckRel)) {
      return initialDeckRel;
    }
    return decks[0]?.rel_path ?? "";
  });
  const [cards, setCards] = useState<DeckCardEntry[]>([]);
  const [mainCount, setMainCount] = useState(0);
  const [previews, setPreviews] = useState<Record<number, CardPreviewInfo>>({});
  const [loading, setLoading] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const [search, setSearch] = useState("");
  const [selectedHand, setSelectedHand] = useState<number[]>([]);
  const [turn, setTurn] = useState<0 | 1 | 2>(0);
  const [handtrapMode, setHandtrapMode] = useState(false);
  const [selectedHandtraps, setSelectedHandtraps] = useState<number[]>(() =>
    HANDTRAP_OPTIONS.filter((h) => h.defaultOn).map((h) => h.id)
  );
  const [launching, setLaunching] = useState(false);

  useEffect(() => {
    if (!deckRel) {
      setCards([]);
      setMainCount(0);
      return;
    }
    let cancelled = false;
    setLoading(true);
    setError(null);
    setSelectedHand([]);

    api
      .getDeckCards(deckRel)
      .then(async (detail) => {
        if (cancelled) return;
        setCards(detail.main_cards);
        setMainCount(detail.main_count);
        const ids = detail.main_cards.map((c) => c.id);
        if (ids.length > 0) {
          try {
            const list = await api.getCardsPreview(ids, true);
            if (!cancelled) {
              const map: Record<number, CardPreviewInfo> = {};
              for (const item of list) {
                map[item.id] = item;
              }
              setPreviews(map);
            }
          } catch {
            // Card art preview is best-effort; names still work from CDB.
          }
        }
      })
      .catch((e) => {
        if (!cancelled) setError(String(e));
      })
      .finally(() => {
        if (!cancelled) setLoading(false);
      });

    return () => {
      cancelled = true;
    };
  }, [deckRel]);

  const cardNameMap = useMemo(() => {
    const m: Record<number, string> = {};
    for (const c of cards) m[c.id] = c.name;
    return m;
  }, [cards]);

  const selectedCountMap = useMemo(() => {
    const m: Record<number, number> = {};
    for (const id of selectedHand) {
      m[id] = (m[id] ?? 0) + 1;
    }
    return m;
  }, [selectedHand]);

  const filteredCards = useMemo(() => {
    const kw = search.trim().toLowerCase();
    if (!kw) return cards;
    return cards.filter(
      (c) => c.name.toLowerCase().includes(kw) || String(c.id).includes(kw)
    );
  }, [cards, search]);

  const handleAddCard = (entry: DeckCardEntry) => {
    if (selectedHand.length >= 5) return;
    const used = selectedCountMap[entry.id] ?? 0;
    if (used >= entry.count) return;
    setSelectedHand((prev) => [...prev, entry.id]);
  };

  const handleRemoveSlot = (index: number) => {
    setSelectedHand((prev) => prev.filter((_, i) => i !== index));
  };

  const handleRandomDraw = () => {
    const pool: number[] = [];
    for (const c of cards) {
      for (let i = 0; i < c.count; i += 1) {
        pool.push(c.id);
      }
    }
    for (let i = pool.length - 1; i > 0; i -= 1) {
      const j = Math.floor(Math.random() * (i + 1));
      [pool[i], pool[j]] = [pool[j], pool[i]];
    }
    setSelectedHand(pool.slice(0, 5));
  };

  const toggleHandtrap = (id: number) => {
    setSelectedHandtraps((prev) =>
      prev.includes(id) ? prev.filter((x) => x !== id) : [...prev, id]
    );
  };

  const handleLaunch = async () => {
    if (!deckRel) {
      setError("请先选择一个本地卡组。");
      return;
    }
    setLaunching(true);
    setError(null);
    try {
      const pid = await api.launchPracticeDuel({
        deckRel,
        turn,
        p0Hand: selectedHand,
        handtrapMode,
        handtraps: handtrapMode ? selectedHandtraps : [],
        username: username || "Player",
      });
      onLaunched(pid, handtrapMode);
      onClose();
    } catch (e) {
      setError(String(e));
    } finally {
      setLaunching(false);
    }
  };

  return (
    <div className="modal-backdrop" onClick={onClose}>
      <div
        className="modal-card practice-modal"
        onClick={(e) => e.stopPropagation()}
      >
        <div className="row-between" style={{ gap: 10, flexShrink: 0 }}>
          <h3 className="card-title" style={{ margin: 0, fontSize: 15 }}>
            <Sparkles size={16} color="var(--crimson)" />
            自选起手练习
          </h3>
          <button className="btn btn--ghost btn--xs" onClick={onClose} title="关闭">
            <X size={14} />
          </button>
        </div>

        {/* Deck picker & turn order */}
        <div className="practice-top-bar">
          <select
            className="select"
            style={{ flex: 1, minWidth: 160, minHeight: 32, fontSize: 12.5 }}
            value={deckRel}
            onChange={(e) => setDeckRel(e.target.value)}
          >
            {decks.length === 0 ? (
              <option value="">暂无本地卡组</option>
            ) : (
              decks.map((d) => (
                <option key={d.rel_path} value={d.rel_path}>
                  {d.name} ({d.main_count}/{d.extra_count}/{d.side_count})
                </option>
              ))
            )}
          </select>
          <div className="practice-seg" role="group" aria-label="先后攻">
            {(
              [
                [0, "先攻"],
                [1, "后攻"],
                [2, "随机"],
              ] as const
            ).map(([v, label]) => (
              <button
                key={v}
                type="button"
                className={`practice-seg__btn ${turn === v ? "is-active" : ""}`}
                onClick={() => setTurn(v)}
              >
                {label}
              </button>
            ))}
          </div>
        </div>

        {/* Opening hand 5 slots */}
        <div className="practice-hand-box">
          <div className="row-between" style={{ marginBottom: 6 }}>
            <span style={{ fontSize: 12, color: "var(--text-secondary)" }}>
              指定起手 ({selectedHand.length}/5) · 未填满的卡位将从剩余卡组随机抽取
            </span>
            <div style={{ display: "flex", gap: 6 }}>
              <button
                type="button"
                className="btn btn--ghost btn--xs"
                onClick={handleRandomDraw}
                disabled={cards.length === 0}
              >
                <Dices size={12} />
                随机试抽
              </button>
              <button
                type="button"
                className="btn btn--ghost btn--xs"
                onClick={() => setSelectedHand([])}
                disabled={selectedHand.length === 0}
              >
                <RotateCcw size={12} />
                清空
              </button>
            </div>
          </div>
          <div className="practice-slots">
            {[0, 1, 2, 3, 4].map((slotIdx) => {
              const cardId = selectedHand[slotIdx];
              const preview = cardId ? previews[cardId] : undefined;
              const name = cardId ? cardNameMap[cardId] || `#${cardId}` : "";
              return (
                <button
                  key={slotIdx}
                  type="button"
                  className={`practice-slot ${cardId ? "is-filled" : ""}`}
                  onClick={() => cardId && handleRemoveSlot(slotIdx)}
                  title={cardId ? `点击移除：${name}` : `空卡位 ${slotIdx + 1}（随机抽取）`}
                >
                  {cardId ? (
                    <>
                      {preview?.image_data_url ? (
                        <img
                          src={preview.image_data_url}
                          alt={name}
                          className="practice-slot__img"
                        />
                      ) : (
                        <span className="practice-slot__fallback">{name}</span>
                      )}
                      <span className="practice-slot__name">{name}</span>
                    </>
                  ) : (
                    <span className="practice-slot__empty">随机 #{slotIdx + 1}</span>
                  )}
                </button>
              );
            })}
          </div>
        </div>

        {/* Deck card pool */}
        <div className="practice-pool-wrap">
          <div className="row-between" style={{ marginBottom: 6, gap: 8, flexShrink: 0 }}>
            <span style={{ fontSize: 12, color: "var(--text-secondary)" }}>
              主卡组 ({mainCount} 张) · 点击卡片加入起手
            </span>
            <div className="practice-search">
              <Search size={13} color="var(--text-muted)" />
              <input
                type="text"
                placeholder="筛选卡名或卡号"
                value={search}
                onChange={(e) => setSearch(e.target.value)}
              />
            </div>
          </div>

          <div className="practice-pool">
            {loading ? (
              <div className="practice-empty">正在读取卡组明细…</div>
            ) : filteredCards.length === 0 ? (
              <div className="practice-empty">未找到匹配的卡片</div>
            ) : (
              filteredCards.map((entry) => {
                const used = selectedCountMap[entry.id] ?? 0;
                const remaining = entry.count - used;
                const disabled = selectedHand.length >= 5 || remaining <= 0;
                const preview = previews[entry.id];
                return (
                  <button
                    key={entry.id}
                    type="button"
                    className={`practice-card ${disabled ? "is-disabled" : ""}`}
                    onClick={() => handleAddCard(entry)}
                    disabled={disabled}
                    title={`${entry.name}（卡组投入 ${entry.count}，剩余可选 ${remaining}）`}
                  >
                    <div className="practice-card__art">
                      {preview?.image_data_url ? (
                        <img src={preview.image_data_url} alt={entry.name} loading="lazy" />
                      ) : (
                        <span>#{entry.id}</span>
                      )}
                      <span className="practice-card__badge">
                        {used > 0 ? `${remaining}/${entry.count}` : `×${entry.count}`}
                      </span>
                    </div>
                    <span className="practice-card__name">{entry.name}</span>
                  </button>
                );
              })
            )}
          </div>
        </div>

        {/* Bot mode selector */}
        <div className="practice-bot-box">
          <div className="row-between" style={{ gap: 8, flexWrap: "wrap" }}>
            <div className="practice-seg" role="group" aria-label="对手模式">
              <button
                type="button"
                className={`practice-seg__btn ${!handtrapMode ? "is-active" : ""}`}
                onClick={() => setHandtrapMode(false)}
              >
                纯空过木桩
              </button>
              <button
                type="button"
                className={`practice-seg__btn ${handtrapMode ? "is-active" : ""}`}
                onClick={() => setHandtrapMode(true)}
              >
                <ShieldAlert size={12} />
                手坑抗压（亮就给）
              </button>
            </div>
            <span style={{ fontSize: 11, color: "var(--text-muted)" }}>
              无限思考时间 · 结束后手动决定是否保存录像
            </span>
          </div>

          {handtrapMode && (
            <div className="practice-ht-chips">
              {HANDTRAP_OPTIONS.map((ht) => {
                const active = selectedHandtraps.includes(ht.id);
                return (
                  <button
                    key={ht.id}
                    type="button"
                    className={`practice-ht-chip ${active ? "is-active" : ""}`}
                    onClick={() => toggleHandtrap(ht.id)}
                  >
                    {ht.name}
                  </button>
                );
              })}
            </div>
          )}
        </div>

        {error && (
          <div className="banner banner--error" style={{ padding: "6px 10px", fontSize: 12 }}>
            {error}
          </div>
        )}

        <div className="row-between" style={{ gap: 8, flexShrink: 0 }}>
          <span style={{ fontSize: 11, color: "var(--text-muted)" }}>
            本地内置 NetServer 驱动，Windows / macOS 均可用
          </span>
          <div style={{ display: "flex", gap: 8 }}>
            <button type="button" className="btn btn--ghost" onClick={onClose}>
              取消
            </button>
            <button
              type="button"
              className="btn btn--crimson"
              disabled={launching || !deckRel}
              onClick={() => void handleLaunch()}
            >
              <Play size={14} />
              {launching ? "正在启动…" : "开始自选起手练习"}
            </button>
          </div>
        </div>
      </div>
    </div>
  );
}
