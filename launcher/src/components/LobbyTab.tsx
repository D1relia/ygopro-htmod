import { useCallback, useEffect, useMemo, useRef, useState } from "react";
import {
  Globe,
  Eye,
  Plus,
  Trash2,
  Bot,
  Radio,
  LogIn,
  Copy,
  Check,
  Dices,
  Server,
  X,
  Clock,
  Swords,
  Sparkles,
} from "lucide-react";
import { api } from "../api/tauri";
import type { AppOverview, CustomServerEntry, DeckSummary } from "../types/api";
import { CustomHandPracticeModal } from "./CustomHandPracticeModal";

interface LobbyTabProps {
  overview: AppOverview;
  accountUsername?: string | null;
  onRefreshOverview: () => Promise<void>;
}

interface WsRoom {
  id: string;
  title: string;
  users?: { username?: string; position?: number }[];
  options?: {
    mode?: number;
    rule?: number;
    start_lp?: number;
    no_check_deck?: boolean;
    no_watch?: boolean;
  };
}

interface WatchServer {
  id: "athletic" | "entertain" | "super-pre";
  label: string;
  host: string;
  port: number;
  wsUrl: string;
  watchOnly: boolean;
}

interface ServerOption {
  key: string;
  label: string;
  shortLabel: string;
  host: string;
  port: number;
  isCustom?: boolean;
}

interface RuleState {
  mode: "S" | "M" | "T";
  pool: "" | "OCG" | "TCG" | "OT" | "SC";
  timeLimit: number;
  startLp: number;
  noBanlist: boolean;
  noCheck: boolean;
  noShuffle: boolean;
  noWatch: boolean;
  priority: boolean;
}

interface RecentPasswordEntry {
  serverKey: string;
  serverLabel: string;
  password: string;
  ts: number;
}

const ALL_CAT = "__ALL__";
const UNCATEGORIZED = "__NONE__";
const CUSTOM_SERVER_STORAGE_KEY = "htmod_custom_duel_server_v1";
const RECENT_PASSWORD_STORAGE_KEY = "htmod_custom_duel_history_v1";

const WATCH_SERVERS: WatchServer[] = [
  {
    id: "athletic",
    label: "竞技",
    host: "tiramisu.moenext.com",
    port: 8911,
    wsUrl: "wss://tiramisu.moecube.com:8923",
    watchOnly: true,
  },
  {
    id: "entertain",
    label: "娱乐",
    host: "tiramisu.moenext.com",
    port: 7911,
    wsUrl: "wss://tiramisu.moecube.com:7923",
    watchOnly: false,
  },
  {
    id: "super-pre",
    label: "超先行",
    host: "tiramisu.moenext.com",
    port: 27911,
    wsUrl: "wss://tiramisu.moecube.com:27923",
    watchOnly: false,
  },
];

const BUILTIN_DUEL_SERVERS: ServerOption[] = [
  {
    key: "superpre",
    label: "超先行服 (mygo.superpre.pro:888)",
    shortLabel: "超先行服",
    host: "mygo.superpre.pro",
    port: 888,
  },
  {
    key: "superpre2",
    label: "超先行服2区 (mygo2.superpre.pro:888)",
    shortLabel: "超先行服2区",
    host: "mygo2.superpre.pro",
    port: 888,
  },
  {
    key: "duels-link",
    label: "决斗编年史 (duels.link:2333)",
    shortLabel: "决斗编年史",
    host: "duels.link",
    port: 2333,
  },
  {
    key: "mc-entertain",
    label: "MyCard 娱乐服 (tiramisu.moenext.com:7911)",
    shortLabel: "MyCard 娱乐服",
    host: "tiramisu.moenext.com",
    port: 7911,
  },
  {
    key: "mc-super-pre",
    label: "MyCard 超先行 (tiramisu.moenext.com:27911)",
    shortLabel: "MyCard 超先行",
    host: "tiramisu.moenext.com",
    port: 27911,
  },
];

const WINDBOT_PRESETS: { value: string; label: string }[] = [
  { value: "random", label: "随机 AI" },
  { value: "琪露诺", label: "琪露诺" },
  { value: "悠悠", label: "悠悠" },
  { value: "永远之魂", label: "永远之魂" },
  { value: "艾克莉西娅", label: "艾克莉西娅" },
  { value: "谜之剑士LV4", label: "谜之剑士LV4" },
  { value: "玻璃女巫", label: "玻璃女巫" },
  { value: "MAX龍果", label: "MAX龍果" },
  { value: "幻煌果", label: "幻煌果" },
  { value: "偷摸灵兽幽灵", label: "偷摸灵兽幽灵" },
];

const TIME_CHIPS = [300, 600, 999];

function defaultRuleState(): RuleState {
  return {
    mode: "S",
    pool: "",
    timeLimit: 180,
    startLp: 8000,
    noBanlist: false,
    noCheck: false,
    noShuffle: false,
    noWatch: false,
    priority: false,
  };
}

function parseRuleFlagsFromPassword(raw: string): RuleState {
  const next = defaultRuleState();
  const hashIdx = raw.indexOf("#");
  if (hashIdx < 0) return next;
  const prefix = raw.slice(0, hashIdx);
  const tokens = prefix
    .split(",")
    .map((t) => t.trim().toUpperCase())
    .filter(Boolean);

  for (const tok of tokens) {
    if (tok === "M") next.mode = "M";
    else if (tok === "T") next.mode = "T";
    else if (tok === "S") next.mode = "S";
    else if (tok === "OCG" || tok === "TCG" || tok === "OT" || tok === "SC") next.pool = tok;
    else if (tok === "NF" || tok === "NOLFLIST") next.noBanlist = true;
    else if (tok === "NC") next.noCheck = true;
    else if (tok === "NS") next.noShuffle = true;
    else if (tok === "NW") next.noWatch = true;
    else if (tok === "PR") next.priority = true;
    else if (tok.startsWith("TIME")) {
      const n = Number.parseInt(tok.slice(4), 10);
      if (Number.isFinite(n) && n > 0) next.timeLimit = n;
    } else if (tok.startsWith("TM")) {
      const n = Number.parseInt(tok.slice(2), 10);
      if (Number.isFinite(n) && n > 0) next.timeLimit = n;
    } else if (tok.startsWith("LP")) {
      const n = Number.parseInt(tok.slice(2), 10);
      if (Number.isFinite(n) && n > 0) next.startLp = n;
    }
  }
  return next;
}

