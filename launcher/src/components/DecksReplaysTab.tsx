import { useCallback, useEffect, useMemo, useRef, useState } from "react";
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
import { MatchDetailModal } from "./MatchDetailModal";
import type {
  AppOverview,
  CardPreviewInfo,
  DeckSummary,
  DeckValidationResult,
  EnrichedMatchRecord,
  EnrichedReplaySummary,
} from "../types/api";

interface DecksReplaysTabProps {
  overview: AppOverview;
  myUsername?: string | null;
  onRefreshOverview: () => Promise<void>;
}

const ALL_CAT = "__ALL__";
const UNCATEGORIZED = "__NONE__";

function replayToMatchRecord(r: EnrichedReplaySummary): EnrichedMatchRecord {
  const resultLabel =
    r.result === "win"
      ? "胜利"
      : r.result === "lose"
      ? "败北"
      : r.result === "draw"
      ? "平局"
      : "未知";
  return {
    match_key: `replay:${r.rel_path}`,
    time: r.modified_at,
    timestamp_ms: r.modified_ms,
    end_timestamp_ms: r.modified_ms,
    opponent: r.perspective_known ? r.opp_name : `${r.my_name} vs ${r.opp_name}`,
    result: resultLabel,
    my_score: null,
    opp_score: null,
    has_delta: false,
    delta: 0,
    pt_after: null,
    source: r.perspective_known ? "replay" : "replay_third_party",
    my_deck_name: r.my_deck_name || "未知卡组",
    opp_deck_name: r.opp_deck_name || "未知卡组",
    note: r.name,
    games: [
      {
        game_index: 1,
        went_first: r.went_first,
        result: r.result,
        win_reason: 0,
        start_time: r.start_time,
        my_hand: r.my_hand,
        opp_hand: r.opp_hand,
        my_main: r.my_main,
        my_extra: r.my_extra,
        opp_main: r.opp_main,
        opp_extra: r.opp_extra,
        replay_file: r.rel_path,
      },
    ],
  };
}

