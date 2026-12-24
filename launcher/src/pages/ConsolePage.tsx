import { useEffect, useState } from "react";
import { open } from "@tauri-apps/plugin-dialog";
import {
  Sparkles,
  Download,
  RefreshCw,
  HardDrive,
  FolderOpen,
  Import,
  Layers,
  CheckCircle2,
  AlertCircle,
} from "lucide-react";
import { api, formatBytes } from "../api/tauri";
import type {
  AppOverview,
  CompatSyncReport,
  ImportReport,
  NavPage,
  SyncProgressEvent,
  UpdateCheckResult,
} from "../types/api";

interface ConsolePageProps {
  overview: AppOverview;
  syncProgress: SyncProgressEvent | null;
  syncing: boolean;
  onStartSync: (seedDir?: string, alsoImportUserdata?: boolean) => Promise<void>;
  onTogglePrerelease: () => Promise<void>;
  onRefresh: () => Promise<void>;
  onNavigate: (page: NavPage) => void;
}

export function ConsolePage({
  overview,
  syncProgress,
  syncing,
  onStartSync,
  onTogglePrerelease,
  onRefresh,
  onNavigate,
}: ConsolePageProps) {
  const [detected, setDetected] = useState<string[]>(overview.detected_mycard_dirs);
  const [targetDir, setTargetDir] = useState<string>(
    overview.last_mycard_dir || overview.detected_mycard_dirs[0] || ""
  );
  const [importDuringOnboarding, setImportDuringOnboarding] = useState(true);
  const [updateInfo, setUpdateInfo] = useState<UpdateCheckResult | null>(null);
  const [checking, setChecking] = useState(false);
  const [importing, setImporting] = useState(false);
  const [syncingCompat, setSyncingCompat] = useState(false);
  const [importReport, setImportReport] = useState<ImportReport | null>(null);
  const [compatReport, setCompatReport] = useState<CompatSyncReport | null>(null);
  const [notice, setNotice] = useState<{ kind: "info" | "ok" | "error"; text: string } | null>(
    null
  );

  useEffect(() => {
    setDetected(overview.detected_mycard_dirs);
    if (!targetDir && overview.detected_mycard_dirs[0]) {
      setTargetDir(overview.detected_mycard_dirs[0]);
    }
  }, [overview.detected_mycard_dirs, targetDir]);

  const showOnboarding = !overview.resources_ready && !overview.onboarding_dismissed;
  const preReady = Boolean(overview.resources.prerelease_snapshot);
  const seedDir = targetDir.trim() || overview.detected_mycard_dirs[0] || "";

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

  const renderProgressBox = () =>
    syncProgress ? (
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
        {syncProgress.mirror && (
          <div style={{ marginTop: 5, fontSize: 11, color: "var(--text-muted)" }}>
            节点：{syncProgress.mirror} · 阶段：{syncProgress.stage}
          </div>
        )}
      </div>
    ) : null;

  const handleCheckUpdates = async () => {
    setChecking(true);
    setNotice(null);
    try {
      const res = await api.checkResourceUpdates();
      setUpdateInfo(res);
      if (!res.official_needs_update && !res.prerelease_needs_update) {
        setNotice({
          kind: "ok",
          text: `当前资源已是最新（正式版 ${res.official_remote}${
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

  const handleBrowse = async () => {
    const selected = await open({
      directory: true,
      multiple: false,
      title: "选择本机 MyCardLibrary/ygopro 目录",
    });
    if (typeof selected === "string") {
      setTargetDir(selected);
    }
  };

  const handleRedetect = async () => {
    const dirs = await api.detectMycardPaths();
    setDetected(dirs);
    if (dirs[0]) {
      setTargetDir(dirs[0]);
    }
  };

  const handleImport = async () => {
    if (!targetDir.trim()) return;
    setImporting(true);
    setNotice(null);
    setImportReport(null);
    try {
      const report = await api.importMycardData(targetDir.trim());
      setImportReport(report);
      await onRefresh();
    } catch (e) {
      setNotice({ kind: "error", text: String(e) });
    } finally {
      setImporting(false);
    }
  };

  const handleCompatSync = async () => {
    if (!targetDir.trim()) return;
    setSyncingCompat(true);
    setNotice(null);
    setCompatReport(null);
    try {
      const report = await api.syncHtmodToMycard(targetDir.trim());
      setCompatReport(report);
      await onRefresh();
    } catch (e) {
      setNotice({ kind: "error", text: String(e) });
    } finally {
      setSyncingCompat(false);
    }
  };

  return (
    <div className="page">
      <div className="page-header">
        <div>
          <h1 className="page-title">控制台</h1>
          <p className="page-subtitle">
            MyCard 官方资源与超先行卡同步 · 本机数据导入 · 萌卡轻量兼容
          </p>
        </div>
      </div>

      {showOnboarding && (
        <section className="glass-card glass-card--onboarding">
          <h2 className="card-title">
            <Sparkles size={15} color="#38BDF8" />
            首次运行初始化引导
          </h2>
          <p className="card-desc" style={{ marginBottom: 10 }}>
            尚未在独立目录同步 MyCard 游戏资源。同步会默认包含<strong>官方正式包 + 超先行卡</strong>，严格按白名单提取卡库/脚本/音效/贴图，绝不写入上游可执行文件。
          </p>
          {seedDir ? (
            <div className="banner banner--info" style={{ marginBottom: 10 }}>
              已检测到本机萌卡目录：<strong>{seedDir}</strong>（首次同步将多线程只读复用哈希一致文件）
            </div>
          ) : (
            <div className="banner banner--info" style={{ marginBottom: 10 }}>
              未检测到本机萌卡目录，将从 MyCard 官方 CDN 断点续传下载基础资源。
            </div>
          )}

          <div className="row-between">
            <div>
              {seedDir && (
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
                  onStartSync(seedDir || undefined, Boolean(seedDir && importDuringOnboarding))
                }
              >
                <Download size={14} />
                {syncing ? "正在同步…" : "立即同步游戏资源"}
              </button>
            </div>
          </div>

          {syncing && renderProgressBox()}
        </section>
      )}

      <section className="glass-card">
        <div className="row-between" style={{ marginBottom: 10 }}>
          <div>
            <h2 className="card-title" style={{ marginBottom: 2 }}>
              MyCard 资源与超先行卡同步
            </h2>
            <p className="card-desc" style={{ marginBottom: 0 }}>
              数据目录：{overview.data_root}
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
              onClick={() => onStartSync(seedDir || undefined, false)}
            >
              <Download size={14} />
              {syncing ? "同步中…" : overview.resources_ready ? "增量同步" : "下载资源"}
            </button>
          </div>
        </div>

        <div className="grid-2">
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
                {overview.enable_prerelease && !preReady ? "（开启后自动同步）" : ""}
              </div>
            </div>
            <button
              className={`toggle ${overview.enable_prerelease ? "toggle--on" : ""}`}
              onClick={onTogglePrerelease}
              aria-label="切换超先行卡"
              disabled={syncing}
            />
          </div>
        </div>

        {!showOnboarding && renderProgressBox()}
        {notice && (
          <div className={`banner banner--${notice.kind}`} style={{ marginTop: 10 }}>
            {notice.text}
          </div>
        )}
      </section>

      <section className="glass-card">
        <div className="row-between" style={{ marginBottom: 8 }}>
          <h2 className="card-title" style={{ marginBottom: 0 }}>
            本机 MyCard (萌卡) 目录与兼容工具
          </h2>
          <button className="btn" onClick={handleRedetect}>
            <RefreshCw size={13} />
            重新探测
          </button>
        </div>
        <div className="row-gap" style={{ flexWrap: "nowrap", marginBottom: 10 }}>
          <input
            className="input"
            value={targetDir}
            onChange={(e) => setTargetDir(e.target.value)}
            placeholder="例如 .../MyCardLibrary/ygopro"
          />
          <button className="btn" style={{ flexShrink: 0 }} onClick={handleBrowse}>
            <FolderOpen size={14} />
            浏览
          </button>
        </div>
        {detected.length > 0 && (
          <div style={{ marginBottom: 12, fontSize: 12, color: "var(--text-muted)" }}>
            已探测：
            {detected.map((d) => (
              <button
                key={d}
                className="tab-btn"
                style={{ marginLeft: 8, padding: "2px 8px", fontSize: 11.5 }}
                onClick={() => setTargetDir(d)}
              >
                {d}
              </button>
            ))}
          </div>
        )}

        <div className="grid-2">
          <div className="sub-panel">
            <h3 className="card-title" style={{ fontSize: 13.5 }}>
              <Import size={14} color="#38BDF8" />
              老用户数据一键导入
            </h3>
            <p className="card-desc" style={{ marginBottom: 10 }}>
              仅复制 <code>deck/</code> 与 <code>replay/</code>，<strong>不导入 system.conf</strong>，同名文件自动跳过。
            </p>
            <button
              className="btn btn--primary"
              disabled={!targetDir.trim() || importing}
              onClick={handleImport}
            >
              <Import size={14} />
              {importing ? "导入中…" : "导入卡组与录像"}
            </button>
            {importReport && (
              <div className="banner banner--ok" style={{ marginTop: 10 }}>
                卡组 +{importReport.decks_copied}（跳过 {importReport.decks_skipped}），录像 +
                {importReport.replays_copied}（跳过 {importReport.replays_skipped}）。
              </div>
            )}
          </div>

          <div className="sub-panel">
            <h3 className="card-title" style={{ fontSize: 13.5 }}>
              <Layers size={14} color="#38BDF8" />
              轻量同步 HTmod 到本机萌卡
            </h3>
            <p className="card-desc" style={{ marginBottom: 10 }}>
              覆盖写入 HTmod 内核、高清贴图与 MiSans 字体（如需还原请用萌卡校验）。
              {overview.platform === "macos" && " macOS 自动重签名。"}
            </p>
            <button
              className="btn"
              disabled={!targetDir.trim() || !overview.kernel_ready || syncingCompat}
              onClick={handleCompatSync}
            >
              <Layers size={14} />
              {syncingCompat ? "同步中…" : "同步内核与贴图至萌卡"}
            </button>
            {compatReport && (
              <div className="banner banner--ok" style={{ marginTop: 10 }}>
                已同步：贴图 {compatReport.textures_copied} 项，字体 {compatReport.fonts_copied} 项
                {compatReport.macos_resigned ? "（已重签名）" : ""}。
              </div>
            )}
          </div>
        </div>
      </section>
    </div>
  );
}