function composePasswordWithRules(currentPw: string, rules: RuleState): string {
  const hashIdx = currentPw.indexOf("#");
  const suffix = hashIdx >= 0 ? currentPw.slice(hashIdx + 1) : currentPw;
  const tokens: string[] = [];

  if (rules.mode !== "S") tokens.push(rules.mode);
  if (rules.pool) tokens.push(rules.pool);
  if (rules.timeLimit > 0 && rules.timeLimit !== 180) tokens.push(`TIME${rules.timeLimit}`);
  const defaultLp = rules.mode === "T" ? 16000 : 8000;
  if (rules.startLp > 0 && rules.startLp !== defaultLp) tokens.push(`LP${rules.startLp}`);
  if (rules.noBanlist) tokens.push("NF");
  if (rules.noCheck) tokens.push("NC");
  if (rules.noShuffle) tokens.push("NS");
  if (rules.noWatch) tokens.push("NW");
  if (rules.priority) tokens.push("PR");

  if (tokens.length === 0) return suffix;
  return `${tokens.join(",")}#${suffix}`;
}

function loadRecentHistory(): RecentPasswordEntry[] {
  try {
    const raw = window.localStorage.getItem(RECENT_PASSWORD_STORAGE_KEY);
    if (!raw) return [];
    const parsed = JSON.parse(raw);
    if (!Array.isArray(parsed)) return [];
    return parsed
      .filter(
        (x): x is RecentPasswordEntry =>
          x &&
          typeof x.serverKey === "string" &&
          typeof x.serverLabel === "string" &&
          typeof x.password === "string" &&
          x.password.trim().length > 0
      )
      .slice(0, 4);
  } catch {
    return [];
  }
}

function saveRecentHistory(entries: RecentPasswordEntry[]) {
  try {
    window.localStorage.setItem(RECENT_PASSWORD_STORAGE_KEY, JSON.stringify(entries.slice(0, 4)));
  } catch {
    // ignore storage quota errors
  }
}

function modeLabel(m?: number) {
  if (m === 1) return "Match";
  if (m === 2) return "Tag";
  return "Single";
}

