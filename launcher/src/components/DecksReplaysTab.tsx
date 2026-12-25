import { useEffect, useMemo, useState } from "react";
import {
  Layers,
  Film,
  RefreshCw,
  CheckCircle2,
  AlertCircle,
  Trash2,
  Settings2,
  FolderCog,
  FolderPlus,
  FolderInput,
  Pencil,
  Check,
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
  const [dirCategories, setDirCategories] = useState<string[]>([]);
  const [selectedCategory, setSelectedCategory] = useState<string>(ALL_CAT);
  const [deckFilter, setDeckFilter] = useState("");
  const [selectedDeck, setSelectedDeck] = useState<string>("");
  const [selectedLflist, setSelectedLflist] = useState<string>("");
  const [validation, setValidation] = useState<DeckValidationResult | null>(null);

  const [deckManageMode, setDeckManageMode] = useState(false);
  const [checkedDecks, setCheckedDecks] = useState<Set<string>>(new Set());
  const [moveTargetCat, setMoveTargetCat] = useState<string>(UNCATEGORIZED);

  const [showCatModal, setShowCatModal] = useState(false);
  const [newCatName, setNewCatName] = useState("");
  const [editingCat, setEditingCat] = useState<string | null>(null);
  const [editingCatValue, setEditingCatValue] = useState("");
  const [catBusy, setCatBusy] = useState(false);
  const [catNotice, setCatNotice] = useState<{ kind: "ok" | "error"; text: string } | null>(null);

  const [replays, setReplays] = useState<ReplaySummary[]>([]);
  const [replayFilter, setReplayFilter] = useState("");
  const [replayManageMode, setReplayManageMode] = useState(false);
  const [checkedReplays, setCheckedReplays] = useState<Set<string>>(new Set());

  const [busy, setBusy] = useState(false);
  const [notice, setNotice] = useState<{ kind: "ok" | "error"; text: string } | null>(null);

  const canPlay = overview.kernel_ready && overview.resources_ready;

  const loadAll = async () => {
    try {
      const [dList, rList, cList] = await Promise.all([
        api.listLocalDecks(),
        api.listLocalReplays(),
        api.listDeckCategories(),
      ]);
      setDecks(dList);
      setReplays(rList);
      setDirCategories(cList);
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
    const set = new Set<string>(dirCategories);
    let hasUncategorized = false;
    const counts = new Map<string, number>();
    for (const d of decks) {
      if (d.category) {
        set.add(d.category);
        counts.set(d.category, (counts.get(d.category) ?? 0) + 1);
      } else {
        hasUncategorized = true;
      }
    }
    return {
      list: Array.from(set).sort((a, b) => a.localeCompare(b, "zh-CN")),
      hasUncategorized,
      counts,
    };
  }, [decks, dirCategories]);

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
    setBusy(true);
    setNotice(null);
    try {
      const count = await api.deleteLocalDecks(targets);
      setNotice({ kind: "ok", text: `已删除 ${count} 套本地卡组` });
      setCheckedDecks(new Set());
      setDeckManageMode(false);
      await loadAll();
    } catch (e) {
      setNotice({ kind: "error", text: String(e) });
    } finally {
      setBusy(false);
    }
  };

  const handleMoveSelectedDecks = async () => {
    const targets = Array.from(checkedDecks);
    if (targets.length === 0) return;
    const cat = moveTargetCat === UNCATEGORIZED ? null : moveTargetCat;
    setBusy(true);
    setNotice(null);
    try {
      const count = await api.moveDecksToCategory(targets, cat);
      setNotice({
        kind: "ok",
        text: `已将 ${count} 套卡组移动至「${cat ?? "未分类"}」`,
      });
      setCheckedDecks(new Set());
      await loadAll();
    } catch (e) {
      setNotice({ kind: "error", text: String(e) });
    } finally {
      setBusy(false);
    }
  };

  const handleCreateCategory = async () => {
    const trimmed = newCatName.trim();
    if (!trimmed) return;
    setCatBusy(true);
    setCatNotice(null);
    try {
      const created = await api.createDeckCategory(trimmed);
      setNewCatName("");
      setCatNotice({ kind: "ok", text: `已新建分类「${created}」` });
      await loadAll();
    } catch (e) {
      setCatNotice({ kind: "error", text: String(e) });
    } finally {
      setCatBusy(false);
    }
  };

  const handleRenameCategory = async (oldName: string) => {
    const next = editingCatValue.trim();
    if (!next) return;
    setCatBusy(true);
    setCatNotice(null);
    try {
      const renamed = await api.renameDeckCategory(oldName, next);
      setEditingCat(null);
      setEditingCatValue("");
      if (selectedCategory === oldName) setSelectedCategory(renamed);
      setCatNotice({ kind: "ok", text: `已重命名为「${renamed}」` });
      await loadAll();
    } catch (e) {
      setCatNotice({ kind: "error", text: String(e) });
    } finally {
      setCatBusy(false);
    }
  };

  const handleDeleteCategory = async (name: string) => {
    const cnt = categories.counts.get(name) ?? 0;
    const tip =
      cnt > 0
        ? `确定删除分类「${name}」吗？其中的 ${cnt} 套卡组将安全移回「未分类」。`
        : `确定删除空分类「${name}」吗？`;
    if (!window.confirm(tip)) return;
    setCatBusy(true);
    setCatNotice(null);
    try {
      const moved = await api.deleteDeckCategory(name);
      if (selectedCategory === name) setSelectedCategory(ALL_CAT);
      setCatNotice({
        kind: "ok",
        text:
          moved > 0
            ? `已删除分类「${name}」，${moved} 套卡组已移回未分类`
            : `已删除空分类「${name}」`,
      });
      await loadAll();
    } catch (e) {
      setCatNotice({ kind: "error", text: String(e) });
    } finally {
      setCatBusy(false);
    }
  };

  const handleDeleteSelectedReplays = async () => {
    const targets = Array.from(checkedReplays);
    if (targets.length === 0) return;
    if (!window.confirm(`确定删除选中的 ${targets.length} 个本地录像吗？此操作不可撤销。`)) {
      return;
    }
    setBusy(true);
    setNotice(null);
    try {
      const count = await api.deleteLocalReplays(targets);
      setNotice({ kind: "ok", text: `已删除 ${count} 个本地录像` });
      setCheckedReplays(new Set());
      setReplayManageMode(false);
      await loadAll();
    } catch (e) {
      setNotice({ kind: "error", text: String(e) });
    } finally {
      setBusy(false);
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
                className={`btn btn--xs ${deckManageMode ? "btn--danger" : ""}`}
                onClick={() => {
                  setDeckManageMode((v) => !v);
                  if (deckManageMode) setCheckedDecks(new Set());
                }}
              >
                {deckManageMode ? <X size={12} /> : <Settings2 size={12} />}
                {deckManageMode ? "退出管理" : "管理"}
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

          {deckManageMode && (
            <div className="dr-bulk-col">
              <div className="dr-bulk-bar">
                <label className="checkbox-label" style={{ fontSize: 12 }}>
                  <input
                    type="checkbox"
                    checked={allFilteredDecksChecked}
                    onChange={toggleSelectAllDecks}
                  />
                  全选 ({checkedDecks.size})
                </label>
                <div className="row-gap" style={{ gap: 5 }}>
                  <button
                    className="btn btn--xs"
                    onClick={() => {
                      setCatNotice(null);
                      setShowCatModal(true);
                    }}
                  >
                    <FolderCog size={12} />
                    管理分类
                  </button>
                  <button
                    className="btn btn--danger btn--xs"
                    disabled={checkedDecks.size === 0 || busy}
                    onClick={() => void handleDeleteSelectedDecks()}
                  >
                    <Trash2 size={12} />
                    删除 ({checkedDecks.size})
                  </button>
                </div>
              </div>

              {checkedDecks.size > 0 && (
                <div className="dr-bulk-bar">
                  <select
                    className="select"
                    style={{ flex: 1, minWidth: 0, minHeight: 28, padding: "2px 24px 2px 8px", fontSize: 12 }}
                    value={moveTargetCat}
                    onChange={(e) => setMoveTargetCat(e.target.value)}
                  >
                    <option value={UNCATEGORIZED}>未分类</option>
                    {categories.list.map((cat) => (
                      <option key={cat} value={cat}>
                        {cat}
                      </option>
                    ))}
                  </select>
                  <button
                    className="btn btn--primary btn--xs"
                    disabled={busy}
                    onClick={() => void handleMoveSelectedDecks()}
                  >
                    <FolderInput size={12} />
                    移动到分类
                  </button>
                </div>
              )}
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
                      !deckManageMode && selectedDeck === d.rel_path ? "list-item--active" : ""
                    } ${deckManageMode && isChecked ? "list-item--active" : ""}`}
                    style={{ cursor: "pointer" }}
                    onClick={() => {
                      if (deckManageMode) {
                        toggleDeckCheck(d.rel_path);
                      } else {
                        setSelectedDeck(d.rel_path);
                      }
                    }}
                    onDoubleClick={() => {
                      if (!deckManageMode && canPlay) void handleEditDeck(d.rel_path);
                    }}
                  >
                    <div className="row-gap" style={{ gap: 8, minWidth: 0, flexWrap: "nowrap" }}>
                      {deckManageMode && (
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
                className={`btn btn--xs ${replayManageMode ? "btn--danger" : ""}`}
                onClick={() => {
                  setReplayManageMode((v) => !v);
                  if (replayManageMode) setCheckedReplays(new Set());
                }}
                disabled={replays.length === 0}
              >
                {replayManageMode ? <X size={12} /> : <Settings2 size={12} />}
                {replayManageMode ? "退出管理" : "管理"}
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

          {replayManageMode && (
            <div className="dr-bulk-bar">
              <label className="checkbox-label" style={{ fontSize: 12 }}>
                <input
                  type="checkbox"
                  checked={allFilteredReplaysChecked}
                  onChange={toggleSelectAllReplays}
                />
                全选 ({checkedReplays.size})
              </label>
              <button
                className="btn btn--danger btn--xs"
                disabled={checkedReplays.size === 0 || busy}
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
                      replayManageMode && isChecked ? "list-item--active" : ""
                    }`}
                    style={{ cursor: replayManageMode ? "pointer" : "default" }}
                    onClick={() => {
                      if (replayManageMode) toggleReplayCheck(r.file_name);
                    }}
                  >
                    <div className="row-gap" style={{ gap: 8, minWidth: 0, flexWrap: "nowrap" }}>
                      {replayManageMode && (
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
                    {!replayManageMode && (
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

      {showCatModal && (
        <div className="modal-backdrop" onClick={() => setShowCatModal(false)}>
          <div className="modal-card" onClick={(e) => e.stopPropagation()}>
            <div className="row-between" style={{ marginBottom: 12 }}>
              <h3 className="card-title" style={{ margin: 0 }}>
                <FolderCog size={16} color="#38BDF8" />
                管理卡组分类
              </h3>
              <button className="btn btn--xs" onClick={() => setShowCatModal(false)}>
                <X size={14} />
              </button>
            </div>

            <div className="row-gap" style={{ flexWrap: "nowrap", marginBottom: 10 }}>
              <input
                className="input"
                style={{ flex: 1, minHeight: 34, padding: "4px 10px", fontSize: 12.5 }}
                value={newCatName}
                onChange={(e) => setNewCatName(e.target.value)}
                placeholder="输入新分类名称（如 2026.10）"
                onKeyDown={(e) => {
                  if (e.key === "Enter") void handleCreateCategory();
                }}
              />
              <button
                className="btn btn--primary btn--xs"
                style={{ minHeight: 34, padding: "0 12px", flexShrink: 0 }}
                disabled={!newCatName.trim() || catBusy}
                onClick={() => void handleCreateCategory()}
              >
                <FolderPlus size={13} />
                新建
              </button>
            </div>

            {catNotice && (
              <div className={`banner banner--${catNotice.kind}`} style={{ marginBottom: 10, padding: "6px 10px", fontSize: 12 }}>
                {catNotice.text}
              </div>
            )}

            <div className="scroll-list" style={{ maxHeight: 240 }}>
              {categories.list.length === 0 ? (
                <div style={{ fontSize: 12, color: "var(--text-muted)", padding: "12px 0", textAlign: "center" }}>
                  暂无卡组分类，可在上方新建
                </div>
              ) : (
                categories.list.map((cat) => {
                  const cnt = categories.counts.get(cat) ?? 0;
                  const isEditing = editingCat === cat;
                  return (
                    <div key={cat} className="list-item dr-item">
                      {isEditing ? (
                        <div className="row-gap" style={{ flex: 1, flexWrap: "nowrap", gap: 6 }}>
                          <input
                            className="input"
                            style={{ flex: 1, minHeight: 28, padding: "2px 8px", fontSize: 12 }}
                            value={editingCatValue}
                            onChange={(e) => setEditingCatValue(e.target.value)}
                            onKeyDown={(e) => {
                              if (e.key === "Enter") void handleRenameCategory(cat);
                              if (e.key === "Escape") setEditingCat(null);
                            }}
                            autoFocus
                          />
                          <button
                            className="btn btn--primary btn--xs"
                            disabled={catBusy}
                            onClick={() => void handleRenameCategory(cat)}
                          >
                            <Check size={12} />
                          </button>
                          <button
                            className="btn btn--xs"
                            onClick={() => setEditingCat(null)}
                          >
                            <X size={12} />
                          </button>
                        </div>
                      ) : (
                        <>
                          <div style={{ minWidth: 0 }}>
                            <div className="list-item__title">{cat}</div>
                            <div className="list-item__meta">{cnt} 套卡组</div>
                          </div>
                          <div className="row-gap" style={{ gap: 5, flexShrink: 0 }}>
                            <button
                              className="btn btn--xs"
                              disabled={catBusy}
                              onClick={() => {
                                setEditingCat(cat);
                                setEditingCatValue(cat);
                              }}
                              title="重命名分类"
                            >
                              <Pencil size={11} />
                            </button>
                            <button
                              className="btn btn--danger btn--xs"
                              disabled={catBusy}
                              onClick={() => void handleDeleteCategory(cat)}
                              title="删除分类（卡组移回未分类）"
                            >
                              <Trash2 size={11} />
                            </button>
                          </div>
                        </>
                      )}
                    </div>
                  );
                })
              )}
            </div>
          </div>
        </div>
      )}
    </div>
  );
}
