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
  Languages,
  Image as ImageIcon,
  ShieldCheck,
  RotateCcw,
  Square,
} from "lucide-react";
import { api, formatBytes } from "../api/tauri";
import type {
  AppOverview,
  CompatSyncReport,
  ImportReport,
  NavPage,
  OverlayProgressEvent,
  SelfUpdateCheckResult,
  SelfUpdateProgressEvent,
  SyncProgressEvent,
  UpdateCheckResult,
} from "../types/api";

interface ConsolePageProps {
  overview: AppOverview;
  syncProgress: SyncProgressEvent | null;
  syncing: boolean;
  initialSelfUpdateInfo?: SelfUpdateCheckResult | null;
  onSelfUpdateInfoChange?: (info: SelfUpdateCheckResult | null) => void;
  onStartSync: (seedDir?: string, alsoImportUserdata?: boolean) => Promise<void>;
  onTogglePrerelease: () => Promise<void>;
  onRefresh: () => Promise<void>;
  onNavigate: (page: NavPage) => void;
}

export function ConsolePage({
  overview,
  syncProgress,
  syncing,
  initialSelfUpdateInfo,
  onSelfUpdateInfoChange,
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

  // Phase 2A Overlay state
  const [overlayProgress, setOverlayProgress] = useState<OverlayProgressEvent | null>(null);
  const [scRunning, setScRunning] = useState(false);
  const [picsRunning, setPicsRunning] = useState(false);
  const [overlayNotice, setOverlayNotice] = useState<{
    kind: "info" | "ok" | "error";
    text: string;
  } | null>(null);

  // Phase 2B Signed Self-Update state
  const [selfUpdateInfo, setSelfUpdateInfo] = useState<SelfUpdateCheckResult | null>(
    initialSelfUpdateInfo ?? null
  );
  const [selfUpdateProgress, setSelfUpdateProgress] = useState<SelfUpdateProgressEvent | null>(
    null
  );
  const [checkingSelf, setCheckingSelf] = useState(false);
  const [applyingSelf, setApplyingSelf] = useState(false);
  const [selfNotice, setSelfNotice] = useState<{
    kind: "info" | "ok" | "error";
    text: string;
  } | null>(null);

  useEffect(() => {
    if (initialSelfUpdateInfo) {
      setSelfUpdateInfo(initialSelfUpdateInfo);
    }
  }, [initialSelfUpdateInfo]);

  useEffect(() => {
    setDetected(overview.detected_mycard_dirs);
    if (!targetDir && overview.detected_mycard_dirs[0]) {
      setTargetDir(overview.detected_mycard_dirs[0]);
    }
  }, [overview.detected_mycard_dirs, targetDir]);

  useEffect(() => {
    let unOverlay: (() => void) | undefined;
    let unSelf: (() => void) | undefined;
    api
      .onOverlayProgress((evt) => setOverlayProgress(evt))
      .then((fn) => {
        unOverlay = fn;
      })
      .catch(() => {});
    api
      .onSelfUpdateProgress((evt) => setSelfUpdateProgress(evt))
      .then((fn) => {
        unSelf = fn;
      })
      .catch(() => {});
    return () => {
      unOverlay?.();
      unSelf?.();
    };
  }, []);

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

  const overlayPct = (() => {
    if (!overlayProgress) return 0;
    if (overlayProgress.stage === "done") return 100;
    if (overlayProgress.total > 0) {
      return Math.min(100, Math.round((overlayProgress.current / overlayProgress.total) * 100));
    }
    return 0;
  })();

  const selfPct = (() => {
    if (!selfUpdateProgress) return 0;
    if (selfUpdateProgress.stage === "done" || selfUpdateProgress.stage === "restarting") return 100;
    if (selfUpdateProgress.bytes_total > 0) {
      return Math.min(
        100,
        Math.round((selfUpdateProgress.bytes_downloaded / selfUpdateProgress.bytes_total) * 100)
      );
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

  const handleToggleScOfficial = async () => {
    try {
      const next = !overview.enable_sc_official;
      await api.setScOfficialEnabled(next);
      await onRefresh();
      if (next && overview.resources_ready && !overview.sc_overlay_ready) {
        await handleUpdateScOverlay();
      }
    } catch (e) {
      setOverlayNotice({ kind: "error", text: String(e) });
    }
  };

  const handleUpdateScOverlay = async () => {
    setScRunning(true);
    setOverlayNotice(null);
    try {
      const rep = await api.updateScOverlay();
      setOverlayNotice({
        kind: "ok",
        text: `简中官译更新完成：合并 ${rep.merged_sources} 个扩展库，卡名更新 ${rep.name_changed} 张，文本更新 ${rep.desc_changed} 条。`,
      });
      await onRefresh();
    } catch (e) {
      setOverlayNotice({ kind: "error", text: String(e) });
    } finally {
      setScRunning(false);
    }
  };

  const handleSelectPicsMode = async (mode: "default" | "jp" | "sc") => {
    try {
      await api.setPicsMode(mode);
      await onRefresh();
    } catch (e) {
      setOverlayNotice({ kind: "error", text: String(e) });
    }
  };

  const handleSyncPics = async (lang: "jp" | "sc", scope: "decks" | "all") => {
    setPicsRunning(true);
    setOverlayNotice(null);
    try {
      const rep = await api.syncPicsOverlay(lang, scope);
      await api.setPicsMode(lang);
      await onRefresh();
      setOverlayNotice({
        kind: rep.cancelled ? "info" : "ok",
        text: `${lang === "jp" ? "日文 OCG" : "简中"}卡图同步${
          rep.cancelled ? "已取消" : "完成"
        }：新增/更新 ${rep.downloaded} 张，失败 ${rep.failed} 张（包内共 ${rep.total_in_ypk} 张）。`,
      });
    } catch (e) {
      setOverlayNotice({ kind: "error", text: String(e) });
    } finally {
      setPicsRunning(false);
    }
  };

  const handleCheckSelfUpdate = async () => {
    setCheckingSelf(true);
    setSelfNotice(null);
    try {
      const res = await api.checkHtmodUpdate();
      setSelfUpdateInfo(res);
      onSelfUpdateInfoChange?.(res);
      if (!res.kernel_update_available && !res.assets_update_available && !res.launcher_update_available) {
        setSelfNotice({
          kind: "ok",
          text: `当前 HTmod 本体已是最新版本（v${res.manifest.htmod_version}，已通过 Ed25519 验签）。`,
        });
      } else {
        setSelfNotice({
          kind: "info",
          text: `发现已验签新版本 HTmod v${res.manifest.htmod_version}（启动器 v${res.manifest.launcher_version ?? overview.launcher_version}）。`,
        });
      }
    } catch (e) {
      setSelfNotice({ kind: "error", text: String(e) });
    } finally {
      setCheckingSelf(false);
    }
  };

  const handleApplyKernelUpdate = async () => {
    setApplyingSelf(true);
    setSelfNotice(null);
    try {
      const buildId = await api.applyHtmodKernelUpdate();
      setSelfNotice({
        kind: "ok",
        text: `内核与资源已热更至 ${buildId}，并通过 --version-json 隔离自检。`,
      });
      await onRefresh();
      api
        .checkHtmodUpdate()
        .then((res) => {
          setSelfUpdateInfo(res);
          onSelfUpdateInfoChange?.(res);
        })
        .catch(() => {});
    } catch (e) {
      setSelfNotice({ kind: "error", text: String(e) });
    } finally {
      setApplyingSelf(false);
    }
  };

  const handleDownloadLauncher = async () => {
    setApplyingSelf(true);
    setSelfNotice(null);
    try {
      const p = await api.downloadAndOpenLauncherInstaller();
      if (overview.platform === "windows") {
        setSelfNotice({
          kind: "ok",
          text: "校验通过，正在静默升级并自动重启启动器…",
        });
      } else {
        setSelfNotice({ kind: "ok", text: `已下载并通过校验，正在拉起安装程序：${p}` });
        setApplyingSelf(false);
      }
    } catch (e) {
      setSelfNotice({ kind: "error", text: String(e) });
      setApplyingSelf(false);
    }
  };

  const handleRollbackKernel = async () => {
    setApplyingSelf(true);
    setSelfNotice(null);
    try {
      const buildId = await api.rollbackHtmodKernel();
      setSelfNotice({ kind: "ok", text: `已回滚至上一可用内核版本：${buildId}` });
      await onRefresh();
    } catch (e) {
      setSelfNotice({ kind: "error", text: String(e) });
    } finally {
      setApplyingSelf(false);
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

  const activePicsLang: "jp" | "sc" = overview.pics_mode === "jp" ? "jp" : "sc";

  return (
    <div className="page">
      <div className="page-header">
        <div>
          <h1 className="page-title">控制台</h1>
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
        <h2 className="card-title" style={{ marginBottom: 10 }}>
          <Languages size={15} color="#38BDF8" />
          HTmod 特色覆写层（简中官译 & 高清卡图）
        </h2>

        <div className="grid-2 grid-2--stretch">
          <div className="sub-panel">
            <div className="row-between" style={{ marginBottom: 8 }}>
              <div className="switch-row__title" style={{ fontWeight: 600 }}>
                简中官方译名覆写
              </div>
              <button
                className={`toggle ${overview.enable_sc_official ? "toggle--on" : ""}`}
                onClick={handleToggleScOfficial}
                disabled={scRunning}
                aria-label="切换简中官译覆写"
              />
            </div>
            <div className="switch-row__hint" style={{ marginBottom: 10 }}>
              状态：{overview.sc_overlay_ready ? "sc_official.cdb 已就绪" : "未生成"}（直连 YGOCDB 增量同步）
            </div>
            <div className="sub-panel__footer row-gap">
              <button
                className="btn btn--primary"
                disabled={!overview.resources_ready || scRunning}
                onClick={handleUpdateScOverlay}
              >
                <RefreshCw size={14} />
                {scRunning ? "正在更新…" : "更新简中官译"}
              </button>
            </div>
          </div>

          <div className="sub-panel">
            <div className="row-between" style={{ marginBottom: 8 }}>
              <div className="switch-row__title" style={{ fontWeight: 600, display: "flex", alignItems: "center", gap: 6 }}>
                <ImageIcon size={14} color="#38BDF8" />
                高清卡图覆写
              </div>
              <div className="tabs">
                <button
                  className={`tab-btn ${activePicsLang === "sc" ? "tab-btn--active" : ""}`}
                  style={{ padding: "3px 10px", fontSize: 11.5 }}
                  onClick={() => handleSelectPicsMode("sc")}
                >
                  简中 ({overview.pics_sc_count})
                </button>
                <button
                  className={`tab-btn ${activePicsLang === "jp" ? "tab-btn--active" : ""}`}
                  style={{ padding: "3px 10px", fontSize: 11.5 }}
                  onClick={() => handleSelectPicsMode("jp")}
                >
                  OCG ({overview.pics_jp_count})
                </button>
              </div>
            </div>
            <div className="sub-panel__footer row-gap">
              <button
                className="btn btn--primary"
                disabled={!overview.resources_ready || picsRunning}
                onClick={() => handleSyncPics(activePicsLang, "all")}
              >
                <Download size={13} />
                更新全卡图
              </button>
              <button
                className="btn"
                disabled={!overview.resources_ready || picsRunning}
                onClick={() => handleSyncPics(activePicsLang, "decks")}
              >
                只更新当前卡组
              </button>
              {picsRunning && (
                <button
                  className="btn btn--danger"
                  onClick={() => api.cancelPicsOverlay()}
                >
                  <Square size={12} />
                  取消
                </button>
              )}
            </div>
          </div>
        </div>

        {overlayProgress && (
          <div className="progress-box">
            <div className="row-between" style={{ fontSize: 12 }}>
              <span>{overlayProgress.message}</span>
              <span style={{ color: "var(--cyan-soft)" }}>
                {overlayProgress.total > 0
                  ? `${overlayProgress.current} / ${overlayProgress.total}`
                  : ""}
                {overlayProgress.qps > 0 ? ` · ${overlayProgress.qps.toFixed(1)} 张/s` : ""}
              </span>
            </div>
            <div className="progress-track">
              <div className="progress-bar" style={{ width: `${overlayPct}%` }} />
            </div>
          </div>
        )}
        {overlayNotice && (
          <div className={`banner banner--${overlayNotice.kind}`} style={{ marginTop: 10 }}>
            {overlayNotice.text}
          </div>
        )}
      </section>

      <section className="glass-card">
        <div className="row-between" style={{ marginBottom: 10 }}>
          <h2 className="card-title" style={{ marginBottom: 0 }}>
            <ShieldCheck size={15} color="#38BDF8" />
            HTmod 本体签名热更（Ed25519）
          </h2>
          <div className="row-gap">
            {overview.can_rollback_kernel && (
              <button
                className="btn"
                disabled={applyingSelf}
                onClick={handleRollbackKernel}
              >
                <RotateCcw size={13} />
                回滚上一版
              </button>
            )}
            <button
              className="btn"
              disabled={checkingSelf || applyingSelf}
              onClick={handleCheckSelfUpdate}
            >
              <RefreshCw size={14} />
              {checkingSelf ? "验签检查中…" : "检查本体更新"}
            </button>
          </div>
        </div>

        <div className="row-between">
          <div className="switch-row__hint">
            当前内核版本：{overview.kernel_build_id ?? "未释放"} · 启动器 v{overview.launcher_version}
            {overview.previous_kernel_build_id ? ` · 可回滚：${overview.previous_kernel_build_id}` : ""}
          </div>
          {selfUpdateInfo && (
            <div className="row-gap">
              {(selfUpdateInfo.kernel_update_available || selfUpdateInfo.assets_update_available) && (
                <button
                  className="btn btn--primary"
                  disabled={applyingSelf}
                  onClick={handleApplyKernelUpdate}
                >
                  <Download size={14} />
                  {applyingSelf ? "热更中…" : `热更内核 v${selfUpdateInfo.manifest.htmod_version}`}
                </button>
              )}
              {selfUpdateInfo.launcher_update_available && (
                <button
                  className="btn btn--primary"
                  disabled={applyingSelf}
                  onClick={handleDownloadLauncher}
                >
                  <Download size={14} />
                  {overview.platform === "windows"
                    ? `一键升级并重启 v${selfUpdateInfo.manifest.launcher_version}`
                    : `升级启动器 v${selfUpdateInfo.manifest.launcher_version}`}
                </button>
              )}
            </div>
          )}
        </div>

        {selfUpdateProgress && (
          <div className="progress-box">
            <div className="row-between" style={{ fontSize: 12 }}>
              <span>{selfUpdateProgress.message}</span>
              <span style={{ color: "var(--cyan-soft)" }}>
                {selfUpdateProgress.bytes_total > 0
                  ? `${formatBytes(selfUpdateProgress.bytes_downloaded)} / ${formatBytes(
                      selfUpdateProgress.bytes_total
                    )}`
                  : ""}
              </span>
            </div>
            <div className="progress-track">
              <div className="progress-bar" style={{ width: `${selfPct}%` }} />
            </div>
          </div>
        )}
        {selfNotice && (
          <div className={`banner banner--${selfNotice.kind}`} style={{ marginTop: 10 }}>
            {selfNotice.text}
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
