import { useState } from "react";
import {
  Play,
  Layers,
  Film,
  RefreshCw,
  Download,
  Sparkles,
  CheckCircle2,
  AlertCircle,
  HardDrive,
} from "lucide-react";
import { api, formatBytes } from "../api/tauri";
import type {
  AppOverview,
  NavPage,
  SyncProgressEvent,
  UpdateCheckResult,
} from "../types/api";

interface HomePageProps {
  overview: AppOverview;
  syncProgress: SyncProgressEvent | null;
  syncing: boolean;
  onStartSync: (seedDir?: string, alsoImportUserdata?: boolean) => Promise<void>;
  onRefresh: () => Promise<void>;
  onNavigate: (page: NavPage) => void;
}

export function HomePage({
  overview,
  syncProgress,
  syncing,
  onStartSync,
  onRefresh,
  onNavigate,
}: HomePageProps) {
  const [updateInfo, setUpdateInfo] = useState<UpdateCheckResult | null>(null);
  const [checking, setChecking] = useState(false);
  const [importDuringOnboarding, setImportDuringOnboarding] = useState(true);
  const [launching, setLaunching] = useState<string | null>(null);
  const [notice, setNotice] = useState<{ kind: "info" | "ok" | "error"; text: string } | null>(
    null
  );

  const detectedDir =
    overview.last_mycard_dir || overview.detected_mycard_dirs[0] || "";
  const canLaunch = overview.kernel_ready && overview.resources_ready;
  const showOnboarding = !overview.resources_ready && !overview.onboarding_dismissed;

  const handleCheckUpdates = async () => {
    setChecking(true);
    setNotice(null);
    try {
      const res = await api.checkResourceUpdates();
      setUpdateInfo(res);
      if (!res.official_needs_update && !res.prerelease_needs_update) {
        setNotice({
          kind: "ok",
          text: `当前资源已是最新版本（正式版 ${res.official_remote}${
            overview.enable_prerelease && res.prerelease_remote
              ? `，超先行卡 ${res.prerelease_remote}`
              : ""
          }）。`,
        });
      } else {
        setNotice({
          kind: "info",
          text: `检测到可更新资源：正式版 ${res.official_remote}${
            overview.enable_prerelease && res.prerelease_remote
              ? `，超先行卡 ${res.prerelease_remote}`
              : ""
          }。`,
        });
      }
    } catch (e) {
      setNotice({ kind: "error", text: String(e) });
    } finally {
      setChecking(false);
    }
  };

  const handleTogglePrerelease = async () => {
    try {
      await api.setPrereleaseEnabled(!overview.enable_prerelease);
      await onRefresh();
      setUpdateInfo(null);
    } catch (e) {
      setNotice({ kind: "error", text: String(e) });
    }
  };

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
          <h1 className="page-title">决斗台</h1>
          <p className="page-subtitle">
            独立资源隔离运行 · 自动对接 MyCard 官方增量协议
          </p>
        </div>
        {overview.kernel_meta && (
          <span className="badge badge--cyan">
            {overview.kernel_meta.arch} · {overview.kernel_meta.simd.toUpperCase()} ·{" "}
            {overview.kernel_meta.pro_version_hex}
          </span>
        )}
      </div>

      {showOnboarding && (
        <section className="glass-card glass-card--onboarding">
          <div className="row-between">
            <div>
              <h2 className="card-title">
                <Sparkles size={16} color="#38BDF8" />
                首次运行初始化引导
              </h2>
              <p className="card-desc" style={{ marginBottom: 10 }}>
                尚未在独立目录同步 MyCard 官方游戏资源。启动器会严格按白名单提取卡库、脚本、音效与贴图，绝不写入上游可执行文件或覆盖你的配置。
              </p>
            </div>
          </div>

          {detectedDir ? (
            <div className="banner banner--info" style={{ marginBottom: 12 }}>
              已检测到本机萌卡目录：<strong>{detectedDir}</strong>
              （首次同步将只读复用哈希一致的本地文件，大幅减少下载流量）
            </div>
          ) : (
            <div className="banner banner--info" style={{ marginBottom: 12 }}>
              未自动检测到本机萌卡目录，将直接从 MyCard 官方 CDN 断点续传下载基础资源。
            </div>
          )}

          <div className="row-between">
            <div className="row-gap">
              {detectedDir && (
                <label className="checkbox-label">
                  <input
                    type="checkbox"
                    checked={importDuringOnboarding}
                    onChange={(e) => setImportDuringOnboarding(e.target.checked)}
                  />
                  顺带导入本机萌卡的卡组 (deck/) 与录像 (replay/)
                </label>
              )}
            </div>
            <div className="row-gap">
              <button className="btn" onClick={() => onNavigate("settings")}>
                <HardDrive size={14} />
                先修改数据目录
              </button>
              <button
                className="btn btn--primary"
                disabled={syncing}
                onClick={() =>
                  onStartSync(detectedDir || undefined, Boolean(detectedDir && importDuringOnboarding))
                }
              >
                <Download size={15} />
                {syncing ? "正在同步…" : "立即同步游戏资源"}
              </button>
            </div>
          </div>
        </section>
      )}

      <section className="glass-card glass-card--hero">
        <div className="hero-layout">
          <div>
            <h2 className="card-title" style={{ fontSize: 18 }}>
              YGOPro-HTmod 独立客户端
            </h2>
            <p className="card-desc" style={{ marginBottom: 0 }}>
              {canLaunch
                ? "内核与资源快照均已就绪，支持多开窗口；执行资源更新或迁移目录前请先关闭运行中的游戏。"
                : !overview.kernel_ready
                ? "当前尚未检测到可用内核（开发未合包模式需通过发布包或手动释放内核）。"
                : "请先完成上方或下方的 MyCard 官方游戏资源同步。"}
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
              <Layers size={15} />
              编辑卡组
            </button>
            <button
              className="btn"
              disabled={!canLaunch || launching !== null}
              onClick={() => handleLaunch("replay")}
            >
              <Film size={15} />
              观看录像
            </button>
          </div>
        </div>
      </section>

      <section className="glass-card">
        <div className="row-between" style={{ marginBottom: 12 }}>
          <div>
            <h2 className="card-title">MyCard 官方资源同步</h2>
            <p className="card-desc" style={{ marginBottom: 0 }}>
              当前数据根目录：{overview.data_root}
            </p>
          </div>
          <div className="row-gap">
            <button
              className="btn"
              disabled={checking || syncing}
              onClick={handleCheckUpdates}
            >
              <RefreshCw size={14} />
              {checking ? "检查中…" : "检查更新"}
            </button>
            <button
              className="btn btn--primary"
              disabled={syncing}
              onClick={() => onStartSync(detectedDir || undefined, false)}
            >
              <Download size={14} />
              {syncing ? "同步中…" : overview.resources_ready ? "增量同步" : "下载资源"}
            </button>
          </div>
        </div>

        <div className="grid-2" style={{ marginBottom: 12 }}>
          <div className="switch-row">
            <div>
              <div className="switch-row__title">官方正式资源包</div>
              <div className="switch-row__hint">
                本地：{overview.resources.official_version ?? "未安装"}
                {updateInfo ? ` · 远端：${updateInfo.official_remote}` : ""}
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
                本地：{overview.resources.prerelease_version ?? "未安装"}
                {updateInfo?.prerelease_remote ? ` · 远端：${updateInfo.prerelease_remote}` : ""}
              </div>
            </div>
            <button
              className={`toggle ${overview.enable_prerelease ? "toggle--on" : ""}`}
              onClick={handleTogglePrerelease}
              aria-label="切换超先行卡"
              disabled={syncing}
            />
          </div>
        </div>

        {syncProgress && (
          <div className="progress-box">
            <div className="row-between" style={{ fontSize: 12.5 }}>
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
            {syncProgress.mirror && (
              <div style={{ marginTop: 6, fontSize: 11.5, color: "var(--text-muted)" }}>
                节点：{syncProgress.mirror} · 阶段：{syncProgress.stage}
              </div>
            )}
          </div>
        )}

        {notice && (
          <div
            className={`banner banner--${notice.kind}`}
            style={{ marginTop: 12 }}
          >
            {notice.text}
          </div>
        )}
      </section>
    </div>
  );
}
