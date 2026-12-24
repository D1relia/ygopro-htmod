import { useState } from "react";
import {
  Play,
  Layers,
  Film,
  FolderSync,
  CheckCircle2,
  AlertCircle,
} from "lucide-react";
import { api, formatBytes } from "../api/tauri";
import type { AppOverview, NavPage, SyncProgressEvent } from "../types/api";

interface PlayPageProps {
  overview: AppOverview;
  syncProgress: SyncProgressEvent | null;
  syncing: boolean;
  onRefresh: () => Promise<void>;
  onNavigate: (page: NavPage) => void;
}

export function PlayPage({
  overview,
  syncProgress,
  syncing,
  onRefresh,
  onNavigate,
}: PlayPageProps) {
  const [launching, setLaunching] = useState<string | null>(null);
  const [notice, setNotice] = useState<{ kind: "ok" | "error"; text: string } | null>(null);

  const canLaunch = overview.kernel_ready && overview.resources_ready;
  const preReady = Boolean(overview.resources.prerelease_snapshot);

  const handleLaunch = async (mode: "main" | "deck" | "replay") => {
    setLaunching(mode);
    setNotice(null);
    try {
      const pid = await api.launchGame(mode);
      const label =
        mode === "main" ? "决斗客户端" : mode === "deck" ? "卡组编辑" : "录像回放";
      setNotice({ kind: "ok", text: `已启动${label}（PID: ${pid}）。` });
      await onRefresh();
    } catch (e) {
      setNotice({ kind: "error", text: String(e) });
    } finally {
      setLaunching(null);
    }
  };

  const progressPct = (() => {
    if (!syncProgress) return 0;
    if (syncProgress.stage === "done") return 100;
    if (syncProgress.bytes_total > 0) {
      return Math.min(100, Math.round((syncProgress.bytes_downloaded / syncProgress.bytes_total) * 100));
    }
    if (syncProgress.total > 0) {
      return Math.min(100, Math.round((syncProgress.current / syncProgress.total) * 100));
    }
    return 0;
  })();

  return (
    <div className="page">
      <div className="page-header">
        <div>
          <h1 className="page-title">决斗主页</h1>
        </div>
        {overview.kernel_meta && (
          <span className="badge badge--cyan">
            {overview.kernel_meta.arch} · {overview.kernel_meta.simd.toUpperCase()} ·{" "}
            {overview.kernel_meta.pro_version_hex}
          </span>
        )}
      </div>

      <section className="glass-card glass-card--hero">
        <div className="hero-layout">
          <div>
            <h2 className="card-title" style={{ fontSize: 17 }}>
              YGOPro-HTmod 独立客户端
            </h2>
            <p className="card-desc" style={{ marginBottom: 0 }}>
              {canLaunch
                ? "内核与资源已就绪，支持多开窗口；如需同步资源或迁移数据请前往「控制台」。"
                : !overview.kernel_ready
                ? "当前尚未检测到可用内核，请前往「控制台」或「日志诊断」检查状态。"
                : "尚未完成游戏资源同步，请先前往「控制台」一键初始化。"}
            </p>
          </div>
          <div className="hero-actions">
            <button
              className="btn btn--primary btn--lg"
              disabled={!canLaunch || launching !== null}
              onClick={() => handleLaunch("main")}
            >
              <Play size={16} fill="currentColor" />
              {launching === "main" ? "启动中…" : "启动决斗客户端"}
            </button>
            <button
              className="btn"
              disabled={!canLaunch || launching !== null}
              onClick={() => handleLaunch("deck")}
            >
              <Layers size={14} />
              编辑卡组
            </button>
            <button
              className="btn"
              disabled={!canLaunch || launching !== null}
              onClick={() => handleLaunch("replay")}
            >
              <Film size={14} />
              观看录像
            </button>
          </div>
        </div>
      </section>

      <section className="glass-card">
        <div className="row-between" style={{ marginBottom: 10 }}>
          <h2 className="card-title" style={{ marginBottom: 0 }}>
            当前资源状态
          </h2>
          <button className="btn" onClick={() => onNavigate("console")}>
            <FolderSync size={14} />
            打开控制台
          </button>
        </div>

        <div className="grid-2">
          <div className="switch-row">
            <div>
              <div className="switch-row__title">官方正式资源包</div>
              <div className="switch-row__hint">
                版本：{overview.resources.official_version ?? "未安装"}
              </div>
            </div>
            {overview.resources_ready ? (
              <span className="badge badge--emerald">
                <CheckCircle2 size={12} /> 已就绪
              </span>
            ) : (
              <span className="badge badge--crimson">
                <AlertCircle size={12} /> 待同步
              </span>
            )}
          </div>

          <div className="switch-row">
            <div>
              <div className="switch-row__title">超先行卡 (Super Pre-release)</div>
              <div className="switch-row__hint">
                {overview.enable_prerelease
                  ? `版本：${overview.resources.prerelease_version ?? "未安装"}`
                  : "已手动关闭"}
              </div>
            </div>
            {!overview.enable_prerelease ? (
              <span className="badge badge--cyan">已关闭</span>
            ) : preReady ? (
              <span className="badge badge--emerald">
                <CheckCircle2 size={12} /> 自动更新
              </span>
            ) : (
              <span className="badge badge--crimson">
                <AlertCircle size={12} /> 待同步
              </span>
            )}
          </div>

          <div className="switch-row">
            <div>
              <div className="switch-row__title">简中官方译名覆写</div>
              <div className="switch-row__hint">
                {overview.enable_sc_official
                  ? overview.sc_overlay_ready
                    ? "已挂载"
                    : "待生成"
                  : "未开启"}
              </div>
            </div>
            <span
              className={`badge ${
                overview.enable_sc_official && overview.sc_overlay_ready
                  ? "badge--emerald"
                  : "badge--cyan"
              }`}
            >
              {overview.enable_sc_official
                ? overview.sc_overlay_ready
                  ? "已启用"
                  : "待更新"
                : "默认"}
            </span>
          </div>

          <div className="switch-row">
            <div>
              <div className="switch-row__title">高清卡图覆写</div>
              <div className="switch-row__hint">
                {overview.pics_mode === "jp"
                  ? `日文 OCG（${overview.pics_jp_count} 张）`
                  : overview.pics_mode === "sc"
                  ? `简体中文（${overview.pics_sc_count} 张）`
                  : "官方默认"}
              </div>
            </div>
            <span
              className={`badge ${
                overview.pics_mode !== "default" ? "badge--emerald" : "badge--cyan"
              }`}
            >
              {overview.pics_mode === "jp"
                ? "OCG"
                : overview.pics_mode === "sc"
                ? "简中"
                : "默认"}
            </span>
          </div>
        </div>

        {(syncing || (syncProgress && syncProgress.stage !== "done")) && syncProgress && (
          <div className="progress-box">
            <div className="row-between" style={{ fontSize: 12 }}>
              <span>{syncProgress.message}</span>
              <span style={{ color: "var(--cyan-soft)" }}>
                {syncProgress.bytes_total > 0
                  ? `${formatBytes(syncProgress.bytes_downloaded)} / ${formatBytes(
                      syncProgress.bytes_total
                    )}${
                      syncProgress.speed_bps > 0
                        ? ` · ${formatBytes(syncProgress.speed_bps)}/s`
                        : ""
                    }`
                  : syncProgress.total > 0
                  ? `${syncProgress.current} / ${syncProgress.total}`
                  : ""}
              </span>
            </div>
            <div className="progress-track">
              <div className="progress-bar" style={{ width: `${progressPct}%` }} />
            </div>
          </div>
        )}
      </section>

      {notice && <div className={`banner banner--${notice.kind}`}>{notice.text}</div>}
    </div>
  );
}
