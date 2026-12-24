import { useEffect, useState } from "react";
import { open } from "@tauri-apps/plugin-dialog";
import { FolderOpen, Import, Layers, RefreshCw } from "lucide-react";
import { api } from "../api/tauri";
import type { AppOverview, CompatSyncReport, ImportReport } from "../types/api";

interface CompatPageProps {
  overview: AppOverview;
  onRefresh: () => Promise<void>;
}

export function CompatPage({ overview, onRefresh }: CompatPageProps) {
  const [detected, setDetected] = useState<string[]>(overview.detected_mycard_dirs);
  const [targetDir, setTargetDir] = useState<string>(
    overview.last_mycard_dir || overview.detected_mycard_dirs[0] || ""
  );
  const [importing, setImporting] = useState(false);
  const [syncingCompat, setSyncingCompat] = useState(false);
  const [importReport, setImportReport] = useState<ImportReport | null>(null);
  const [compatReport, setCompatReport] = useState<CompatSyncReport | null>(null);
  const [errorMsg, setErrorMsg] = useState<string | null>(null);

  useEffect(() => {
    setDetected(overview.detected_mycard_dirs);
    if (!targetDir && overview.detected_mycard_dirs[0]) {
      setTargetDir(overview.detected_mycard_dirs[0]);
    }
  }, [overview.detected_mycard_dirs, targetDir]);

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
    setErrorMsg(null);
    setImportReport(null);
    try {
      const report = await api.importMycardData(targetDir.trim());
      setImportReport(report);
      await onRefresh();
    } catch (e) {
      setErrorMsg(String(e));
    } finally {
      setImporting(false);
    }
  };

  const handleCompatSync = async () => {
    if (!targetDir.trim()) return;
    setSyncingCompat(true);
    setErrorMsg(null);
    setCompatReport(null);
    try {
      const report = await api.syncHtmodToMycard(targetDir.trim());
      setCompatReport(report);
      await onRefresh();
    } catch (e) {
      setErrorMsg(String(e));
    } finally {
      setSyncingCompat(false);
    }
  };

  return (
    <div className="page">
      <div className="page-header">
        <div>
          <h1 className="page-title">数据与兼容</h1>
          <p className="page-subtitle">
            从老版萌卡导入卡组录像，或轻量同步 HTmod 内核至本机已有萌卡
          </p>
        </div>
      </div>

      <section className="glass-card">
        <div className="row-between" style={{ marginBottom: 8 }}>
          <h2 className="card-title" style={{ marginBottom: 0 }}>
            本机 MyCard (萌卡) YGOPro 目录
          </h2>
          <button className="btn" onClick={handleRedetect}>
            <RefreshCw size={14} />
            重新探测
          </button>
        </div>
        <div className="row-gap" style={{ flexWrap: "nowrap" }}>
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
          <div style={{ marginTop: 8, fontSize: 12, color: "var(--text-muted)" }}>
            自动探测结果：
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
      </section>

      <div className="grid-2">
        <section className="glass-card">
          <h2 className="card-title">
            <Import size={16} color="#38BDF8" />
            老用户数据一键导入
          </h2>
          <p className="card-desc">
            仅安全复制 <code>deck/</code>（保留子分类）与 <code>replay/</code> 到独立客户端用户目录；
            <strong>不导入 system.conf</strong>（保持 HTmod 推荐默认），同名文件默认跳过且绝不改动原目录。
          </p>
          <button
            className="btn btn--primary"
            disabled={!targetDir.trim() || importing}
            onClick={handleImport}
          >
            <Import size={14} />
            {importing ? "正在导入…" : "开始导入卡组与录像"}
          </button>

          {importReport && (
            <div className="banner banner--ok" style={{ marginTop: 12 }}>
              导入完成：卡组新增 <strong>{importReport.decks_copied}</strong>（跳过{" "}
              {importReport.decks_skipped}），录像新增{" "}
              <strong>{importReport.replays_copied}</strong>（跳过{" "}
              {importReport.replays_skipped}）。
            </div>
          )}
        </section>

        <section className="glass-card">
          <h2 className="card-title">
            <Layers size={16} color="#38BDF8" />
            轻量同步 HTmod 到本机萌卡
          </h2>
          <p className="card-desc">
            将当前内置的 HTmod 内核、高清贴图与 MiSans 字体直接覆盖写入上方萌卡目录（不维护本地备份，如需还原请使用萌卡客户端校验功能）。
            {overview.platform === "macos" && " macOS 将自动执行 xattr 清理与 ad-hoc 重签名。"}
          </p>
          <button
            className="btn"
            disabled={!targetDir.trim() || !overview.kernel_ready || syncingCompat}
            onClick={handleCompatSync}
          >
            <Layers size={14} />
            {syncingCompat ? "正在覆盖同步…" : "同步内核与贴图至萌卡"}
          </button>
          {!overview.kernel_ready && (
            <div style={{ marginTop: 8, fontSize: 12, color: "var(--crimson-soft)" }}>
              当前尚无就绪内核可供同步。
            </div>
          )}

          {compatReport && (
            <div className="banner banner--ok" style={{ marginTop: 12 }}>
              同步完成：内核已更新，贴图覆盖 {compatReport.textures_copied} 项，字体覆盖{" "}
              {compatReport.fonts_copied} 项
              {compatReport.macos_resigned ? "（已完成 ad-hoc 签名）" : ""}。
            </div>
          )}
        </section>
      </div>

      {errorMsg && <div className="banner banner--error">{errorMsg}</div>}
    </div>
  );
}
