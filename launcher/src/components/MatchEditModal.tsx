import { useState } from "react";
import { X, Save } from "lucide-react";
import { api } from "../api/tauri";
import type { EnrichedMatchRecord } from "../types/api";

interface MatchEditModalProps {
  matchRecord: EnrichedMatchRecord;
  onClose: () => void;
  onSaved: () => Promise<void>;
}

const RESULT_CYCLE = ["win", "lose", "draw", "unknown"] as const;

function nextResult(cur: string): string {
  const idx = RESULT_CYCLE.indexOf(cur as (typeof RESULT_CYCLE)[number]);
  return RESULT_CYCLE[(idx + 1) % RESULT_CYCLE.length];
}

function resultLabel(res: string): string {
  if (res === "win") return "胜";
  if (res === "lose") return "负";
  if (res === "draw") return "平";
  return "待确认";
}

export function MatchEditModal({ matchRecord, onClose, onSaved }: MatchEditModalProps) {
  const [myDeck, setMyDeck] = useState(matchRecord.my_deck_name || "");
  const [oppDeck, setOppDeck] = useState(matchRecord.opp_deck_name || "");
  const [note, setNote] = useState(matchRecord.note || "");
  const [gameResults, setGameResults] = useState<string[]>(
    matchRecord.games.map((g) => g.result)
  );
  const [saving, setSaving] = useState(false);
  const [error, setError] = useState<string | null>(null);

  const handleSave = async () => {
    setSaving(true);
    setError(null);
    try {
      await api.saveMatchOverride(matchRecord.match_key, {
        my_deck_name: myDeck.trim() || null,
        opp_deck_name: oppDeck.trim() || null,
        game_results: gameResults.length > 0 ? gameResults : null,
        note: note.trim() || null,
        hidden: false,
      });
      await onSaved();
      onClose();
    } catch (e) {
      setError(String(e));
    } finally {
      setSaving(false);
    }
  };

  return (
    <div className="modal-backdrop" onClick={onClose}>
      <div className="modal-card" onClick={(e) => e.stopPropagation()}>
        <div className="row-between" style={{ marginBottom: 14 }}>
          <h3 className="card-title" style={{ margin: 0 }}>
            编辑对局标签
          </h3>
          <button className="btn btn--xs" onClick={onClose}>
            <X size={14} />
          </button>
        </div>

        <div style={{ display: "flex", flexDirection: "column", gap: 10 }}>
          <div className="field">
            <label className="field__label">我方卡组名称</label>
            <input
              className="input"
              value={myDeck}
              onChange={(e) => setMyDeck(e.target.value)}
              placeholder="例如：奥艺+狱神"
            />
          </div>

          <div className="field">
            <label className="field__label">对手卡组名称（对手：{matchRecord.opponent}）</label>
            <input
              className="input"
              value={oppDeck}
              onChange={(e) => setOppDeck(e.target.value)}
              placeholder="例如：星宿 / 耀圣 / 太阳神"
            />
          </div>

          {matchRecord.games.length > 0 && (
            <div className="field">
              <label className="field__label">小局胜负修正（点击切换）</label>
              <div className="match-games-grid">
                {matchRecord.games.map((g, idx) => {
                  const res = gameResults[idx] ?? g.result;
                  return (
                    <button
                      key={idx}
                      type="button"
                      className="match-game-tile"
                      onClick={() =>
                        setGameResults((prev) =>
                          prev.map((v, i) => (i === idx ? nextResult(v) : v))
                        )
                      }
                    >
                      <span className="match-game-tile__top">
                        G{g.game_index} · {g.went_first ? "先攻" : "后攻"}
                      </span>
                      <span
                        className={`match-game-tile__res ${
                          res === "win"
                            ? "match-game-tile__res--win"
                            : res === "lose"
                            ? "match-game-tile__res--lose"
                            : ""
                        }`}
                      >
                        {resultLabel(res)}
                      </span>
                    </button>
                  );
                })}
              </div>
            </div>
          )}

          <div className="field">
            <label className="field__label">备注（可选）</label>
            <input
              className="input"
              value={note}
              onChange={(e) => setNote(e.target.value)}
              placeholder="例如：G3 卡手 / 换备思路"
            />
          </div>

          {error && <div className="banner banner--error">{error}</div>}

          <div className="row-between" style={{ marginTop: 4 }}>
            <button className="btn" onClick={onClose} disabled={saving}>
              取消
            </button>
            <button className="btn btn--primary" onClick={() => void handleSave()} disabled={saving}>
              <Save size={14} />
              {saving ? "保存中…" : "保存"}
            </button>
          </div>
        </div>
      </div>
    </div>
  );
}