export function DecksReplaysTab({
  overview,
  myUsername,
  onRefreshOverview,
}: DecksReplaysTabProps) {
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

  const [replays, setReplays] = useState<EnrichedReplaySummary[]>([]);
  const [replayDirCategories, setReplayDirCategories] = useState<string[]>([]);
  const [selectedReplayCategory, setSelectedReplayCategory] = useState<string>(ALL_CAT);
  const [replayFilter, setReplayFilter] = useState("");
  const [replayManageMode, setReplayManageMode] = useState(false);
  const [checkedReplays, setCheckedReplays] = useState<Set<string>>(new Set());
  const [moveReplayTargetCat, setMoveReplayTargetCat] = useState<string>(UNCATEGORIZED);
  const [showReplayCatModal, setShowReplayCatModal] = useState(false);
  const [newReplayCatName, setNewReplayCatName] = useState("");
  const [editingReplayCat, setEditingReplayCat] = useState<string | null>(null);
  const [editingReplayCatValue, setEditingReplayCatValue] = useState("");
  const [replayCatBusy, setReplayCatBusy] = useState(false);
  const [replayCatNotice, setReplayCatNotice] = useState<{
    kind: "ok" | "error";
    text: string;
  } | null>(null);
  const [detailReplay, setDetailReplay] = useState<EnrichedReplaySummary | null>(null);
  const [cardPreviews, setCardPreviews] = useState<Map<number, CardPreviewInfo>>(new Map());

  const replayScrollRef = useRef<HTMLDivElement | null>(null);
  const requestedIdsRef = useRef<Set<number>>(new Set());
  const pendingIdsRef = useRef<Set<number>>(new Set());
  const flushTimerRef = useRef<number | null>(null);
  const mountedRef = useRef(true);

  const [busy, setBusy] = useState(false);
  const [notice, setNotice] = useState<{ kind: "ok" | "error"; text: string } | null>(null);

  const canPlay = overview.kernel_ready && overview.resources_ready;

  const enqueueCardIds = useCallback((ids: number[]) => {
    let added = false;
    for (const id of ids) {
      if (id > 0 && !requestedIdsRef.current.has(id) && !pendingIdsRef.current.has(id)) {
        pendingIdsRef.current.add(id);
        added = true;
      }
    }
    if (!added || flushTimerRef.current !== null) return;
    flushTimerRef.current = window.setTimeout(() => {
      flushTimerRef.current = null;
      const batch = Array.from(pendingIdsRef.current);
      pendingIdsRef.current.clear();
      if (batch.length === 0) return;
      for (const id of batch) requestedIdsRef.current.add(id);

      const chunks: number[][] = [];
      for (let i = 0; i < batch.length; i += 30) {
        chunks.push(batch.slice(i, i + 30));
      }
      for (const chunk of chunks) {
        api
          .getCardsPreview(chunk, true)
          .then((items) => {
            if (!mountedRef.current || items.length === 0) return;
            setCardPreviews((prev) => {
              const next = new Map(prev);
              for (const item of items) next.set(item.id, item);
              return next;
            });
          })
          .catch(() => {
            for (const id of chunk) requestedIdsRef.current.delete(id);
          });
      }
    }, 60);
  }, []);

  useEffect(() => {
    mountedRef.current = true;
    return () => {
      mountedRef.current = false;
      if (flushTimerRef.current !== null) {
        window.clearTimeout(flushTimerRef.current);
        flushTimerRef.current = null;
      }
    };
  }, []);

  const loadAll = useCallback(async () => {
    try {
      const [dList, rList, cList, rcList] = await Promise.all([
        api.listLocalDecks(),
        api.listEnrichedReplays(myUsername),
        api.listDeckCategories(),
        api.listReplayCategories(),
      ]);
      setDecks(dList);
      setReplays(rList);
      setDirCategories(cList);
      setReplayDirCategories(rcList);
      setSelectedDeck((prev) => {
        if (prev && dList.some((d) => d.rel_path === prev)) return prev;
        return dList[0]?.rel_path ?? "";
      });
      setCheckedDecks((prev) => {
        const valid = new Set(dList.map((d) => d.rel_path));
        return new Set(Array.from(prev).filter((k) => valid.has(k)));
      });
      setCheckedReplays((prev) => {
        const valid = new Set(rList.map((r) => r.rel_path));
        return new Set(Array.from(prev).filter((k) => valid.has(k)));
      });
    } catch (e) {
      setNotice({ kind: "error", text: String(e) });
    }
  }, [myUsername]);

  useEffect(() => {
    void loadAll();
  }, [loadAll]);

  useEffect(() => {
    let unlisten: (() => void) | undefined;
    api
      .onGameExited((evt) => {
        if (evt.mode === "deck" || evt.mode === "replay" || evt.mode === "arena") {
          void loadAll();
        }
      })
      .then((fn) => {
        unlisten = fn;
      })
      .catch(() => {});
    return () => {
      if (unlisten) unlisten();
    };
  }, [loadAll]);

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

  const replayCategories = useMemo(() => {
    const set = new Set<string>(replayDirCategories);
    let hasUncategorized = false;
    const counts = new Map<string, number>();
    for (const r of replays) {
      if (r.category) {
        set.add(r.category);
        counts.set(r.category, (counts.get(r.category) ?? 0) + 1);
      } else {
        hasUncategorized = true;
      }
    }
    return {
      list: Array.from(set).sort((a, b) => a.localeCompare(b, "zh-CN")),
      hasUncategorized,
      counts,
    };
  }, [replays, replayDirCategories]);

  useEffect(() => {
    if (selectedReplayCategory === ALL_CAT) return;
    if (selectedReplayCategory === UNCATEGORIZED && !replayCategories.hasUncategorized) {
      setSelectedReplayCategory(ALL_CAT);
      return;
    }
    if (
      selectedReplayCategory !== UNCATEGORIZED &&
      !replayCategories.list.includes(selectedReplayCategory)
    ) {
      setSelectedReplayCategory(ALL_CAT);
    }
  }, [replayCategories, selectedReplayCategory]);

  const filteredReplays = useMemo(() => {
    const q = replayFilter.trim().toLowerCase();
    return replays.filter((r) => {
      if (selectedReplayCategory === UNCATEGORIZED && r.category) return false;
      if (
        selectedReplayCategory !== ALL_CAT &&
        selectedReplayCategory !== UNCATEGORIZED &&
        r.category !== selectedReplayCategory
      ) {
        return false;
      }
      if (!q) return true;
      return (
        r.name.toLowerCase().includes(q) ||
        r.file_name.toLowerCase().includes(q) ||
        r.category.toLowerCase().includes(q) ||
        r.opp_name.toLowerCase().includes(q) ||
        r.my_name.toLowerCase().includes(q) ||
        r.opp_deck_name.toLowerCase().includes(q) ||
        r.my_deck_name.toLowerCase().includes(q)
      );
    });
  }, [replays, selectedReplayCategory, replayFilter]);

  const replayByFile = useMemo(() => {
    const map = new Map<string, EnrichedReplaySummary>();
    for (const r of filteredReplays) map.set(r.rel_path, r);
    return map;
  }, [filteredReplays]);

  useEffect(() => {
    if (filteredReplays.length === 0) return;
    const initialIds: number[] = [];
    for (const r of filteredReplays.slice(0, 8)) {
      if (r.parsed) {
        initialIds.push(...r.my_hand, ...r.opp_hand);
      }
    }
    if (initialIds.length > 0) enqueueCardIds(initialIds);
  }, [filteredReplays, enqueueCardIds]);

  useEffect(() => {
    const root = replayScrollRef.current;
    if (!root || typeof IntersectionObserver === "undefined") return;
    const observer = new IntersectionObserver(
      (entries) => {
        const ids: number[] = [];
        for (const entry of entries) {
          if (!entry.isIntersecting) continue;
          const fileName = entry.target.getAttribute("data-replay-file");
          if (!fileName) continue;
          const r = replayByFile.get(fileName);
          if (r && r.parsed) {
            ids.push(...r.my_hand, ...r.opp_hand);
          }
        }
        if (ids.length > 0) enqueueCardIds(ids);
      },
      { root, rootMargin: "220px 0px" }
    );
    const nodes = root.querySelectorAll("[data-replay-file]");
    nodes.forEach((node) => observer.observe(node));
    return () => observer.disconnect();
  }, [replayByFile, enqueueCardIds]);

  const allFilteredDecksChecked =
    filteredDecks.length > 0 && filteredDecks.every((d) => checkedDecks.has(d.rel_path));
  const allFilteredReplaysChecked =
    filteredReplays.length > 0 && filteredReplays.every((r) => checkedReplays.has(r.rel_path));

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
        for (const r of filteredReplays) next.delete(r.rel_path);
      } else {
        for (const r of filteredReplays) next.add(r.rel_path);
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

  const handleMoveSelectedReplays = async () => {
    const targets = Array.from(checkedReplays);
    if (targets.length === 0) return;
    const cat = moveReplayTargetCat === UNCATEGORIZED ? null : moveReplayTargetCat;
    setBusy(true);
    setNotice(null);
    try {
      const count = await api.moveReplaysToCategory(targets, cat);
      setNotice({
        kind: "ok",
        text: `已将 ${count} 个录像移动至「${cat ?? "未分类"}」`,
      });
      setCheckedReplays(new Set());
      await loadAll();
    } catch (e) {
      setNotice({ kind: "error", text: String(e) });
    } finally {
      setBusy(false);
    }
  };

  const handleCreateReplayCategory = async () => {
    const trimmed = newReplayCatName.trim();
    if (!trimmed) return;
    setReplayCatBusy(true);
    setReplayCatNotice(null);
    try {
      const created = await api.createReplayCategory(trimmed);
      setNewReplayCatName("");
      setReplayCatNotice({ kind: "ok", text: `已新建录像分类「${created}」` });
      await loadAll();
    } catch (e) {
      setReplayCatNotice({ kind: "error", text: String(e) });
    } finally {
      setReplayCatBusy(false);
    }
  };

  const handleRenameReplayCategory = async (oldName: string) => {
    const next = editingReplayCatValue.trim();
    if (!next) return;
    setReplayCatBusy(true);
    setReplayCatNotice(null);
    try {
      const renamed = await api.renameReplayCategory(oldName, next);
      setEditingReplayCat(null);
      setEditingReplayCatValue("");
      if (selectedReplayCategory === oldName) setSelectedReplayCategory(renamed);
      setReplayCatNotice({ kind: "ok", text: `已重命名为「${renamed}」` });
      await loadAll();
    } catch (e) {
      setReplayCatNotice({ kind: "error", text: String(e) });
    } finally {
      setReplayCatBusy(false);
    }
  };

  const handleDeleteReplayCategory = async (name: string) => {
    const cnt = replayCategories.counts.get(name) ?? 0;
    const tip =
      cnt > 0
        ? `确定删除录像分类「${name}」吗？其中的 ${cnt} 个录像将安全移回「未分类」。`
        : `确定删除空录像分类「${name}」吗？`;
    if (!window.confirm(tip)) return;
    setReplayCatBusy(true);
    setReplayCatNotice(null);
    try {
      const moved = await api.deleteReplayCategory(name);
      if (selectedReplayCategory === name) setSelectedReplayCategory(ALL_CAT);
      setReplayCatNotice({
        kind: "ok",
        text:
          moved > 0
            ? `已删除分类「${name}」，${moved} 个录像已移回未分类`
            : `已删除空分类「${name}」`,
      });
      await loadAll();
    } catch (e) {
      setReplayCatNotice({ kind: "error", text: String(e) });
    } finally {
      setReplayCatBusy(false);
    }
  };

  const handleToggleAutoClassifyReplays = async (enabled: boolean) => {
    setReplayCatBusy(true);
    setReplayCatNotice(null);
    try {
      await api.setAutoClassifyMycardReplays(enabled);
      await onRefreshOverview();
      setReplayCatNotice({
        kind: "ok",
        text: enabled
          ? "已开启：MyCard 匹配录像将自动归类到「MyCard匹配」"
          : "已关闭 MyCard 匹配录像自动归类",
      });
    } catch (e) {
      setReplayCatNotice({ kind: "error", text: String(e) });
    } finally {
      setReplayCatBusy(false);
    }
  };

  const handleOrganizeExistingMycardReplays = async () => {
    setReplayCatBusy(true);
    setReplayCatNotice(null);
    try {
      const count = await api.organizeExistingMycardReplays(myUsername);
      setReplayCatNotice({
        kind: "ok",
        text:
          count > 0
            ? `已将 ${count} 个历史 MyCard 录像归类至「MyCard匹配」`
            : "未分类目录中没有需要归类的历史 MyCard 录像",
      });
      await loadAll();
    } catch (e) {
      setReplayCatNotice({ kind: "error", text: String(e) });
    } finally {
      setReplayCatBusy(false);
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
            <select
              className="select"
              style={{ width: 122, minHeight: 34, padding: "4px 26px 4px 8px", fontSize: 12, flexShrink: 0 }}
              value={selectedReplayCategory}
              onChange={(e) => setSelectedReplayCategory(e.target.value)}
            >
              <option value={ALL_CAT}>全部分类</option>
              {replayCategories.hasUncategorized && <option value={UNCATEGORIZED}>未分类</option>}
              {replayCategories.list.map((cat) => (
                <option key={cat} value={cat}>
                  {cat}
                </option>
              ))}
            </select>
            <input
              className="input"
              style={{ minHeight: 34, padding: "4px 10px", fontSize: 12.5, flex: 1, minWidth: 0 }}
              value={replayFilter}
              onChange={(e) => setReplayFilter(e.target.value)}
              placeholder="搜索对手、卡组或录像名"
            />
          </div>

          {replayManageMode && (
            <div className="dr-bulk-col">
              <div className="dr-bulk-bar">
                <label className="checkbox-label" style={{ fontSize: 12 }}>
                  <input
                    type="checkbox"
                    checked={allFilteredReplaysChecked}
                    onChange={toggleSelectAllReplays}
                  />
                  全选 ({checkedReplays.size})
                </label>
                <div className="row-gap" style={{ gap: 5 }}>
                  <button
                    className="btn btn--xs"
                    onClick={() => {
                      setReplayCatNotice(null);
                      setShowReplayCatModal(true);
                    }}
                  >
                    <FolderCog size={12} />
                    管理分类
                  </button>
                  <button
                    className="btn btn--danger btn--xs"
                    disabled={checkedReplays.size === 0 || busy}
                    onClick={() => void handleDeleteSelectedReplays()}
                  >
                    <Trash2 size={12} />
                    删除 ({checkedReplays.size})
                  </button>
                </div>
              </div>

              {checkedReplays.size > 0 && (
                <div className="dr-bulk-bar">
                  <select
                    className="select"
                    style={{ flex: 1, minWidth: 0, minHeight: 28, padding: "2px 24px 2px 8px", fontSize: 12 }}
                    value={moveReplayTargetCat}
                    onChange={(e) => setMoveReplayTargetCat(e.target.value)}
                  >
                    <option value={UNCATEGORIZED}>未分类</option>
                    {replayCategories.list.map((cat) => (
                      <option key={cat} value={cat}>
                        {cat}
                      </option>
                    ))}
                  </select>
                  <button
                    className="btn btn--primary btn--xs"
                    disabled={busy}
                    onClick={() => void handleMoveSelectedReplays()}
                  >
                    <FolderInput size={12} />
                    移动到分类
                  </button>
                </div>
              )}
            </div>
          )}

          <div className="dr-scroll" ref={replayScrollRef}>
            {filteredReplays.length === 0 ? (
              <div style={{ fontSize: 12, color: "var(--text-muted)", padding: "12px 2px" }}>
                未找到录像
              </div>
            ) : (
              filteredReplays.map((r) => {
                const isChecked = checkedReplays.has(r.rel_path);
                const hasHands =
                  r.parsed && (r.my_hand.length > 0 || r.opp_hand.length > 0);
                const catPrefix =
                  selectedReplayCategory === ALL_CAT && r.category ? `[${r.category}] · ` : "";
                const renderMiniCards = (ids: number[]) => (
                  <div className="replay-mini-cards">
                    {ids.slice(0, 5).map((cid, idx) => {
                      const info = cardPreviews.get(cid);
                      return (
                        <div
                          key={`${cid}-${idx}`}
                          className="replay-mini-art"
                          title={info?.name ?? `#${cid}`}
                        >
                          {info?.image_data_url ? (
                            <img src={info.image_data_url} alt={info.name} />
                          ) : (
                            <span>{info?.type_label?.slice(0, 1) || "·"}</span>
                          )}
                        </div>
                      );
                    })}
                  </div>
                );
                return (
                  <div
                    key={r.rel_path}
                    data-replay-file={r.rel_path}
                    className={`list-item replay-card ${
                      replayManageMode && isChecked ? "list-item--active" : ""
                    }`}
                    style={{ cursor: replayManageMode ? "pointer" : "default" }}
                    onClick={() => {
                      if (replayManageMode) toggleReplayCheck(r.rel_path);
                    }}
                  >
                    <div className="replay-card__head">
                      <div className="row-gap" style={{ gap: 7, minWidth: 0, flex: 1, flexWrap: "nowrap" }}>
                        {replayManageMode && (
                          <input
                            type="checkbox"
                            className="dr-item__check"
                            checked={isChecked}
                            onChange={() => toggleReplayCheck(r.rel_path)}
                            onClick={(e) => e.stopPropagation()}
                          />
                        )}
                        <div style={{ minWidth: 0, flex: 1 }}>
                          {r.parsed ? (
                            <>
                              <div className="replay-card__decks">
                                <span className="match-deck--me">
                                  {r.my_deck_name || "未知卡组"}
                                </span>
                                <span className="match-vs">VS</span>
                                <span className="match-deck--opp">
                                  {r.opp_deck_name || "未知卡组"}
                                </span>
                                <span className="replay-tag">
                                  {r.perspective_known
                                    ? r.went_first
                                      ? "先攻"
                                      : "后攻"
                                    : "先/后"}
                                </span>
                                {r.result === "win" && (
                                  <span className="replay-tag replay-tag--win">胜</span>
                                )}
                                {r.result === "lose" && (
                                  <span className="replay-tag replay-tag--lose">负</span>
                                )}
                              </div>
                              <div className="replay-card__meta">
                                {catPrefix}
                                {r.perspective_known
                                  ? `对手：${r.opp_name}`
                                  : `${r.my_name} vs ${r.opp_name}`}
                                {" · "}
                                {r.name}
                                {" · "}
                                {r.modified_at}
                                {" · "}
                                {formatBytes(r.size_bytes)}
                              </div>
                            </>
                          ) : (
                            <>
                              <div className="list-item__title">{r.name}</div>
                              <div className="list-item__meta">
                                {catPrefix}
                                {r.modified_at} · {formatBytes(r.size_bytes)}
                              </div>
                            </>
                          )}
                        </div>
                      </div>
                      {!replayManageMode && (
                        <div className="row-gap" style={{ gap: 5, flexShrink: 0, flexWrap: "nowrap" }}>
                          {r.parsed && (
                            <button
                              className="btn btn--xs"
                              style={{ padding: "3px 8px" }}
                              onClick={(e) => {
                                e.stopPropagation();
                                setDetailReplay(r);
                              }}
                            >
                              起手
                            </button>
                          )}
                          <button
                            className="btn btn--primary btn--xs"
                            style={{ padding: "3px 9px" }}
                            disabled={!canPlay}
                            onClick={(e) => {
                              e.stopPropagation();
                              void handlePlayReplay(r.rel_path);
                            }}
                          >
                            播放
                          </button>
                        </div>
                      )}
                    </div>

                    {hasHands && (
                      <div
                        className="replay-mini-hands"
                        onClick={(e) => {
                          if (replayManageMode) return;
                          e.stopPropagation();
                          setDetailReplay(r);
                        }}
                        title="点击查看高清起手与完整卡组"
                      >
                        <div className="replay-mini-side">
                          <span className="replay-mini-label replay-mini-label--me">
                            {r.perspective_known ? "我" : "P1"}
                          </span>
                          {renderMiniCards(r.my_hand)}
                        </div>
                        <span className="replay-mini-divider" />
                        <div className="replay-mini-side">
                          <span className="replay-mini-label replay-mini-label--opp">
                            {r.perspective_known ? "对" : "P2"}
                          </span>
                          {renderMiniCards(r.opp_hand)}
                        </div>
                      </div>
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
      {showReplayCatModal && (
        <div className="modal-backdrop" onClick={() => setShowReplayCatModal(false)}>
          <div className="modal-card" onClick={(e) => e.stopPropagation()}>
            <div className="row-between" style={{ marginBottom: 12 }}>
              <h3 className="card-title" style={{ margin: 0 }}>
                <FolderCog size={16} color="#38BDF8" />
                管理录像分类
              </h3>
              <button className="btn btn--xs" onClick={() => setShowReplayCatModal(false)}>
                <X size={14} />
              </button>
            </div>

            <div className="sub-panel" style={{ padding: "8px 10px", marginBottom: 10, display: "flex", flexDirection: "column", gap: 8 }}>
              <label className="checkbox-label" style={{ fontSize: 12.5 }}>
                <input
                  type="checkbox"
                  checked={overview.auto_classify_mycard_replays}
                  disabled={replayCatBusy}
                  onChange={(e) => void handleToggleAutoClassifyReplays(e.target.checked)}
                />
                MyCard 匹配录像自动归类到「MyCard匹配」
              </label>
              <div className="row-between" style={{ gap: 8 }}>
                <span style={{ fontSize: 11.5, color: "var(--text-muted)" }}>
                  仅整理时间戳命名且含本人账号的历史录像
                </span>
                <button
                  className="btn btn--xs"
                  style={{ flexShrink: 0 }}
                  disabled={replayCatBusy}
                  onClick={() => void handleOrganizeExistingMycardReplays()}
                >
                  一键归类历史 MyCard 录像
                </button>
              </div>
            </div>

            <div className="row-gap" style={{ flexWrap: "nowrap", marginBottom: 10 }}>
              <input
                className="input"
                style={{ flex: 1, minHeight: 34, padding: "4px 10px", fontSize: 12.5 }}
                value={newReplayCatName}
                onChange={(e) => setNewReplayCatName(e.target.value)}
                placeholder="输入新分类名称（如 精选复盘）"
                onKeyDown={(e) => {
                  if (e.key === "Enter") void handleCreateReplayCategory();
                }}
              />
              <button
                className="btn btn--primary btn--xs"
                style={{ minHeight: 34, padding: "0 12px", flexShrink: 0 }}
                disabled={!newReplayCatName.trim() || replayCatBusy}
                onClick={() => void handleCreateReplayCategory()}
              >
                <FolderPlus size={13} />
                新建
              </button>
            </div>

            {replayCatNotice && (
              <div
                className={`banner banner--${replayCatNotice.kind}`}
                style={{ marginBottom: 10, padding: "6px 10px", fontSize: 12 }}
              >
                {replayCatNotice.text}
              </div>
            )}

            <div className="scroll-list" style={{ maxHeight: 220 }}>
              {replayCategories.list.length === 0 ? (
                <div style={{ fontSize: 12, color: "var(--text-muted)", padding: "12px 0", textAlign: "center" }}>
                  暂无录像分类，可在上方新建或点击一键归类
                </div>
              ) : (
                replayCategories.list.map((cat) => {
                  const cnt = replayCategories.counts.get(cat) ?? 0;
                  const isEditing = editingReplayCat === cat;
                  return (
                    <div key={cat} className="list-item dr-item">
                      {isEditing ? (
                        <div className="row-gap" style={{ flex: 1, flexWrap: "nowrap", gap: 6 }}>
                          <input
                            className="input"
                            style={{ flex: 1, minHeight: 28, padding: "2px 8px", fontSize: 12 }}
                            value={editingReplayCatValue}
                            onChange={(e) => setEditingReplayCatValue(e.target.value)}
                            onKeyDown={(e) => {
                              if (e.key === "Enter") void handleRenameReplayCategory(cat);
                              if (e.key === "Escape") setEditingReplayCat(null);
                            }}
                            autoFocus
                          />
                          <button
                            className="btn btn--primary btn--xs"
                            disabled={replayCatBusy}
                            onClick={() => void handleRenameReplayCategory(cat)}
                          >
                            <Check size={12} />
                          </button>
                          <button
                            className="btn btn--xs"
                            onClick={() => setEditingReplayCat(null)}
                          >
                            <X size={12} />
                          </button>
                        </div>
                      ) : (
                        <>
                          <div style={{ minWidth: 0 }}>
                            <div className="list-item__title">{cat}</div>
                            <div className="list-item__meta">{cnt} 个录像</div>
                          </div>
                          <div className="row-gap" style={{ gap: 5, flexShrink: 0 }}>
                            <button
                              className="btn btn--xs"
                              disabled={replayCatBusy}
                              onClick={() => {
                                setEditingReplayCat(cat);
                                setEditingReplayCatValue(cat);
                              }}
                              title="重命名分类"
                            >
                              <Pencil size={11} />
                            </button>
                            <button
                              className="btn btn--danger btn--xs"
                              disabled={replayCatBusy}
                              onClick={() => void handleDeleteReplayCategory(cat)}
                              title="删除分类（录像移回未分类）"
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

      {detailReplay && (
        <MatchDetailModal
          matchRecord={replayToMatchRecord(detailReplay)}
          canPlay={canPlay}
          onClose={() => setDetailReplay(null)}
        />
      )}
    </div>
  );
}
