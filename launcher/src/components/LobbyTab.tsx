import { useEffect, useMemo, useState } from "react";
import { Globe, Eye, Plus, Trash2, Bot, Radio, LogIn } from "lucide-react";
import { api } from "../api/tauri";
import type { AppOverview, CustomServerEntry, DeckSummary } from "../types/api";

interface LobbyTabProps {
  overview: AppOverview;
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

interface PresetServer {
  id: string;
  label: string;
  host: string;
  port: number;
  wsUrl?: string;
  defaultWatch?: boolean;
}

const PRESET_SERVERS: PresetServer[] = [
  {
    id: "mc-entertain",
    label: "MyCard 娱乐服",
    host: "tiramisu.moenext.com",
    port: 7911,
    wsUrl: "wss://tiramisu.moecube.com:7923",
  },
  {
    id: "mc-super-pre",
    label: "MyCard 超先行",
    host: "tiramisu.moenext.com",
    port: 27911,
    wsUrl: "wss://tiramisu.moecube.com:27923",
  },
  {
    id: "mc-athletic",
    label: "MyCard 竞技观战",
    host: "tiramisu.moenext.com",
    port: 8911,
    wsUrl: "wss://tiramisu.moecube.com:8923",
    defaultWatch: true,
  },
  { id: "ygo233", label: "233服", host: "s1.ygo233.com", port: 233 },
  { id: "ygo233-pre", label: "233先行服", host: "s1.ygo233.com", port: 23333 },
  { id: "custom", label: "自定义 SRVPro", host: "", port: 7911 },
];

const WINDBOT_PRESETS = [
  "琪露诺",
  "悠悠",
  "永远之魂",
  "艾克莉西娅",
  "谜之剑士LV4",
  "玻璃女巫",
  "MAX龍果",
  "幻煌果",
  "偷摸灵兽幽灵",
];

function modeLabel(m?: number) {
  if (m === 1) return "Match";
  if (m === 2) return "Tag";
  return "Single";
}

export function LobbyTab({ overview, onRefreshOverview }: LobbyTabProps) {
  const [serverId, setServerId] = useState("mc-entertain");
  const [roomFilter, setRoomFilter] = useState<"waiting" | "started">("waiting");
  const [keyword, setKeyword] = useState("");
  const [rooms, setRooms] = useState<WsRoom[]>([]);
  const [wsState, setWsState] = useState<"idle" | "connecting" | "open" | "error">("idle");

  // Room creator state
  const [roomMode, setRoomMode] = useState<"S" | "M" | "T">("S");
  const [ruleOt, setRuleOt] = useState("OT");
  const [startLp, setStartLp] = useState(8000);
  const [noCheck, setNoCheck] = useState(false);
  const [noShuffle, setNoShuffle] = useState(false);
  const [roomName, setRoomName] = useState("");
  const [aiBot, setAiBot] = useState(WINDBOT_PRESETS[0]);
  const [decks, setDecks] = useState<DeckSummary[]>([]);
  const [selectedDeck, setSelectedDeck] = useState("");

  // Custom SRVPro state
  const [customHost, setCustomHost] = useState("");
  const [customPort, setCustomPort] = useState("7911");
  const [customName, setCustomName] = useState("");
  const [selectedCustomId, setSelectedCustomId] = useState<string>(
    overview.custom_servers[0]?.id ?? ""
  );
  const [notice, setNotice] = useState<{ kind: "ok" | "error"; text: string } | null>(null);

  const canPlay = overview.kernel_ready && overview.resources_ready;
  const activePreset = PRESET_SERVERS.find((s) => s.id === serverId) ?? PRESET_SERVERS[0];
  const activeCustom = overview.custom_servers.find((c) => c.id === selectedCustomId);

  const targetHost = serverId === "custom" ? activeCustom?.host ?? "" : activePreset.host;
  const targetPort = serverId === "custom" ? activeCustom?.port ?? 7911 : activePreset.port;

  useEffect(() => {
    api.listLocalDecks().then((list) => {
      setDecks(list);
      if (!selectedDeck && list[0]) setSelectedDeck(list[0].rel_path);
    }).catch(() => {});
  }, [selectedDeck]);

  useEffect(() => {
    if (activePreset.defaultWatch) {
      setRoomFilter("started");
    }
  }, [activePreset.defaultWatch]);

  useEffect(() => {
    if (!activePreset.wsUrl) {
      setRooms([]);
      setWsState("idle");
      return;
    }
    const url = `${activePreset.wsUrl}/?filter=${roomFilter}`;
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
        const msg = JSON.parse(String(ev.data)) as { event?: string; data?: WsRoom | WsRoom[] | string };
        if (msg.event === "init" && Array.isArray(msg.data)) {
          setRooms(msg.data);
        } else if (msg.event === "create" && msg.data && !Array.isArray(msg.data) && typeof msg.data === "object") {
          const item = msg.data;
          setRooms((prev) => [item, ...prev.filter((r) => r.id !== item.id)]);
        } else if (msg.event === "update" && msg.data && !Array.isArray(msg.data) && typeof msg.data === "object") {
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
  }, [activePreset.wsUrl, roomFilter]);

  const filteredRooms = useMemo(() => {
    const q = keyword.trim().toLowerCase();
    if (!q) return rooms;
    return rooms.filter((r) => {
      const titleHit = (r.title ?? "").toLowerCase().includes(q);
      const userHit = (r.users ?? []).some((u) => (u.username ?? "").toLowerCase().includes(q));
      return titleHit || userHit;
    });
  }, [rooms, keyword]);

  const handleJoinRoom = async (password: string, autoWatch = false) => {
    if (!targetHost) return;
    setNotice(null);
    try {
      const pid = await api.launchServerRoom({
        host: targetHost,
        port: targetPort,
        password,
        deckRelPath: selectedDeck || undefined,
        autoWatch,
      });
      setNotice({ kind: "ok", text: `已启动客户端连接 ${targetHost}:${targetPort}（PID: ${pid}）` });
      await onRefreshOverview();
    } catch (e) {
      setNotice({ kind: "error", text: String(e) });
    }
  };

  const handleCreateRoom = async (isAi = false) => {
    if (!targetHost) {
      setNotice({ kind: "error", text: "请先选择或添加目标服务器。" });
      return;
    }
    setNotice(null);
    try {
      const pid = await api.launchServerRoom({
        host: targetHost,
        port: targetPort,
        deckRelPath: selectedDeck || undefined,
        roomOptions: {
          mode: roomMode,
          rule_ot: ruleOt,
          start_lp: startLp,
          no_check_deck: noCheck,
          no_shuffle_deck: noShuffle,
          no_watch: false,
          room_name: roomName.trim(),
          ai_bot: isAi ? aiBot : undefined,
        },
      });
      setNotice({
        kind: "ok",
        text: isAi
          ? `已拉起服务器 WindBot 人机「${aiBot}」（PID: ${pid}）`
          : `已创建/加入房间（PID: ${pid}）`,
      });
      await onRefreshOverview();
    } catch (e) {
      setNotice({ kind: "error", text: String(e) });
    }
  };

  const handleAddCustomServer = async () => {
    const host = customHost.trim();
    const port = Number(customPort);
    if (!host || !Number.isFinite(port) || port < 1 || port > 65535) return;
    const entry: CustomServerEntry = {
      id: `${Date.now()}`,
      name: customName.trim() || `${host}:${port}`,
      host,
      port,
    };
    const next = [...overview.custom_servers, entry];
    await api.saveCustomServers(next);
    setSelectedCustomId(entry.id);
    setCustomHost("");
    setCustomName("");
    await onRefreshOverview();
  };

  const handleDeleteCustom = async (id: string) => {
    const next = overview.custom_servers.filter((s) => s.id !== id);
    await api.saveCustomServers(next);
    if (selectedCustomId === id) {
      setSelectedCustomId(next[0]?.id ?? "");
    }
    await onRefreshOverview();
  };

  return (
    <div style={{ display: "flex", flexDirection: "column", gap: 12 }}>
      <div className="tabs" style={{ flexWrap: "wrap" }}>
        {PRESET_SERVERS.map((s) => (
          <button
            key={s.id}
            className={`tab-btn ${serverId === s.id ? "tab-btn--active" : ""}`}
            onClick={() => setServerId(s.id)}
          >
            {s.label}
          </button>
        ))}
      </div>

      {serverId === "custom" && (
        <section className="glass-card">
          <h2 className="card-title" style={{ marginBottom: 8 }}>
            <Globe size={15} color="#38BDF8" />
            自定义 SRVPro 服务器
          </h2>
          <div className="row-gap" style={{ flexWrap: "nowrap", marginBottom: 10 }}>
            <input
              className="input"
              style={{ flex: 1 }}
              value={customName}
              onChange={(e) => setCustomName(e.target.value)}
              placeholder="备注名"
            />
            <input
              className="input"
              style={{ flex: 1.5 }}
              value={customHost}
              onChange={(e) => setCustomHost(e.target.value)}
              placeholder="域名或 IP"
            />
            <input
              className="input"
              style={{ width: 90 }}
              value={customPort}
              onChange={(e) => setCustomPort(e.target.value)}
              placeholder="端口"
            />
            <button className="btn btn--primary" onClick={handleAddCustomServer}>
              <Plus size={14} />
              添加
            </button>
          </div>
          <div className="scroll-list" style={{ maxHeight: 140 }}>
            {overview.custom_servers.length === 0 && (
              <div style={{ fontSize: 12, color: "var(--text-muted)" }}>暂无自定义服务器</div>
            )}
            {overview.custom_servers.map((c) => (
              <div
                key={c.id}
                className={`list-item ${selectedCustomId === c.id ? "list-item--active" : ""}`}
                onClick={() => setSelectedCustomId(c.id)}
                style={{ cursor: "pointer" }}
              >
                <div>
                  <div className="list-item__title">{c.name}</div>
                  <div className="list-item__meta">
                    {c.host}:{c.port}
                  </div>
                </div>
                <button
                  className="btn btn--danger"
                  style={{ padding: "4px 8px" }}
                  onClick={(e) => {
                    e.stopPropagation();
                    void handleDeleteCustom(c.id);
                  }}
                >
                  <Trash2 size={13} />
                </button>
              </div>
            ))}
          </div>
        </section>
      )}

      {activePreset.wsUrl && (
        <section className="glass-card">
          <div className="row-between" style={{ marginBottom: 8 }}>
            <div className="row-gap">
              <Radio size={14} color={wsState === "open" ? "#34D399" : "#FB5A68"} />
              <span style={{ fontWeight: 600, fontSize: 13.5 }}>
                实时房间列表 ({filteredRooms.length})
              </span>
              <div className="tabs">
                <button
                  className={`tab-btn ${roomFilter === "waiting" ? "tab-btn--active" : ""}`}
                  style={{ padding: "3px 9px", fontSize: 11.5 }}
                  onClick={() => setRoomFilter("waiting")}
                  disabled={activePreset.defaultWatch}
                >
                  等待中
                </button>
                <button
                  className={`tab-btn ${roomFilter === "started" ? "tab-btn--active" : ""}`}
                  style={{ padding: "3px 9px", fontSize: 11.5 }}
                  onClick={() => setRoomFilter("started")}
                >
                  决斗中
                </button>
              </div>
            </div>
            <input
              className="input"
              style={{ width: 170, padding: "5px 9px" }}
              value={keyword}
              onChange={(e) => setKeyword(e.target.value)}
              placeholder="筛选房名 / 玩家"
            />
          </div>

          <div className="scroll-list" style={{ maxHeight: 210 }}>
            {filteredRooms.length === 0 ? (
              <div style={{ fontSize: 12, color: "var(--text-muted)", padding: "8px 0" }}>
                {wsState === "connecting" ? "正在连接实时房间流…" : wsState === "error" ? "房间列表连接失败" : "当前筛选下暂无房间"}
              </div>
            ) : (
              filteredRooms.map((r) => {
                const players = (r.users ?? []).map((u) => u.username || "?").join(" vs ");
                const watchOnly = roomFilter === "started" || Boolean(activePreset.defaultWatch);
                return (
                  <div key={r.id} className="list-item">
                    <div style={{ minWidth: 0 }}>
                      <div className="list-item__title">{r.title || r.id}</div>
                      <div className="list-item__meta">
                        {modeLabel(r.options?.mode)} · LP {r.options?.start_lp ?? 8000} · {players || "空房"}
                      </div>
                    </div>
                    <button
                      className={`btn ${watchOnly ? "" : "btn--primary"}`}
                      style={{ flexShrink: 0, padding: "5px 11px", fontSize: 12 }}
                      disabled={!canPlay}
                      onClick={() => handleJoinRoom(r.id, watchOnly)}
                    >
                      {watchOnly ? <Eye size={13} /> : <LogIn size={13} />}
                      {watchOnly ? "观战" : "加入"}
                    </button>
                  </div>
                );
              })
            )}
          </div>
        </section>
      )}

      {!activePreset.defaultWatch && (
        <section className="glass-card">
          <h2 className="card-title" style={{ marginBottom: 10 }}>
            一键建房 / 加入 / WindBot 对练（{targetHost || "未选择"}:{targetPort}）
          </h2>

          <div className="grid-2" style={{ marginBottom: 10 }}>
            <div className="field">
              <label className="field__label">房名或密码</label>
              <input
                className="input"
                value={roomName}
                onChange={(e) => setRoomName(e.target.value)}
                placeholder="留空随机或填自定义房间密码"
              />
            </div>
            <div className="field">
              <label className="field__label">使用卡组</label>
              <select
                className="select"
                value={selectedDeck}
                onChange={(e) => setSelectedDeck(e.target.value)}
              >
                <option value="">沿用游戏内上次卡组</option>
                {decks.map((d) => (
                  <option key={d.rel_path} value={d.rel_path}>
                    {d.category ? `[${d.category}] ` : ""}
                    {d.name}
                  </option>
                ))}
              </select>
            </div>
            <div className="row-gap">
              <select
                className="select"
                style={{ width: 110 }}
                value={roomMode}
                onChange={(e) => setRoomMode(e.target.value as "S" | "M" | "T")}
              >
                <option value="S">单局 (S)</option>
                <option value="M">比赛 (M)</option>
                <option value="T">双打 (T)</option>
              </select>
              <select
                className="select"
                style={{ width: 100 }}
                value={ruleOt}
                onChange={(e) => setRuleOt(e.target.value)}
              >
                <option value="OT">OCG/TCG</option>
                <option value="OCG">OCG</option>
                <option value="TCG">TCG</option>
              </select>
              <input
                className="input"
                type="number"
                style={{ width: 96 }}
                value={startLp}
                onChange={(e) => setStartLp(Number(e.target.value) || 8000)}
              />
            </div>
            <div className="row-gap">
              <label className="checkbox-label">
                <input
                  type="checkbox"
                  checked={noCheck}
                  onChange={(e) => setNoCheck(e.target.checked)}
                />
                不检查卡组
              </label>
              <label className="checkbox-label">
                <input
                  type="checkbox"
                  checked={noShuffle}
                  onChange={(e) => setNoShuffle(e.target.checked)}
                />
                不洗切
              </label>
            </div>
          </div>

          <div className="row-between">
            <div className="row-gap">
              <select
                className="select"
                style={{ width: 150 }}
                value={aiBot}
                onChange={(e) => setAiBot(e.target.value)}
              >
                {WINDBOT_PRESETS.map((b) => (
                  <option key={b} value={b}>
                    AI: {b}
                  </option>
                ))}
              </select>
              <button
                className="btn"
                disabled={!canPlay || !targetHost}
                onClick={() => void handleCreateRoom(true)}
              >
                <Bot size={14} />
                开人机对练
              </button>
            </div>
            <button
              className="btn btn--primary"
              disabled={!canPlay || !targetHost}
              onClick={() => void handleCreateRoom(false)}
            >
              <LogIn size={14} />
              建房 / 加入房间
            </button>
          </div>
        </section>
      )}

      {notice && <div className={`banner banner--${notice.kind}`}>{notice.text}</div>}
    </div>
  );
}
