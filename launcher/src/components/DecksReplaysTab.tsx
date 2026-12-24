import { useEffect, useMemo, useState } from "react";
import { Layers, Film, RefreshCw, CheckCircle2, AlertCircle } from "lucide-react";
import { api, formatBytes } from "../api/tauri";
import type {
  AppOverview,
  DeckSummary,
  DeckValidationResult,
  ReplaySummary,
} from "../types/api";

interface DecksReplaysTabProps {
  overview: AppOverview;
  onRefreshOverview: () => Promise<void>;
}

export function DecksReplaysTab({ overview, onRefreshOverview }: DecksReplaysTabProps) {
  const [decks, setDecks] = useState<DeckSummary[]>([]);
  const [deckFilter, setDeckFilter] = useState("");
  const [selectedDeck, setSelectedDeck] = useState<string>("");
  const [selectedLflist, setSelectedLflist] = useState<string>("");
  const [validation, setValidation] = useState<DeckValidationResult | null>(null);

  const [replays, setReplays] = useState<ReplaySummary[]>([]);
  const [replayFilter, setReplayFilter] = useState("");
  const [notice, setNotice] = useState<{ kind: "ok" | "error"; text: string } | null>(null);

  const canPlay = overview.kernel_ready && overview.resources_ready;

  const loadAll = async () => {
    try {
      const [dList, rList] = await Promise.all([api.listLocalDecks(), api.listLocalReplays()]);
      setDecks(dList);
      setReplays(rList);
      if (!selectedDeck && dList[0]) {
        setSelectedDeck(dList[0].rel_path);
      }
    } catch (e) {
      setNotice({ kind: "error", text: String(e) });
    }
  };

  useEffect(() => {
    void loadAll();
  }, []);

  useEffect(() => {
    if (!selectedDeck || !overview.resources_ready) {
      setValidation(null);
      return;
    }
    api
      .validateDeck(selectedDeck, selectedLflist || undefined)
      .then((res) => {
        setValidation(res);
        if (!selectedLflist && res.lflist_title) {
          setSelectedLflist(res.lflist_title);
        }
      })
      .catch(() => setValidation(null));
  }, [selectedDeck, selectedLflist, overview.resources_ready]);

  const filteredDecks = useMemo(() => {
    const q = deckFilter.trim().toLowerCase();
    if (!q) return decks;
    return decks.filter(
      (d) =>
        d.name.toLowerCase().includes(q) ||
        d.category.toLowerCase().includes(q)
    );
  }, [decks, deckFilter]);

  const filteredReplays = useMemo(() => {
    const q = replayFilter.trim().toLowerCase();
    if (!q) return replays;
    return replays.filter((r) => r.name.toLowerCase().includes(q));
  }, [replays, replayFilter]);

  const handleEditDeck = async (relPath?: string) => {
    setNotice(null);
    try {
      const pid = await api.launchDeckFile(relPath);
      setNotice({ kind: "ok", text: `已打开卡组编辑器（PID: ${pid}）` });
      await onRefreshOverview();
    } catch (e) {
      setNotice({ kind: "error", text: String(e) });
    }
  };

  const handlePlayReplay = async (fileName?: string) => {
    setNotice(null);
    try {
      const pid = await api.launchReplayFile(fileName);
      setNotice({ kind: "ok", text: `已打开录像回放（PID: ${pid}）` });
      await onRefreshOverview();
    } catch (e) {
      setNotice({ kind: "error", text: String(e) });
    }
  };

  return (
    <div style={{ display: "flex", flexDirection: "column", gap: 12 }}>
      <div className="grid-2" style={{ alignItems: "start" }}>
        <section className="glass-card">
          <div className="row-between" style={{ marginBottom: 8 }}>
            <h2 className="card-title" style={{ margin: 0 }}>
              <Layers size={15} color="#38BDF8" />
              本地卡组 ({filteredDecks.length})
            </h2>
            <div className="row-gap">
              <button className="btn" style={{ padding: "4px 8px" }} onClick={() => void loadAll()}>
                <RefreshCw size={13} />
              </button>
              <button
                className="btn btn--primary"
                style={{ padding: "4px 10px", fontSize: 12 }}
                disabled={!canPlay}
                onClick={() => void handleEditDeck(selectedDeck || undefined)}
              >
                编辑卡组
              </button>
            </div>
          </div>

          <input
            className="input"
            style={{ marginBottom: 8, padding: "6px 10px" }}
            value={deckFilter}
            onChange={(e) => setDeckFilter(e.target.value)}
            placeholder="搜索卡组名或分类"
          />

          <div className="scroll-list" style={{ maxHeight: 230, marginBottom: 10 }}>
            {filteredDecks.length === 0 ? (
              <div style={{ fontSize: 12, color: "var(--text-muted)" }}>未找到卡组</div>
            ) : (
              filteredDecks.map((d) => (
                <div
                  key={d.rel_path}
                  className={`list-item ${selectedDeck === d.rel_path ? "list-item--active" : ""}`}
                  style={{ cursor: "pointer" }}
                  onClick={() => setSelectedDeck(d.rel_path)}
                  onDoubleClick={() => {
                    if (canPlay) void handleEditDeck(d.rel_path);
                  }}
                >
                  <div style={{ minWidth: 0 }}>
                    <div className="list-item__title">{d.name}</div>
                    <div className="list-item__meta">
                      {d.category ? `[${d.category}] · ` : ""}
                      {d.main_count} / {d.extra_count} / {d.side_count}
                    </div>
                  </div>
                </div>
              ))
            )}
          </div>

          {validation && (
            <div className="sub-panel">
              <div className="row-between" style={{ marginBottom: 6 }}>
                <span style={{ fontSize: 12, color: "var(--text-secondary)" }}>禁卡表校验</span>
                <select
                  className="select"
                  style={{ width: 170, padding: "3px 8px", fontSize: 11.5 }}
                  value={selectedLflist}
                  onChange={(e) => setSelectedLflist(e.target.value)}
                >
                  {validation.available_lflists.map((t) => (
                    <option key={t} value={t}>
                      {t}
                    </option>
                  ))}
                </select>
              </div>
              {validation.valid ? (
                <span className="badge badge--emerald">
                  <CheckCircle2 size={12} /> 合法卡组
                </span>
              ) : (
                <div className="issue-list">
                  {validation.issues.map((iss, idx) => (
                    <div key={idx} className="issue-item">
                      <AlertCircle size={12} style={{ verticalAlign: "middle", marginRight: 5 }} />
                      {iss.message}
                    </div>
                  ))}
                </div>
              )}
            </div>
          )}
        </section>

        <section className="glass-card">
          <div className="row-between" style={{ marginBottom: 8 }}>
            <h2 className="card-title" style={{ margin: 0 }}>
              <Film size={15} color="#38BDF8" />
              本地录像 ({filteredReplays.length})
            </h2>
            <button
              className="btn"
              style={{ padding: "4px 10px", fontSize: 12 }}
              disabled={!canPlay}
              onClick={() => void handlePlayReplay()}
            >
              打开录像模式
            </button>
          </div>

          <input
            className="input"
            style={{ marginBottom: 8, padding: "6px 10px" }}
            value={replayFilter}
            onChange={(e) => setReplayFilter(e.target.value)}
            placeholder="搜索录像文件名"
          />

          <div className="scroll-list" style={{ maxHeight: 330 }}>
            {filteredReplays.length === 0 ? (
              <div style={{ fontSize: 12, color: "var(--text-muted)" }}>未找到录像</div>
            ) : (
              filteredReplays.map((r) => (
                <div key={r.file_name} className="list-item">
                  <div style={{ minWidth: 0 }}>
                    <div className="list-item__title">{r.name}</div>
                    <div className="list-item__meta">
                      {r.modified_at} · {formatBytes(r.size_bytes)}
                    </div>
                  </div>
                  <button
                    className="btn btn--primary"
                    style={{ flexShrink: 0, padding: "4px 10px", fontSize: 12 }}
                    disabled={!canPlay}
                    onClick={() => void handlePlayReplay(r.file_name)}
                  >
                    播放
                  </button>
                </div>
              ))
            )}
          </div>
        </section>
      </div>

      {notice && <div className={`banner banner--${notice.kind}`}>{notice.text}</div>}
    </div>
  );
}
