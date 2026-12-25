import { useEffect, useMemo, useState } from "react";
import {
  Layers,
  Film,
  RefreshCw,
  CheckCircle2,
  AlertCircle,
  Trash2,
  CheckSquare,
  X,
} from "lucide-react";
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

const ALL_CAT = "__ALL__";
const UNCATEGORIZED = "__NONE__";

export function DecksReplaysTab({ overview, onRefreshOverview }: DecksReplaysTabProps) {
  const [decks, setDecks] = useState<DeckSummary[]>([]);
  const [selectedCategory, setSelectedCategory] = useState<string>(ALL_CAT);
  const [deckFilter, setDeckFilter] = useState("");
  const [selectedDeck, setSelectedDeck] = useState<string>("");
  const [selectedLflist, setSelectedLflist] = useState<string>("");
  const [validation, setValidation] = useState<DeckValidationResult | null>(null);

  const [deckSelectMode, setDeckSelectMode] = useState(false);
  const [checkedDecks, setCheckedDecks] = useState<Set<string>>(new Set());

  const [replays, setReplays] = useState<ReplaySummary[]>([]);
  const [replayFilter, setReplayFilter] = useState("");
  const [replaySelectMode, setReplaySelectMode] = useState(false);
  const [checkedReplays, setCheckedReplays] = useState<Set<string>>(new Set());

  const [deleting, setDeleting] = useState(false);
  const [notice, setNotice] = useState<{ kind: "ok" | "error"; text: string } | null>(null);

  const canPlay = overview.kernel_ready && overview.resources_ready;

  const loadAll = async () => {
    try {
      const [dList, rList] = await Promise.all([api.listLocalDecks(), api.listLocalReplays()]);
      setDecks(dList);
      setReplays(rList);
      setSelectedDeck((prev) => {
        if (prev && dList.some((d) => d.rel_path === prev)) return prev;
        return dList[0]?.rel_path ?? "";
      });
      setCheckedDecks((prev) => {
        const valid = new Set(dList.map((d) => d.rel_path));
        return new Set(Array.from(prev).filter((k) => valid.has(k)));
      });
      setCheckedReplays((prev) => {
        const valid = new Set(rList.map((r) => r.file_name));
        return new Set(Array.from(prev).filter((k) => valid.has(k)));
      });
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

  const categories = useMemo(() => {
    const set = new Set<string>();
    let hasUncategorized = false;
    for (const d of decks) {
      if (d.category) set.add(d.category);
      else hasUncategorized = true;
    }
    return {
      list: Array.from(set).sort((a, b) => a.localeCompare(b, "zh-CN")),
      hasUncategorized,
    };
  }, [decks]);

  useEffect(() => {
    if (selectedCategory === ALL_CAT) return;
    if (selectedCategory === UNCATEGORIZED && !categories.hasUncategorized) {
      setSelectedCategory(ALL_CAT);
      return;
    }
    if (selectedCategory !== UNCATEGORIZED && !categories.list.includes(selectedCategory)) {
      setSelectedCategory(ALL_CAT);
    }
  }, [categories, selectedCategory]);

  const filteredDecks = useMemo(() => {
    const q = deckFilter.trim().toLowerCase();
    return decks.filter((d) => {
      if (selectedCategory === UNCATEGORIZED && d.category) return false;
      if (
        selectedCategory !== ALL_CAT &&
        selectedCategory !== UNCATEGORIZED &&
        d.category !== selectedCategory
      ) {
        return false;
      }
      if (!q) return true;
      return (
        d.name.toLowerCase().includes(q) ||
        d.category.toLowerCase().includes(q)
      );
    });
  }, [decks, selectedCategory, deckFilter]);

  const filteredReplays = useMemo(() => {
    const q = replayFilter.trim().toLowerCase();
    if (!q) return replays;
    return replays.filter((r) => r.name.toLowerCase().includes(q));
  }, [replays, replayFilter]);

  const allFilteredDecksChecked =
    filteredDecks.length > 0 && filteredDecks.every((d) => checkedDecks.has(d.rel_path));
  const allFilteredReplaysChecked =
    filteredReplays.length > 0 && filteredReplays.every((r) => checkedReplays.has(r.file_name));

  const toggleDeckCheck = (relPath: string) => {
    setCheckedDecks((prev) => {
      const next = new Set(prev);
      if (next.has(relPath)) next.delete(relPath);
      else next.add(relPath);
      return next;
    });
  };

  const toggleReplayCheck = (fileName: string) => {
    setCheckedReplays((prev) => {
      const next = new Set(prev);
      if (next.has(fileName)) next.delete(fileName);
      else next.add(fileName);
      return next;
    });
  };

  const toggleSelectAllDecks = () => {
    setCheckedDecks((prev) => {
      const next = new Set(prev);
      if (allFilteredDecksChecked) {
        for (const d of filteredDecks) next.delete(d.rel_path);
      } else {
        for (const d of filteredDecks) next.add(d.rel_path);
      }
      return next;
    });
  };

  const toggleSelectAllReplays = () => {
    setCheckedReplays((prev) => {
      const next = new Set(prev);
      if (allFilteredReplaysChecked) {
        for (const r of filteredReplays) next.delete(r.file_name);
      } else {
        for (const r of filteredReplays) next.add(r.file_name);
      }
      return next;
    });
  };

  const handleDeleteSelectedDecks = async () => {
    const targets = Array.from(checkedDecks);
    if (targets.length === 0) return;
    if (!window.confirm(`确定删除选中的 ${targets.length} 套本地卡组吗？此操作不可撤销。`)) {
      return;
    }
    setDeleting(true);
    setNotice(null);
    try {
      const count = await api.deleteLocalDecks(targets);
      setNotice({ kind: "ok", text: `已删除 ${count} 套本地卡组` });
      setCheckedDecks(new Set());
      setDeckSelectMode(false);
      await loadAll();
    } catch (e) {
      setNotice({ kind: "error", text: String(e) });
    } finally {
      setDeleting(false);
    }
  };

  const handleDeleteSelectedReplays = async () => {
    const targets = Array.from(checkedReplays);
    if (targets.length === 0) return;
    if (!window.confirm(`确定删除选中的 ${targets.length} 个本地录像吗？此操作不可撤销。`)) {
      return;
    }
    setDeleting(true);
    setNotice(null);
    try {
      const count = await api.deleteLocalReplays(targets);
      setNotice({ kind: "ok", text: `已删除 ${count} 个本地录像` });
      setCheckedReplays(new Set());
      setReplaySelectMode(false);
      await loadAll();
    } catch (e) {
      setNotice({ kind: "error", text: String(e) });
    } finally {
      setDeleting(false);
    }
  };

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
    <div className="dr-root">
      <div className="dr-split">
        <section className="glass-card dr-panel">
          <div className="row-between" style={{ gap: 6, flexShrink: 0 }}>
            <h2 className="card-title" style={{ margin: 0, fontSize: 14.5 }}>
              <Layers size={15} color="#38BDF8" />
              本地卡组 ({filteredDecks.length})
            </h2>
            <div className="row-gap" style={{ gap: 5 }}>
              <button
                className="btn btn--xs"
                onClick={() => void loadAll()}
                title="刷新列表"
              >
                <RefreshCw size={12} />
              </button>
              <button
                className={`btn btn--xs ${deckSelectMode ? "btn--danger" : ""}`}
                onClick={() => {
                  setDeckSelectMode((v) => !v);
                  if (deckSelectMode) setCheckedDecks(new Set());
                }}
                disabled={decks.length === 0}
              >
                {deckSelectMode ? <X size={12} /> : <CheckSquare size={12} />}
                {deckSelectMode ? "退出多选" : "多选"}
              </button>
              <button
                className="btn btn--primary btn--xs"
                style={{ padding: "4px 10px" }}
                disabled={!canPlay}
                onClick={() => void handleEditDeck(selectedDeck || undefined)}
              >
                编辑卡组
              </button>
            </div>
          </div>

          <div className="dr-filter-row">
            <select
              className="select"
              style={{ width: 122, minHeight: 34, padding: "4px 26px 4px 8px", fontSize: 12, flexShrink: 0 }}
              value={selectedCategory}
              onChange={(e) => setSelectedCategory(e.target.value)}
            >
              <option value={ALL_CAT}>全部分类</option>
              {categories.hasUncategorized && <option value={UNCATEGORIZED}>未分类</option>}
              {categories.list.map((cat) => (
                <option key={cat} value={cat}>
                  {cat}
                </option>
              ))}
            </select>
            <input
              className="input"
              style={{ minHeight: 34, padding: "4px 10px", fontSize: 12.5, flex: 1, minWidth: 0 }}
              value={deckFilter}
              onChange={(e) => setDeckFilter(e.target.value)}
              placeholder="搜索卡组名"
            />
          </div>

          {deckSelectMode && (
            <div className="dr-bulk-bar">
              <label className="checkbox-label" style={{ fontSize: 12 }}>
                <input
                  type="checkbox"
                  checked={allFilteredDecksChecked}
                  onChange={toggleSelectAllDecks}
                />
                全选当前 ({checkedDecks.size})
              </label>
              <button
                className="btn btn--danger btn--xs"
                disabled={checkedDecks.size === 0 || deleting}
                onClick={() => void handleDeleteSelectedDecks()}
              >
                <Trash2 size={12} />
                删除所选 ({checkedDecks.size})
              </button>
            </div>
          )}

          <div className="dr-scroll">
            {filteredDecks.length === 0 ? (
              <div style={{ fontSize: 12, color: "var(--text-muted)", padding: "12px 2px" }}>
                未找到卡组
              </div>
            ) : (
              filteredDecks.map((d) => {
                const isChecked = checkedDecks.has(d.rel_path);
                return (
                  <div
                    key={d.rel_path}
                    className={`list-item dr-item ${
                      !deckSelectMode && selectedDeck === d.rel_path ? "list-item--active" : ""
                    } ${deckSelectMode && isChecked ? "list-item--active" : ""}`}
                    style={{ cursor: "pointer" }}
                    onClick={() => {
                      if (deckSelectMode) {
                        toggleDeckCheck(d.rel_path);
                      } else {
                        setSelectedDeck(d.rel_path);
                      }
                    }}
                    onDoubleClick={() => {
                      if (!deckSelectMode && canPlay) void handleEditDeck(d.rel_path);
                    }}
                  >
                    <div className="row-gap" style={{ gap: 8, minWidth: 0, flexWrap: "nowrap" }}>
                      {deckSelectMode && (
                        <input
                          type="checkbox"
                          className="dr-item__check"
                          checked={isChecked}
                          onChange={() => toggleDeckCheck(d.rel_path)}
                          onClick={(e) => e.stopPropagation()}
                        />
                      )}
                      <div style={{ minWidth: 0 }}>
                        <div className="list-item__title">{d.name}</div>
                        <div className="list-item__meta">
                          {d.category ? `[${d.category}] · ` : ""}
                          {d.main_count} / {d.extra_count} / {d.side_count}
                        </div>
                      </div>
                    </div>
                  </div>
                );
              })
            )}
          </div>

          {validation && (
            <div className="sub-panel dr-validation">
              <div className="row-between" style={{ marginBottom: 5, gap: 8 }}>
                <span style={{ fontSize: 12, color: "var(--text-secondary)" }}>禁卡表校验</span>
                <select
                  className="select"
                  style={{ width: 158, minHeight: 28, padding: "2px 24px 2px 8px", fontSize: 11.5 }}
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
                <div className="issue-list" style={{ maxHeight: 74 }}>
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

        <section className="glass-card dr-panel">
          <div className="row-between" style={{ gap: 6, flexShrink: 0 }}>
            <h2 className="card-title" style={{ margin: 0, fontSize: 14.5 }}>
              <Film size={15} color="#38BDF8" />
              本地录像 ({filteredReplays.length})
            </h2>
            <div className="row-gap" style={{ gap: 5 }}>
              <button
                className="btn btn--xs"
                onClick={() => void loadAll()}
                title="刷新列表"
              >
                <RefreshCw size={12} />
              </button>
              <button
                className={`btn btn--xs ${replaySelectMode ? "btn--danger" : ""}`}
                onClick={() => {
                  setReplaySelectMode((v) => !v);
                  if (replaySelectMode) setCheckedReplays(new Set());
                }}
                disabled={replays.length === 0}
              >
                {replaySelectMode ? <X size={12} /> : <CheckSquare size={12} />}
                {replaySelectMode ? "退出多选" : "多选"}
              </button>
              <button
                className="btn btn--xs"
                disabled={!canPlay}
                onClick={() => void handlePlayReplay()}
              >
                录像模式
              </button>
            </div>
          </div>

          <div className="dr-filter-row">
            <input
              className="input"
              style={{ minHeight: 34, padding: "4px 10px", fontSize: 12.5, flex: 1, minWidth: 0 }}
              value={replayFilter}
              onChange={(e) => setReplayFilter(e.target.value)}
              placeholder="搜索录像文件名"
            />
          </div>

          {replaySelectMode && (
            <div className="dr-bulk-bar">
              <label className="checkbox-label" style={{ fontSize: 12 }}>
                <input
                  type="checkbox"
                  checked={allFilteredReplaysChecked}
                  onChange={toggleSelectAllReplays}
                />
                全选当前 ({checkedReplays.size})
              </label>
              <button
                className="btn btn--danger btn--xs"
                disabled={checkedReplays.size === 0 || deleting}
                onClick={() => void handleDeleteSelectedReplays()}
              >
                <Trash2 size={12} />
                删除所选 ({checkedReplays.size})
              </button>
            </div>
          )}

          <div className="dr-scroll">
            {filteredReplays.length === 0 ? (
              <div style={{ fontSize: 12, color: "var(--text-muted)", padding: "12px 2px" }}>
                未找到录像
              </div>
            ) : (
              filteredReplays.map((r) => {
                const isChecked = checkedReplays.has(r.file_name);
                return (
                  <div
                    key={r.file_name}
                    className={`list-item dr-item ${
                      replaySelectMode && isChecked ? "list-item--active" : ""
                    }`}
                    style={{ cursor: replaySelectMode ? "pointer" : "default" }}
                    onClick={() => {
                      if (replaySelectMode) toggleReplayCheck(r.file_name);
                    }}
                  >
                    <div className="row-gap" style={{ gap: 8, minWidth: 0, flexWrap: "nowrap" }}>
                      {replaySelectMode && (
                        <input
                          type="checkbox"
                          className="dr-item__check"
                          checked={isChecked}
                          onChange={() => toggleReplayCheck(r.file_name)}
                          onClick={(e) => e.stopPropagation()}
                        />
                      )}
                      <div style={{ minWidth: 0 }}>
                        <div className="list-item__title">{r.name}</div>
                        <div className="list-item__meta">
                          {r.modified_at} · {formatBytes(r.size_bytes)}
                        </div>
                      </div>
                    </div>
                    {!replaySelectMode && (
                      <button
                        className="btn btn--primary btn--xs"
                        style={{ flexShrink: 0, padding: "4px 10px" }}
                        disabled={!canPlay}
                        onClick={() => void handlePlayReplay(r.file_name)}
                      >
                        播放
                      </button>
                    )}
                  </div>
                );
              })
            )}
          </div>
        </section>
      </div>

      {notice && (
        <div
          className={`banner banner--${notice.kind} row-between`}
          style={{ padding: "6px 12px", fontSize: 12, flexShrink: 0 }}
        >
          <span>{notice.text}</span>
          <button
            className="btn btn--xs"
            style={{ padding: "1px 6px" }}
            onClick={() => setNotice(null)}
          >
            <X size={11} />
          </button>
        </div>
      )}
    </div>
  );
}