export function LobbyTab({ overview, accountUsername, onRefreshOverview }: LobbyTabProps) {
  const canPlay = overview.kernel_ready && overview.resources_ready;

  // Shared decks & categories
  const [decks, setDecks] = useState<DeckSummary[]>([]);
  const [deckCategories, setDeckCategories] = useState<string[]>([]);

  // MyCard Watch state
  const [watchServerId, setWatchServerId] = useState<WatchServer["id"]>("athletic");
  const [watchFilter, setWatchFilter] = useState<"started" | "waiting">("started");
  const [watchKeyword, setWatchKeyword] = useState("");
  const [rooms, setRooms] = useState<WsRoom[]>([]);
  const [wsState, setWsState] = useState<"idle" | "connecting" | "open" | "error">("idle");

  // Bot Practice state (default MyCard 超先行服 supports reliable AI# WindBot)
  const [botServerKey, setBotServerKey] = useState("mc-super-pre");
  const [botCat, setBotCat] = useState(ALL_CAT);
  const [botDeck, setBotDeck] = useState("");
  const [botAi, setBotAi] = useState("random");
  const [botMode, setBotMode] = useState<"S" | "M">("S");
  const [botNoShuffle, setBotNoShuffle] = useState(false);

  // Custom Duel state (default 超先行服)
  const [duelServerKey, setDuelServerKey] = useState<string>(() => {
    try {
      const saved = window.localStorage.getItem(CUSTOM_SERVER_STORAGE_KEY);
      if (!saved || saved === "ygo233" || saved === "ygo233-pre") return "superpre";
      return saved;
    } catch {
      return "superpre";
    }
  });
  const [mycardDuelAction, setMycardDuelAction] = useState<1 | 5>(1);
  const [duelCat, setDuelCat] = useState(ALL_CAT);
  const [duelDeck, setDuelDeck] = useState("");
  const [customNickname, setCustomNickname] = useState(accountUsername || "Player");
  const nickEditedRef = useRef(false);
  const [roomPassword, setRoomPassword] = useState("");
  const [rules, setRules] = useState<RuleState>(() => defaultRuleState());
  const [copiedPw, setCopiedPw] = useState(false);
  const [recentHistory, setRecentHistory] = useState<RecentPasswordEntry[]>(() => loadRecentHistory());

  // Custom server manager modal
  const [showServerModal, setShowServerModal] = useState(false);
  const [showPracticeModal, setShowPracticeModal] = useState(false);
  const [newSrvName, setNewSrvName] = useState("");
  const [newSrvHost, setNewSrvHost] = useState("");
  const [newSrvPort, setNewSrvPort] = useState("7911");
  const [srvNotice, setSrvNotice] = useState<{ kind: "ok" | "error"; text: string } | null>(null);

  const [notice, setNotice] = useState<{ kind: "ok" | "error"; text: string } | null>(null);

  const allServers = useMemo<ServerOption[]>(() => {
    const builtinSet = new Set(
      BUILTIN_DUEL_SERVERS.map((s) => `${s.host.trim().toLowerCase()}:${s.port}`)
    );
    const custom: ServerOption[] = overview.custom_servers
      .filter((c) => !builtinSet.has(`${c.host.trim().toLowerCase()}:${c.port}`))
      .map((c) => ({
        key: `custom:${c.id}`,
        label: `${c.name} (${c.host}:${c.port})`,
        shortLabel: c.name,
        host: c.host,
        port: c.port,
        isCustom: true,
      }));
    return [...BUILTIN_DUEL_SERVERS, ...custom];
  }, [overview.custom_servers]);

  useEffect(() => {
    if (!allServers.some((s) => s.key === duelServerKey)) {
      setDuelServerKey("superpre");
    }
  }, [allServers, duelServerKey]);

  const duelTarget = useMemo(
    () => allServers.find((s) => s.key === duelServerKey) ?? allServers[0],
    [allServers, duelServerKey]
  );

  const botTarget = useMemo(
    () => allServers.find((s) => s.key === botServerKey) ?? allServers[0],
    [allServers, botServerKey]
  );

  const isMyCardHost = (host?: string) => {
    const h = (host ?? "").trim().toLowerCase();
    return h === "tiramisu.moenext.com" || h === "tiramisu.moecube.com";
  };

  const isMyCardDuelServer = isMyCardHost(duelTarget?.host);
  const isMyCardBotServer = isMyCardHost(botTarget?.host);

  const activeWatchServer = useMemo(
    () => WATCH_SERVERS.find((s) => s.id === watchServerId) ?? WATCH_SERVERS[0],
    [watchServerId]
  );

  // Load decks & categories
  const loadDecks = useCallback(async () => {
    try {
      const [dList, cList] = await Promise.all([api.listLocalDecks(), api.listDeckCategories()]);
      setDecks(dList);
      setDeckCategories(cList);
      const preferred =
        overview.last_arena_deck && dList.some((d) => d.rel_path === overview.last_arena_deck)
          ? overview.last_arena_deck
          : dList[0]?.rel_path ?? "";
      setBotDeck((prev) => (prev && dList.some((d) => d.rel_path === prev) ? prev : preferred));
      setDuelDeck((prev) => (prev && dList.some((d) => d.rel_path === prev) ? prev : preferred));
    } catch {
      // ignore
    }
  }, [overview.last_arena_deck]);

  useEffect(() => {
    void loadDecks();
  }, [loadDecks]);

  useEffect(() => {
    let unlisten: (() => void) | undefined;
    api
      .onGameExited((evt) => {
        if (evt.mode === "deck") void loadDecks();
      })
      .then((fn) => {
        unlisten = fn;
      })
      .catch(() => {});
    return () => {
      if (unlisten) unlisten();
    };
  }, [loadDecks]);

  // Initialize nickname from accountUsername or system.conf nickname
  useEffect(() => {
    if (nickEditedRef.current) return;
    if (accountUsername && accountUsername.trim()) {
      setCustomNickname(accountUsername.trim());
      return;
    }
    api
      .loadSystemConf()
      .then((conf) => {
        if (!nickEditedRef.current && conf.nickname?.trim()) {
          setCustomNickname(conf.nickname.trim());
        }
      })
      .catch(() => {});
  }, [accountUsername]);

  // Persist selected custom duel server
  useEffect(() => {
    try {
      window.localStorage.setItem(CUSTOM_SERVER_STORAGE_KEY, duelServerKey);
    } catch {
      // ignore
    }
  }, [duelServerKey]);

  // Watch server switching resets athletic to started-only
  useEffect(() => {
    if (activeWatchServer.watchOnly) {
      setWatchFilter("started");
    }
  }, [activeWatchServer.watchOnly]);

  // WebSocket live rooms feed
  useEffect(() => {
    const url = `${activeWatchServer.wsUrl}/?filter=${watchFilter}`;
    setWsState("connecting");
    setRooms([]);
    let closed = false;
    const ws = new WebSocket(url);

    ws.onopen = () => {
      if (!closed) setWsState("open");
    };
    ws.onerror = () => {
      if (!closed) setWsState("error");
    };
    ws.onclose = () => {
      if (!closed) setWsState("idle");
    };
    ws.onmessage = (ev) => {
      try {
        const msg = JSON.parse(String(ev.data)) as {
          event?: string;
          data?: WsRoom | WsRoom[] | string;
        };
        if (msg.event === "init" && Array.isArray(msg.data)) {
          setRooms(msg.data);
        } else if (
          msg.event === "create" &&
          msg.data &&
          !Array.isArray(msg.data) &&
          typeof msg.data === "object"
        ) {
          const item = msg.data;
          setRooms((prev) => [item, ...prev.filter((r) => r.id !== item.id)]);
        } else if (
          msg.event === "update" &&
          msg.data &&
          !Array.isArray(msg.data) &&
          typeof msg.data === "object"
        ) {
          const item = msg.data;
          setRooms((prev) => prev.map((r) => (r.id === item.id ? item : r)));
        } else if (msg.event === "delete" && typeof msg.data === "string") {
          const id = msg.data;
          setRooms((prev) => prev.filter((r) => r.id !== id));
        }
      } catch {
        // ignore malformed frames
      }
    };

    return () => {
      closed = true;
      ws.close();
    };
  }, [activeWatchServer.wsUrl, watchFilter]);

  const deckCatMeta = useMemo(() => {
    const set = new Set<string>(deckCategories);
    let hasUncategorized = false;
    for (const d of decks) {
      if (d.category) set.add(d.category);
      else hasUncategorized = true;
    }
    return {
      list: Array.from(set).sort((a, b) => a.localeCompare(b, "zh-CN")),
      hasUncategorized,
    };
  }, [decks, deckCategories]);

  const filterDecksByCat = useCallback(
    (cat: string) => {
      if (cat === ALL_CAT) return decks;
      if (cat === UNCATEGORIZED) return decks.filter((d) => !d.category);
      return decks.filter((d) => d.category === cat);
    },
    [decks]
  );

  const botDeckOptions = useMemo(() => filterDecksByCat(botCat), [filterDecksByCat, botCat]);
  const duelDeckOptions = useMemo(() => filterDecksByCat(duelCat), [filterDecksByCat, duelCat]);

  const filteredRooms = useMemo(() => {
    const q = watchKeyword.trim().toLowerCase();
    if (!q) return rooms;
    return rooms.filter((r) => {
      const titleHit = (r.title ?? "").toLowerCase().includes(q);
      const userHit = (r.users ?? []).some((u) => (u.username ?? "").toLowerCase().includes(q));
      return titleHit || userHit;
    });
  }, [rooms, watchKeyword]);

  const handlePasswordChange = (val: string) => {
    setRoomPassword(val);
    setRules(parseRuleFlagsFromPassword(val));
  };

  const updateRule = (patch: Partial<RuleState>) => {
    setRules((prev) => {
      const next = { ...prev, ...patch };
      if (patch.mode && patch.startLp === undefined) {
        if (prev.startLp === 8000 && patch.mode === "T") next.startLp = 16000;
        else if (prev.startLp === 16000 && patch.mode !== "T") next.startLp = 8000;
      }
      setRoomPassword((pw) => composePasswordWithRules(pw, next));
      return next;
    });
  };

  const handleRandomSuffix = () => {
    const code = Math.floor(1000 + Math.random() * 9000);
    const hashIdx = roomPassword.indexOf("#");
    if (hashIdx >= 0) {
      setRoomPassword(`${roomPassword.slice(0, hashIdx + 1)}${code}`);
    } else {
      setRoomPassword(composePasswordWithRules(String(code), rules));
    }
  };

  const handleCopyPassword = async () => {
    const text = roomPassword.trim();
    if (!text) return;
    try {
      await navigator.clipboard.writeText(text);
      setCopiedPw(true);
      window.setTimeout(() => setCopiedPw(false), 1500);
    } catch {
      setNotice({ kind: "error", text: "复制失败，请手动选中复制。" });
    }
  };

  const pushRecentHistory = (srv: ServerOption, pw: string) => {
    const trimmed = pw.trim();
    if (!trimmed) return;
    setRecentHistory((prev) => {
      const next: RecentPasswordEntry[] = [
        { serverKey: srv.key, serverLabel: srv.shortLabel, password: trimmed, ts: Date.now() },
        ...prev.filter((item) => item.password !== trimmed),
      ].slice(0, 4);
      saveRecentHistory(next);
      return next;
    });
  };

  const removeHistoryEntry = (idx: number) => {
    setRecentHistory((prev) => {
      const next = prev.filter((_, i) => i !== idx);
      saveRecentHistory(next);
      return next;
    });
  };

  const handleApplyHistory = (entry: RecentPasswordEntry) => {
    if (allServers.some((s) => s.key === entry.serverKey)) {
      setDuelServerKey(entry.serverKey);
    }
    setRoomPassword(entry.password);
    setRules(parseRuleFlagsFromPassword(entry.password));
  };

  const handleWatchOrJoinRoom = async (roomId: string, watchOnly: boolean) => {
    setNotice(null);
    try {
      const pid = await api.launchServerRoom({
        host: activeWatchServer.host,
        port: activeWatchServer.port,
        password: roomId,
        nickname: customNickname.trim() || undefined,
        deckRelPath: duelDeck || undefined,
        autoWatch: false,
        mycardAction: 3,
      });
      setNotice({
        kind: "ok",
        text: watchOnly
          ? `已启动观战 ${activeWatchServer.label} 房间（PID: ${pid}）`
          : `已加入 ${activeWatchServer.label} 房间（PID: ${pid}）`,
      });
      await onRefreshOverview();
    } catch (e) {
      setNotice({ kind: "error", text: String(e) });
    }
  };

  const handleStartBot = async () => {
    if (!botTarget?.host) return;
    setNotice(null);
    try {
      const aiLabel = botAi === "random" ? "随机 AI" : botAi;
      const pid = await api.launchServerRoom({
        host: botTarget.host,
        port: botTarget.port,
        nickname: customNickname.trim() || undefined,
        deckRelPath: botDeck || undefined,
        roomOptions: {
          mode: botMode,
          no_check_deck: false,
          no_shuffle_deck: botNoShuffle,
          no_watch: false,
          room_name: "",
          ai_bot: botAi,
        },
      });
      setNotice({
        kind: "ok",
        text: `已连接 ${botTarget.shortLabel} 开启人机对练（${aiLabel}，PID: ${pid}）`,
      });
      await onRefreshOverview();
    } catch (e) {
      setNotice({ kind: "error", text: String(e) });
    }
  };

  const handleJoinCustomRoom = async () => {
    if (!duelTarget?.host) {
      setNotice({ kind: "error", text: "请先选择目标服务器。" });
      return;
    }
    setNotice(null);
    const pw = roomPassword.trim();
    try {
      if (isMyCardDuelServer) {
        const pid =
          mycardDuelAction === 1
            ? await api.launchServerRoom({
                host: duelTarget.host,
                port: duelTarget.port,
                password: pw || undefined,
                deckRelPath: duelDeck || undefined,
                mycardAction: 1,
                roomOptions: {
                  mode: rules.mode,
                  rule_ot: rules.pool || undefined,
                  start_lp: rules.startLp,
                  no_check_deck: rules.noCheck,
                  no_shuffle_deck: rules.noShuffle,
                  no_watch: rules.noWatch,
                  no_banlist: rules.noBanlist,
                  room_name: pw,
                },
              })
            : await api.launchServerRoom({
                host: duelTarget.host,
                port: duelTarget.port,
                password: pw,
                deckRelPath: duelDeck || undefined,
                mycardAction: 5,
              });
        if (pw) pushRecentHistory(duelTarget, pw);
        setNotice({
          kind: "ok",
          text:
            mycardDuelAction === 1
              ? `已在 ${duelTarget.shortLabel} 创建房间（PID: ${pid}）`
              : `已按房名加入 ${duelTarget.shortLabel}「${pw}」（PID: ${pid}）`,
        });
      } else {
        const pid = await api.launchServerRoom({
          host: duelTarget.host,
          port: duelTarget.port,
          password: pw,
          nickname: customNickname.trim() || undefined,
          deckRelPath: duelDeck || undefined,
        });
        if (pw) pushRecentHistory(duelTarget, pw);
        setNotice({
          kind: "ok",
          text: pw
            ? `已连接 ${duelTarget.shortLabel} 房间「${pw}」（PID: ${pid}）`
            : `已连接 ${duelTarget.shortLabel}（PID: ${pid}）`,
        });
      }
      await onRefreshOverview();
    } catch (e) {
      setNotice({ kind: "error", text: String(e) });
    }
  };

  const handleAddCustomServer = async () => {
    const host = newSrvHost.trim();
    const port = Number.parseInt(newSrvPort, 10);
    if (!host || !Number.isFinite(port) || port < 1 || port > 65535) {
      setSrvNotice({ kind: "error", text: "请填写有效的域名/IP 与端口（1–65535）。" });
      return;
    }
    const entry: CustomServerEntry = {
      id: `${Date.now()}`,
      name: newSrvName.trim() || `${host}:${port}`,
      host,
      port,
    };
    const next = [...overview.custom_servers, entry];
    try {
      await api.saveCustomServers(next);
      setDuelServerKey(`custom:${entry.id}`);
      setNewSrvName("");
      setNewSrvHost("");
      setNewSrvPort("7911");
      setSrvNotice({ kind: "ok", text: `已添加服务器「${entry.name}」` });
      await onRefreshOverview();
    } catch (e) {
      setSrvNotice({ kind: "error", text: String(e) });
    }
  };

  const handleDeleteCustomServer = async (id: string) => {
    const next = overview.custom_servers.filter((s) => s.id !== id);
    try {
      await api.saveCustomServers(next);
      if (duelServerKey === `custom:${id}`) setDuelServerKey("superpre");
      if (botServerKey === `custom:${id}`) setBotServerKey("mc-super-pre");
      setSrvNotice({ kind: "ok", text: "已删除自定义服务器" });
      await onRefreshOverview();
    } catch (e) {
      setSrvNotice({ kind: "error", text: String(e) });
    }
  };

  return (
    <div className="lobby-root">
      <div className="lobby-split">
        {/* Left Column: MyCard Watch (compact) + WindBot Practice */}
        <div className="lobby-left-col">
          <section className="glass-card lobby-watch-card">
            <div className="row-between" style={{ gap: 6, flexShrink: 0 }}>
              <div className="row-gap" style={{ gap: 6, flexWrap: "nowrap" }}>
                <Radio size={14} color={wsState === "open" ? "#34D399" : "#FB5A68"} />
                <h2 className="card-title" style={{ margin: 0, fontSize: 14 }}>
                  MyCard 观战 ({filteredRooms.length})
                </h2>
              </div>
              <div className="tabs" style={{ flexShrink: 0 }}>
                {WATCH_SERVERS.map((s) => (
                  <button
                    key={s.id}
                    className={`tab-btn ${watchServerId === s.id ? "tab-btn--active" : ""}`}
                    style={{ padding: "2px 8px", fontSize: 11.5 }}
                    onClick={() => setWatchServerId(s.id)}
                  >
                    {s.label}
                  </button>
                ))}
              </div>
            </div>

            <div className="row-between" style={{ gap: 6, flexShrink: 0 }}>
              {!activeWatchServer.watchOnly ? (
                <div className="tabs" style={{ flexShrink: 0 }}>
                  <button
                    className={`tab-btn ${watchFilter === "started" ? "tab-btn--active" : ""}`}
                    style={{ padding: "2px 8px", fontSize: 11 }}
                    onClick={() => setWatchFilter("started")}
                  >
                    决斗中
                  </button>
                  <button
                    className={`tab-btn ${watchFilter === "waiting" ? "tab-btn--active" : ""}`}
                    style={{ padding: "2px 8px", fontSize: 11 }}
                    onClick={() => setWatchFilter("waiting")}
                  >
                    等待中
                  </button>
                </div>
              ) : (
                <span style={{ fontSize: 11, color: "var(--text-muted)", flexShrink: 0 }}>
                  竞技对局实时观战
                </span>
              )}
              <input
                className="input"
                style={{ minHeight: 28, padding: "2px 8px", fontSize: 12, flex: 1, minWidth: 0, maxWidth: 190 }}
                value={watchKeyword}
                onChange={(e) => setWatchKeyword(e.target.value)}
                placeholder="搜玩家 / 房名"
              />
            </div>

            <div className="lobby-watch-scroll">
              {filteredRooms.length === 0 ? (
                <div style={{ fontSize: 12, color: "var(--text-muted)", padding: "10px 2px" }}>
                  {wsState === "connecting"
                    ? "正在连接实时房间流…"
                    : wsState === "error"
                    ? "房间列表连接失败"
                    : "当前筛选下暂无房间"}
                </div>
              ) : (
                filteredRooms.map((r) => {
                  const players = (r.users ?? []).map((u) => u.username || "?").join(" vs ");
                  const watchOnly = watchFilter === "started" || activeWatchServer.watchOnly;
                  return (
                    <div key={r.id} className="list-item lobby-watch-item">
                      <div style={{ minWidth: 0, flex: 1 }}>
                        <div className="list-item__title">{players || r.title || r.id}</div>
                        <div className="list-item__meta">
                          {modeLabel(r.options?.mode)} · LP {r.options?.start_lp ?? 8000}
                          {r.title && players ? ` · ${r.title}` : ""}
                        </div>
                      </div>
                      <button
                        className={`btn btn--xs ${watchOnly ? "" : "btn--primary"}`}
                        style={{ flexShrink: 0, padding: "3px 9px" }}
                        disabled={!canPlay}
                        onClick={() => void handleWatchOrJoinRoom(r.id, watchOnly)}
                      >
                        {watchOnly ? <Eye size={12} /> : <LogIn size={12} />}
                        {watchOnly ? "观战" : "加入"}
                      </button>
                    </div>
                  );
                })
              )}
            </div>
          </section>

          <section className="glass-card lobby-bot-card">
            <div className="row-between" style={{ gap: 8, flexShrink: 0 }}>
              <h2 className="card-title" style={{ margin: 0, fontSize: 14 }}>
                <Bot size={15} color="#38BDF8" />
                人机对练
              </h2>
              <select
                className="select"
                style={{ width: 170, minHeight: 30, padding: "2px 26px 2px 8px", fontSize: 12 }}
                value={botServerKey}
                onChange={(e) => setBotServerKey(e.target.value)}
              >
                {allServers.map((s) => (
                  <option key={s.key} value={s.key}>
                    {s.shortLabel}
                  </option>
                ))}
              </select>
            </div>

            <div className="lobby-row-2">
              <select
                className="select"
                style={{ width: 118, minHeight: 32, padding: "3px 24px 3px 8px", fontSize: 12, flexShrink: 0 }}
                value={botCat}
                onChange={(e) => {
                  const nextCat = e.target.value;
                  setBotCat(nextCat);
                  const list = filterDecksByCat(nextCat);
                  if (list.length > 0 && !list.some((d) => d.rel_path === botDeck)) {
                    setBotDeck(list[0].rel_path);
                  }
                }}
              >
                <option value={ALL_CAT}>全部分类</option>
                {deckCatMeta.hasUncategorized && <option value={UNCATEGORIZED}>未分类</option>}
                {deckCatMeta.list.map((c) => (
                  <option key={c} value={c}>
                    {c}
                  </option>
                ))}
              </select>
              <select
                className="select"
                style={{ flex: 1, minWidth: 0, minHeight: 32, padding: "3px 24px 3px 8px", fontSize: 12 }}
                value={botDeck}
                onChange={(e) => setBotDeck(e.target.value)}
              >
                <option value="">沿用上次卡组</option>
                {botDeckOptions.map((d) => (
                  <option key={d.rel_path} value={d.rel_path}>
                    {d.name} ({d.main_count}/{d.extra_count}/{d.side_count})
                  </option>
                ))}
              </select>
            </div>

            <div className="lobby-bot-opts">
              <select
                className="select"
                style={{ flex: 1, minWidth: 0, minHeight: 32, padding: "3px 24px 3px 8px", fontSize: 12 }}
                value={botAi}
                onChange={(e) => setBotAi(e.target.value)}
              >
                {WINDBOT_PRESETS.map((b) => (
                  <option key={b.value} value={b.value}>
                    AI：{b.label}
                  </option>
                ))}
              </select>
              <select
                className="select"
                style={{ width: 92, minHeight: 32, padding: "3px 22px 3px 8px", fontSize: 12, flexShrink: 0 }}
                value={botMode}
                disabled={isMyCardBotServer}
                onChange={(e) => setBotMode(e.target.value as "S" | "M")}
              >
                <option value="S">单局 (S)</option>
                <option value="M">比赛 (M)</option>
              </select>
              <label className="checkbox-label" style={{ fontSize: 12, flexShrink: 0, opacity: isMyCardBotServer ? 0.55 : 1 }}>
                <input
                  type="checkbox"
                  checked={botNoShuffle}
                  disabled={isMyCardBotServer}
                  onChange={(e) => setBotNoShuffle(e.target.checked)}
                />
                不洗切 (NS)
              </label>
            </div>

            <div style={{ marginTop: "auto", display: "flex", justifyContent: "flex-end", gap: 8, flexShrink: 0 }}>
              <button
                className="btn btn--crimson"
                style={{ padding: "7px 14px", fontSize: 12.5, flexShrink: 0 }}
                disabled={!canPlay || decks.length === 0}
                onClick={() => setShowPracticeModal(true)}
                title="离线自选起手练习，支持无手坑 / 自动手坑模式"
              >
                <Sparkles size={14} />
                自选起手练习
              </button>
              <button
                className="btn btn--primary"
                style={{ padding: "7px 14px", fontSize: 12.5, flexShrink: 0 }}
                disabled={!canPlay || !botTarget?.host}
                onClick={() => void handleStartBot()}
              >
                <Bot size={14} />
                开始人机对练
              </button>
            </div>
          </section>
        </div>

        {/* Right Column: Custom Password Duel */}
        <section className="glass-card lobby-duel-card">
          <div className="row-between" style={{ gap: 8, flexShrink: 0 }}>
            <h2 className="card-title" style={{ margin: 0, fontSize: 14.5 }}>
              <Swords size={15} color="#38BDF8" />
              自定义对战
            </h2>
            <button
              className="btn btn--xs"
              onClick={() => {
                setSrvNotice(null);
                setShowServerModal(true);
              }}
            >
              <Server size={12} />
              管理服务器
            </button>
          </div>

          <div className="lobby-duel-body">
            <div className="field">
              <label className="field__label">目标服务器</label>
              <select
                className="select"
                style={{ minHeight: 34, padding: "4px 28px 4px 10px", fontSize: 12.5 }}
                value={duelServerKey}
                onChange={(e) => setDuelServerKey(e.target.value)}
              >
                {allServers.map((s) => (
                  <option key={s.key} value={s.key}>
                    {s.label}
                  </option>
                ))}
              </select>
            </div>

            <div className="lobby-duel-grid2">
              <div className="field">
                <label className="field__label">玩家昵称</label>
                <input
                  className="input"
                  style={{ minHeight: 34, padding: "4px 10px", fontSize: 12.5 }}
                  value={customNickname}
                  onChange={(e) => {
                    nickEditedRef.current = true;
                    setCustomNickname(e.target.value);
                  }}
                  placeholder="游戏内显示名称"
                />
              </div>
              <div className="field">
                <label className="field__label">使用卡组</label>
                <div className="lobby-row-2">
                  <select
                    className="select"
                    style={{ width: 90, minHeight: 34, padding: "4px 22px 4px 7px", fontSize: 12, flexShrink: 0 }}
                    value={duelCat}
                    onChange={(e) => {
                      const nextCat = e.target.value;
                      setDuelCat(nextCat);
                      const list = filterDecksByCat(nextCat);
                      if (list.length > 0 && !list.some((d) => d.rel_path === duelDeck)) {
                        setDuelDeck(list[0].rel_path);
                      }
                    }}
                  >
                    <option value={ALL_CAT}>全部</option>
                    {deckCatMeta.hasUncategorized && <option value={UNCATEGORIZED}>未分类</option>}
                    {deckCatMeta.list.map((c) => (
                      <option key={c} value={c}>
                        {c}
                      </option>
                    ))}
                  </select>
                  <select
                    className="select"
                    style={{ flex: 1, minWidth: 0, minHeight: 34, padding: "4px 24px 4px 7px", fontSize: 12 }}
                    value={duelDeck}
                    onChange={(e) => setDuelDeck(e.target.value)}
                  >
                    <option value="">沿用上次</option>
                    {duelDeckOptions.map((d) => (
                      <option key={d.rel_path} value={d.rel_path}>
                        {d.name}
                      </option>
                    ))}
                  </select>
                </div>
              </div>
            </div>

            <div className="field">
              <div className="row-between">
                <label className="field__label" style={{ margin: 0 }}>
                  {isMyCardDuelServer ? "房间名称" : "房间密码"}
                </label>
                {isMyCardDuelServer ? (
                  <div className="tabs">
                    <button
                      type="button"
                      className={`tab-btn ${mycardDuelAction === 1 ? "tab-btn--active" : ""}`}
                      style={{ padding: "1px 7px", fontSize: 11 }}
                      onClick={() => setMycardDuelAction(1)}
                    >
                      创建房间
                    </button>
                    <button
                      type="button"
                      className={`tab-btn ${mycardDuelAction === 5 ? "tab-btn--active" : ""}`}
                      style={{ padding: "1px 7px", fontSize: 11 }}
                      onClick={() => setMycardDuelAction(5)}
                    >
                      按房名加入
                    </button>
                  </div>
                ) : (
                  <span style={{ fontSize: 11, color: "var(--text-muted)" }}>
                    双方输入相同密码即可进入同一房间
                  </span>
                )}
              </div>
              <div className="row-gap" style={{ flexWrap: "nowrap", gap: 6 }}>
                <input
                  className="input"
                  style={{ flex: 1, minWidth: 0, minHeight: 33, padding: "4px 10px", fontSize: 12.5 }}
                  value={roomPassword}
                  onChange={(e) => handlePasswordChange(e.target.value)}
                  placeholder={
                    isMyCardDuelServer
                      ? mycardDuelAction === 1
                        ? "输入公开房名（留空默认昵称的房间）"
                        : "输入要加入的 MyCard 房名"
                      : "如 M,TIME999#1234（留空随机）"
                  }
                  onKeyDown={(e) => {
                    if (e.key === "Enter" && canPlay && duelTarget?.host) {
                      void handleJoinCustomRoom();
                    }
                  }}
                />
                <button
                  className="btn btn--xs"
                  style={{ minHeight: 33, padding: "0 9px", flexShrink: 0 }}
                  disabled={!roomPassword.trim()}
                  onClick={() => void handleCopyPassword()}
                  title="复制房间密码发给对手"
                >
                  {copiedPw ? <Check size={12} color="#34D399" /> : <Copy size={12} />}
                  {copiedPw ? "已复制" : "复制"}
                </button>
                {!isMyCardDuelServer && (
                  <button
                    className="btn btn--xs"
                    style={{ minHeight: 33, padding: "0 9px", flexShrink: 0 }}
                    onClick={handleRandomSuffix}
                    title="生成随机房间号（保留规则前缀）"
                  >
                    <Dices size={12} />
                    随机
                  </button>
                )}
              </div>

              {recentHistory.length > 0 && (
                <div className="lobby-history-row">
                  <span className="lobby-history-label">
                    <Clock size={11} />
                    最近：
                  </span>
                  {recentHistory.map((entry, idx) => (
                    <span
                      key={`${entry.serverKey}-${entry.password}`}
                      className="lobby-history-chip"
                      title={`${entry.serverLabel} · ${entry.password}`}
                    >
                      <button
                        type="button"
                        className="lobby-history-chip__btn"
                        onClick={() => handleApplyHistory(entry)}
                      >
                        {entry.password}
                      </button>
                      <button
                        type="button"
                        className="lobby-history-chip__del"
                        onClick={() => removeHistoryEntry(idx)}
                        title="移除记录"
                      >
                        <X size={10} />
                      </button>
                    </span>
                  ))}
                </div>
              )}
            </div>

            <div className="sub-panel lobby-rule-box">
              <div className="row-between" style={{ gap: 8 }}>
                <span style={{ fontSize: 12, fontWeight: 600, color: "var(--text-secondary)" }}>
                  规则快捷助手
                </span>
                <div className="tabs">
                  {(
                    [
                      ["M", "比赛 (M)"],
                      ["S", "单局 (S)"],
                      ["T", "双打 (T)"],
                    ] as const
                  ).map(([code, label]) => (
                    <button
                      key={code}
                      className={`tab-btn ${rules.mode === code ? "tab-btn--active" : ""}`}
                      style={{ padding: "2px 8px", fontSize: 11.5 }}
                      onClick={() => updateRule({ mode: code })}
                    >
                      {label}
                    </button>
                  ))}
                </div>
              </div>

              <div className="lobby-rule-grid">
                <div className="field">
                  <label className="field__label">卡池</label>
                  <select
                    className="select"
                    style={{ minHeight: 30, padding: "2px 24px 2px 8px", fontSize: 12 }}
                    value={rules.pool}
                    onChange={(e) =>
                      updateRule({ pool: e.target.value as RuleState["pool"] })
                    }
                  >
                    <option value="">默认</option>
                    <option value="OCG">OCG</option>
                    <option value="TCG">TCG</option>
                    <option value="OT">OT (OCG+TCG)</option>
                    <option value="SC">简中 (SC)</option>
                  </select>
                </div>

                <div className="field">
                  <div className="row-between" style={{ gap: 4 }}>
                    <label className="field__label" style={{ margin: 0 }}>
                      时间 (秒)
                    </label>
                    <div className="lobby-time-chips">
                      {TIME_CHIPS.map((sec) => (
                        <button
                          key={sec}
                          type="button"
                          className={`lobby-time-chip ${
                            rules.timeLimit === sec ? "lobby-time-chip--active" : ""
                          }`}
                          onClick={() => updateRule({ timeLimit: sec })}
                        >
                          {sec}
                        </button>
                      ))}
                    </div>
                  </div>
                  <input
                    className="input"
                    type="number"
                    min={30}
                    max={9999}
                    style={{ minHeight: 30, padding: "2px 8px", fontSize: 12 }}
                    value={rules.timeLimit}
                    onChange={(e) =>
                      updateRule({ timeLimit: Number.parseInt(e.target.value, 10) || 180 })
                    }
                  />
                </div>

                <div className="field">
                  <label className="field__label">初始 LP</label>
                  <input
                    className="input"
                    type="number"
                    min={100}
                    step={1000}
                    style={{ minHeight: 30, padding: "2px 8px", fontSize: 12 }}
                    value={rules.startLp}
                    onChange={(e) =>
                      updateRule({ startLp: Number.parseInt(e.target.value, 10) || 8000 })
                    }
                  />
                </div>
              </div>

              <div className="lobby-flags-row">
                <label className="checkbox-label" style={{ fontSize: 12 }}>
                  <input
                    type="checkbox"
                    checked={rules.noBanlist}
                    onChange={(e) => updateRule({ noBanlist: e.target.checked })}
                  />
                  无禁限 (NF)
                </label>
                <label className="checkbox-label" style={{ fontSize: 12 }}>
                  <input
                    type="checkbox"
                    checked={rules.noCheck}
                    onChange={(e) => updateRule({ noCheck: e.target.checked })}
                  />
                  不检查卡组 (NC)
                </label>
                <label className="checkbox-label" style={{ fontSize: 12 }}>
                  <input
                    type="checkbox"
                    checked={rules.noShuffle}
                    onChange={(e) => updateRule({ noShuffle: e.target.checked })}
                  />
                  不洗切 (NS)
                </label>
                <label className="checkbox-label" style={{ fontSize: 12 }}>
                  <input
                    type="checkbox"
                    checked={rules.noWatch}
                    onChange={(e) => updateRule({ noWatch: e.target.checked })}
                  />
                  禁止观战 (NW)
                </label>
              </div>
            </div>
          </div>

          <div className="row-between lobby-duel-footer">
            <span className="lobby-target-text">
              目标：{duelTarget ? `${duelTarget.host}:${duelTarget.port}` : "未选择"}
            </span>
            <button
              className="btn btn--primary"
              style={{ padding: "7px 16px", fontSize: 12.5 }}
              disabled={!canPlay || !duelTarget?.host}
              onClick={() => void handleJoinCustomRoom()}
            >
              <LogIn size={14} />
              {isMyCardDuelServer
                ? mycardDuelAction === 1
                  ? "创建 MyCard 房间"
                  : "按房名加入"
                : "进入自定义房间"}
            </button>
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

      {showServerModal && (
        <div className="modal-backdrop" onClick={() => setShowServerModal(false)}>
          <div className="modal-card" onClick={(e) => e.stopPropagation()}>
            <div className="row-between" style={{ marginBottom: 12 }}>
              <h3 className="card-title" style={{ margin: 0 }}>
                <Globe size={16} color="#38BDF8" />
                管理自定义 SRVPro 服务器
              </h3>
              <button className="btn btn--xs" onClick={() => setShowServerModal(false)}>
                <X size={14} />
              </button>
            </div>

            <div className="row-gap" style={{ flexWrap: "nowrap", marginBottom: 10, gap: 6 }}>
              <input
                className="input"
                style={{ flex: 1, minHeight: 34, padding: "4px 8px", fontSize: 12 }}
                value={newSrvName}
                onChange={(e) => setNewSrvName(e.target.value)}
                placeholder="备注名"
              />
              <input
                className="input"
                style={{ flex: 1.5, minHeight: 34, padding: "4px 8px", fontSize: 12 }}
                value={newSrvHost}
                onChange={(e) => setNewSrvHost(e.target.value)}
                placeholder="域名或 IP"
              />
              <input
                className="input"
                style={{ width: 72, minHeight: 34, padding: "4px 8px", fontSize: 12 }}
                value={newSrvPort}
                onChange={(e) => setNewSrvPort(e.target.value)}
                placeholder="端口"
              />
              <button
                className="btn btn--primary btn--xs"
                style={{ minHeight: 34, padding: "0 10px", flexShrink: 0 }}
                onClick={() => void handleAddCustomServer()}
              >
                <Plus size={13} />
                添加
              </button>
            </div>

            {srvNotice && (
              <div
                className={`banner banner--${srvNotice.kind}`}
                style={{ marginBottom: 10, padding: "6px 10px", fontSize: 12 }}
              >
                {srvNotice.text}
              </div>
            )}

            <div className="scroll-list" style={{ maxHeight: 220 }}>
              {overview.custom_servers.length === 0 ? (
                <div style={{ fontSize: 12, color: "var(--text-muted)", padding: "12px 0", textAlign: "center" }}>
                  暂无自定义服务器
                </div>
              ) : (
                overview.custom_servers.map((c) => (
                  <div key={c.id} className="list-item dr-item">
                    <div style={{ minWidth: 0 }}>
                      <div className="list-item__title">{c.name}</div>
                      <div className="list-item__meta">
                        {c.host}:{c.port}
                      </div>
                    </div>
                    <button
                      className="btn btn--danger btn--xs"
                      onClick={() => void handleDeleteCustomServer(c.id)}
                      title="删除服务器"
                    >
                      <Trash2 size={12} />
                    </button>
                  </div>
                ))
              )}
            </div>
          </div>
        </div>
      )}
      {showPracticeModal && (
        <CustomHandPracticeModal
          decks={decks}
          initialDeckRel={botDeck || duelDeck}
          username={customNickname || accountUsername || "Player"}
          onClose={() => setShowPracticeModal(false)}
          onLaunched={(pid, htMode) => {
            setNotice({
              kind: "ok",
              text: `已启动离线自选起手练习（${htMode ? "自动手坑模式" : "无手坑模式"}，PID: ${pid}）`,
            });
          }}
        />
      )}
    </div>
  );
}
