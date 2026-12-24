import { useEffect, useState } from "react";
import { open } from "@tauri-apps/plugin-dialog";
import {
  Save,
  RotateCcw,
  FileCode2,
  HardDrive,
  FolderOpen,
  Globe,
  Gauge,
} from "lucide-react";
import { api, formatBytes } from "../api/tauri";
import type {
  AppOverview,
  MigrationProgressEvent,
  MirrorLatency,
  SystemConfValues,
} from "../types/api";

interface SettingsPageProps {
  overview: AppOverview;
  onRefresh: () => Promise<void>;
}

export function SettingsPage({ overview, onRefresh }: SettingsPageProps) {
  const [conf, setConf] = useState<SystemConfValues | null>(null);
  const [saving, setSaving] = useState(false);
  const [notice, setNotice] = useState<{ kind: "ok" | "error" | "info"; text: string } | null>(
    null
  );
  const [migrating, setMigrating] = useState(false);
  const [migProgress, setMigProgress] = useState<MigrationProgressEvent | null>(null);
  const [mirrorPrefix, setMirrorPrefix] = useState(overview.custom_mirror_prefix ?? "");
  const [mirrors, setMirrors] = useState<MirrorLatency[]>([]);
  const [probingMirrors, setProbingMirrors] = useState(false);

  useEffect(() => {
    api.loadSystemConf().then(setConf).catch((e) => {
      setNotice({ kind: "error", text: String(e) });
    });
  }, []);

  useEffect(() => {
    let unlisten: (() => void) | undefined;
    api
      .onMigrationProgress((evt) => setMigProgress(evt))
      .then((fn) => {
        unlisten = fn;
      })
      .catch(() => {});
    return () => {
      unlisten?.();
    };
  }, []);

  const update = <K extends keyof SystemConfValues>(
    key: K,
    value: SystemConfValues[K]
  ) => {
    setConf((prev) => (prev ? { ...prev, [key]: value } : prev));
  };

  const handleSave = async () => {
    if (!conf) return;
    setSaving(true);
    setNotice(null);
    try {
      await api.saveSystemConf(conf);
      setNotice({ kind: "ok", text: "已保序增量保存至 userdata/system.conf（保留镜头与未展示参数）。" });
    } catch (e) {
      setNotice({ kind: "error", text: String(e) });
    } finally {
      setSaving(false);
    }
  };

  const handleReset = async () => {
    const defaults = await api.resetSystemConfDefaults();
    setConf(defaults);
    setNotice({ kind: "info", text: "已载入 HTmod 推荐默认，点击「保存设置」生效。" });
  };

  const handleOpenRaw = async () => {
    try {
      const diag = await api.getDiagnostics();
      await api.openPath(diag.system_conf_path);
    } catch (e) {
      setNotice({ kind: "error", text: String(e) });
    }
  };

  const handleMigrateRoot = async () => {
    const selected = await open({
      directory: true,
      multiple: false,
      title: "选择新的 HTmod 数据存储目录",
    });
    if (typeof selected !== "string" || !selected.trim()) return;
    setMigrating(true);
    setMigProgress(null);
    setNotice(null);
    try {
      const newPath = await api.migrateDataRoot(selected.trim());
      setNotice({
        kind: "ok",
        text: `数据目录已安全迁移并校验完成：${newPath}`,
      });
      await onRefresh();
    } catch (e) {
      setNotice({ kind: "error", text: String(e) });
    } finally {
      setMigrating(false);
    }
  };

  const handleProbeMirrors = async () => {
    setProbingMirrors(true);
    try {
      await api.setCustomMirrorPrefix(mirrorPrefix.trim() || null);
      const list = await api.probeUpdateMirrors();
      setMirrors(list);
      await onRefresh();
    } catch (e) {
      setNotice({ kind: "error", text: String(e) });
    } finally {
      setProbingMirrors(false);
    }
  };

  const handleSaveMirror = async () => {
    try {
      await api.setCustomMirrorPrefix(mirrorPrefix.trim() || null);
      setNotice({ kind: "ok", text: "已保存自定义更新镜像前缀。" });
      await onRefresh();
    } catch (e) {
      setNotice({ kind: "error", text: String(e) });
    }
  };

  if (!conf) {
    return (
      <div className="page">
        <p className="page-subtitle">正在读取 system.conf…</p>
      </div>
    );
  }

  return (
    <div className="page">
      <div className="page-header">
        <div>
          <h1 className="page-title">游戏设置</h1>
        </div>
        <div className="row-gap">
          <button className="btn" onClick={handleOpenRaw}>
            <FileCode2 size={14} />
            打开原文件
          </button>
          <button className="btn" onClick={handleReset}>
            <RotateCcw size={14} />
            恢复推荐默认
          </button>
          <button className="btn btn--primary" disabled={saving} onClick={handleSave}>
            <Save size={14} />
            {saving ? "保存中…" : "保存设置"}
          </button>
        </div>
      </div>

      {notice && <div className={`banner banner--${notice.kind}`}>{notice.text}</div>}

      <section className="glass-card">
        <h2 className="card-title">画质与显示</h2>
        <div className="grid-2">
          <div className="switch-row">
            <div>
              <div className="switch-row__title">Modern UI 现代界面</div>
              <div className="switch-row__hint">HTmod 暗色毛玻璃界面与导光双翼特效</div>
            </div>
            <button
              className={`toggle ${conf.modern_ui ? "toggle--on" : ""}`}
              onClick={() => update("modern_ui", !conf.modern_ui)}
            />
          </div>

          <div className="switch-row">
            <div>
              <div className="switch-row__title">加快动画速度</div>
              <div className="switch-row__hint">攻击与展开动作采用快节奏帧数</div>
            </div>
            <button
              className={`toggle ${conf.quick_animation > 0 ? "toggle--on" : ""}`}
              onClick={() => update("quick_animation", conf.quick_animation > 0 ? 0 : 1)}
            />
          </div>

          <div className="field">
            <label className="field__label">分辨率预设</label>
            <select
              className="select"
              value={conf.resolution_preset}
              onChange={(e) => update("resolution_preset", Number(e.target.value))}
            >
              <option value={0}>自动匹配桌面分辨率 (推荐)</option>
              <option value={720}>1280 × 720 (720p)</option>
              <option value={900}>1600 × 900</option>
              <option value={1080}>1920 × 1080 (1080p)</option>
              <option value={1440}>2560 × 1440 (2K)</option>
            </select>
          </div>

          <div className="field">
            <label className="field__label">抗锯齿 (MSAA)</label>
            <select
              className="select"
              value={conf.antialias}
              onChange={(e) => update("antialias", Number(e.target.value))}
            >
              <option value={0}>关闭</option>
              <option value={2}>2x</option>
              <option value={4}>4x (推荐)</option>
              <option value={8}>8x</option>
            </select>
          </div>

          <div className="switch-row">
            <div>
              <div className="switch-row__title">绘制场地魔法背景</div>
              <div className="switch-row__hint">在牌桌背景叠加当前场地卡图</div>
            </div>
            <button
              className={`toggle ${conf.draw_field_spell > 0 ? "toggle--on" : ""}`}
              onClick={() => update("draw_field_spell", conf.draw_field_spell > 0 ? 0 : 1)}
            />
          </div>

          <div className="field">
            <label className="field__label">场地魔法背景透明度</label>
            <div className="range-wrap">
              <input
                type="range"
                className="range"
                min={0}
                max={100}
                value={conf.field_spell_alpha}
                onChange={(e) => update("field_spell_alpha", Number(e.target.value))}
              />
              <span className="range-val">{conf.field_spell_alpha}%</span>
            </div>
          </div>

          <div className="switch-row">
            <div>
              <div className="switch-row__title">显示灵摆刻度</div>
              <div className="switch-row__hint">牌桌两侧绘制灵摆刻度图标</div>
            </div>
            <button
              className={`toggle ${conf.enable_pendulum_scale > 0 ? "toggle--on" : ""}`}
              onClick={() =>
                update("enable_pendulum_scale", conf.enable_pendulum_scale > 0 ? 0 : 1)
              }
            />
          </div>

          {overview.platform === "windows" && (
            <div className="switch-row">
              <div>
                <div className="switch-row__title">使用 Direct3D 9 渲染</div>
                <div className="switch-row__hint">默认关闭使用 OpenGL（兼容最佳）</div>
              </div>
              <button
                className={`toggle ${conf.use_d3d ? "toggle--on" : ""}`}
                onClick={() => update("use_d3d", !conf.use_d3d)}
              />
            </div>
          )}
        </div>
      </section>

      <section className="glass-card">
        <h2 className="card-title">音频</h2>
        <div className="grid-2">
          <div className="switch-row">
            <div className="switch-row__title">启用音效</div>
            <button
              className={`toggle ${conf.enable_sound ? "toggle--on" : ""}`}
              onClick={() => update("enable_sound", !conf.enable_sound)}
            />
          </div>
          <div className="field">
            <label className="field__label">音效音量</label>
            <div className="range-wrap">
              <input
                type="range"
                className="range"
                min={0}
                max={100}
                value={conf.sound_volume}
                onChange={(e) => update("sound_volume", Number(e.target.value))}
              />
              <span className="range-val">{conf.sound_volume}%</span>
            </div>
          </div>

          <div className="switch-row">
            <div className="switch-row__title">启用背景音乐</div>
            <button
              className={`toggle ${conf.enable_music ? "toggle--on" : ""}`}
              onClick={() => update("enable_music", !conf.enable_music)}
            />
          </div>
          <div className="field">
            <label className="field__label">音乐音量</label>
            <div className="range-wrap">
              <input
                type="range"
                className="range"
                min={0}
                max={100}
                value={conf.music_volume}
                onChange={(e) => update("music_volume", Number(e.target.value))}
              />
              <span className="range-val">{conf.music_volume}%</span>
            </div>
          </div>

          <div className="switch-row">
            <div>
              <div className="switch-row__title">按卡组目录匹配 BGM</div>
              <div className="switch-row__hint">开启后优先使用对应场景音乐</div>
            </div>
            <button
              className={`toggle ${conf.music_mode > 0 ? "toggle--on" : ""}`}
              onClick={() => update("music_mode", conf.music_mode > 0 ? 0 : 1)}
            />
          </div>
        </div>
      </section>

      <section className="glass-card">
        <h2 className="card-title">决斗操作与辅助</h2>
        <div className="grid-2">
          <div className="field">
            <label className="field__label">连锁控制模式</label>
            <select
              className="select"
              value={conf.control_mode}
              onChange={(e) => update("control_mode", Number(e.target.value))}
            >
              <option value={0}>按键模式（A/S/D/R 按钮）</option>
              <option value={1}>鼠标模式（左键/右键/F9）</option>
            </select>
          </div>
          <div className="switch-row">
            <div className="switch-row__title">自动保存录像</div>
            <button
              className={`toggle ${conf.auto_save_replay > 0 ? "toggle--on" : ""}`}
              onClick={() => update("auto_save_replay", conf.auto_save_replay > 0 ? 0 : 1)}
            />
          </div>
          <div className="switch-row">
            <div className="switch-row__title">自动选择怪兽位置</div>
            <button
              className={`toggle ${conf.automonsterpos > 0 ? "toggle--on" : ""}`}
              onClick={() => update("automonsterpos", conf.automonsterpos > 0 ? 0 : 1)}
            />
          </div>
          <div className="switch-row">
            <div className="switch-row__title">自动选择魔陷位置</div>
            <button
              className={`toggle ${conf.autospellpos > 0 ? "toggle--on" : ""}`}
              onClick={() => update("autospellpos", conf.autospellpos > 0 ? 0 : 1)}
            />
          </div>
          <div className="switch-row">
            <div className="switch-row__title">自动连锁顺序</div>
            <button
              className={`toggle ${conf.autochain > 0 ? "toggle--on" : ""}`}
              onClick={() => update("autochain", conf.autochain > 0 ? 0 : 1)}
            />
          </div>
          <div className="switch-row">
            <div className="switch-row__title">无响应时强制等待连锁</div>
            <button
              className={`toggle ${conf.waitchain > 0 ? "toggle--on" : ""}`}
              onClick={() => update("waitchain", conf.waitchain > 0 ? 0 : 1)}
            />
          </div>
          <div className="switch-row">
            <div className="switch-row__title">默认显示连锁提示</div>
            <button
              className={`toggle ${conf.showchain > 0 ? "toggle--on" : ""}`}
              onClick={() => update("showchain", conf.showchain > 0 ? 0 : 1)}
            />
          </div>
          <div className="switch-row">
            <div className="switch-row__title">交换「是/否」弹窗按钮</div>
            <button
              className={`toggle ${conf.swap_yes_no_button ? "toggle--on" : ""}`}
              onClick={() => update("swap_yes_no_button", !conf.swap_yes_no_button)}
            />
          </div>
          <div className="switch-row">
            <div className="switch-row__title">选卡时二次确认</div>
            <button
              className={`toggle ${conf.confirm_card_select ? "toggle--on" : ""}`}
              onClick={() => update("confirm_card_select", !conf.confirm_card_select)}
            />
          </div>
          <div className="switch-row">
            <div className="switch-row__title">盖放时二次确认</div>
            <button
              className={`toggle ${conf.ask_mset > 0 ? "toggle--on" : ""}`}
              onClick={() => update("ask_mset", conf.ask_mset > 0 ? 0 : 1)}
            />
          </div>
          <div className="switch-row">
            <div className="switch-row__title">优先使用扩展脚本</div>
            <button
              className={`toggle ${conf.prefer_expansion_script > 0 ? "toggle--on" : ""}`}
              onClick={() =>
                update("prefer_expansion_script", conf.prefer_expansion_script > 0 ? 0 : 1)
              }
            />
          </div>
        </div>
      </section>

      <section className="glass-card">
        <h2 className="card-title">玩家与界面</h2>
        <div className="grid-2">
          <div className="field">
            <label className="field__label">默认昵称</label>
            <input
              className="input"
              maxLength={20}
              value={conf.nickname}
              onChange={(e) => update("nickname", e.target.value)}
            />
          </div>
          <div className="field">
            <label className="field__label">界面语言 (locale)</label>
            <select
              className="select"
              value={conf.locale}
              onChange={(e) => update("locale", e.target.value)}
            >
              <option value="zh-CN">简体中文 (zh-CN)</option>
              <option value="en-US">English (en-US)</option>
              <option value="ja-JP">日本語 (ja-JP)</option>
            </select>
          </div>
          <div className="switch-row">
            <div className="switch-row__title">隐藏玩家昵称（防窥）</div>
            <button
              className={`toggle ${conf.hide_player_name > 0 ? "toggle--on" : ""}`}
              onClick={() => update("hide_player_name", conf.hide_player_name > 0 ? 0 : 1)}
            />
          </div>
        </div>
      </section>

      <section className="glass-card">
        <h2 className="card-title">
          <Globe size={16} color="#38BDF8" />
          本体更新镜像与测速
        </h2>
        <div className="row-gap" style={{ flexWrap: "nowrap", marginBottom: 10 }}>
          <input
            className="input"
            value={mirrorPrefix}
            onChange={(e) => setMirrorPrefix(e.target.value)}
            placeholder="自定义 GitHub 镜像前缀（留空使用内置自动测速），例如 https://gh-proxy.com/"
          />
          <button className="btn" style={{ flexShrink: 0 }} onClick={handleSaveMirror}>
            <Save size={14} />
            保存
          </button>
          <button
            className="btn btn--primary"
            style={{ flexShrink: 0 }}
            disabled={probingMirrors}
            onClick={handleProbeMirrors}
          >
            <Gauge size={14} />
            {probingMirrors ? "测速中…" : "镜像测速"}
          </button>
        </div>
        {mirrors.length > 0 && (
          <div className="kv-table" style={{ marginTop: 8 }}>
            {mirrors.map((m) => (
              <div key={m.prefix || "direct"} style={{ display: "contents" }}>
                <div className="kv-table__k">{m.label}</div>
                <div className="kv-table__v">
                  {m.ok ? (
                    <span className="badge badge--emerald">{m.latency_ms} ms</span>
                  ) : (
                    <span className="badge badge--crimson">{m.error ?? "不可用"}</span>
                  )}
                </div>
              </div>
            ))}
          </div>
        )}
      </section>

      <section className="glass-card">
        <h2 className="card-title">
          <HardDrive size={16} color="#38BDF8" />
          数据存储目录迁移
        </h2>
        <p className="card-desc">
          修改后将自动复制并校验 <code>userdata/</code>、<code>versions/</code> 与 <code>resources/</code> 到新位置，再切换引导指针并清理旧目录（原系统目录仅保留轻量的 <code>launcher_config.json</code>）。
        </p>
        <div className="row-between">
          <div className="kv-table__v" style={{ fontSize: 12.5 }}>
            {overview.data_root}
          </div>
          <div className="row-gap">
            <button className="btn" onClick={() => api.openPath(overview.data_root)}>
              <FolderOpen size={14} />
              打开目录
            </button>
            <button
              className="btn btn--primary"
              disabled={migrating}
              onClick={handleMigrateRoot}
            >
              <HardDrive size={14} />
              {migrating ? "迁移校验中…" : "更换并自动迁移"}
            </button>
          </div>
        </div>
        {migProgress && (
          <div className="progress-box">
            <div className="row-between" style={{ fontSize: 12.5 }}>
              <span>{migProgress.message}</span>
              <span>
                {formatBytes(migProgress.bytes_copied)} / {formatBytes(migProgress.bytes_total)}
              </span>
            </div>
            <div className="progress-track">
              <div
                className="progress-bar"
                style={{
                  width: `${
                    migProgress.bytes_total > 0
                      ? Math.round((migProgress.bytes_copied / migProgress.bytes_total) * 100)
                      : 0
                  }%`,
                }}
              />
            </div>
          </div>
        )}
      </section>
    </div>
  );
}
