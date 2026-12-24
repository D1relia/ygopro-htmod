import { useEffect, useState } from "react";
import { RefreshCw, FolderOpen, Copy, Check } from "lucide-react";
import { api } from "../api/tauri";
import type { DiagnosticsInfo } from "../types/api";

export function DiagnosticsPage() {
  const [diag, setDiag] = useState<DiagnosticsInfo | null>(null);
  const [tab, setTab] = useState<"launcher" | "game">("launcher");
  const [copied, setCopied] = useState(false);

  const load = () => {
    api.getDiagnostics().then(setDiag).catch(() => {});
  };

  useEffect(() => {
    load();
  }, []);

  const handleCopySummary = async () => {
    if (!diag) return;
    const summary = [
      `App: YGOPro-HTmod Launcher v${diag.launcher_version}`,
      `Platform: ${diag.platform}`,
      `Kernel: ${diag.kernel_meta ? JSON.stringify(diag.kernel_meta) : "not ready"}`,
      `Resources Official: ${diag.resources.official_version ?? "none"} (${diag.resources.official_snapshot ?? "-"})`,
      `Resources Super-Pre: ${diag.resources.prerelease_version ?? "none"} (${diag.resources.prerelease_snapshot ?? "-"})`,
      `Data Root: ${diag.data_root}`,
      `Recent Logs (last 30):`,
      ...diag.launcher_logs.slice(-30).map((l) => `[${l.timestamp}] [${l.level}] ${l.message}`),
    ].join("\n");
    try {
      await navigator.clipboard.writeText(summary);
      setCopied(true);
      setTimeout(() => setCopied(false), 1800);
    } catch {
      // ignore clipboard errors
    }
  };

  if (!diag) {
    return (
      <div className="page">
        <p className="page-subtitle">正在采集诊断信息…</p>
      </div>
    );
  }

  return (
    <div className="page">
      <div className="page-header">
        <div>
          <h1 className="page-title">日志诊断</h1>
          <p className="page-subtitle">
            内核 --version-json 探针、目录状态与运行日志
          </p>
        </div>
        <div className="row-gap">
          <button className="btn" onClick={load}>
            <RefreshCw size={14} />
            刷新
          </button>
          <button className="btn btn--primary" onClick={handleCopySummary}>
            {copied ? <Check size={14} /> : <Copy size={14} />}
            {copied ? "已复制摘要" : "复制诊断摘要"}
          </button>
        </div>
      </div>

      <section className="glass-card">
        <h2 className="card-title">内核元数据与目录</h2>
        <div className="kv-table" style={{ marginBottom: 14 }}>
          <div className="kv-table__k">启动器版本</div>
          <div className="kv-table__v">
            v{diag.launcher_version} ({diag.platform})
          </div>
          <div className="kv-table__k">内核版本探针</div>
          <div className="kv-table__v">
            {diag.kernel_meta
              ? `HTmod v${diag.kernel_meta.htmod_version} · ${diag.kernel_meta.platform}/${diag.kernel_meta.arch} (${diag.kernel_meta.simd}) · PRO ${diag.kernel_meta.pro_version_hex}`
              : "未检测到就绪内核"}
          </div>
          <div className="kv-table__k">内核能力集</div>
          <div className="kv-table__v">
            {diag.kernel_meta ? diag.kernel_meta.capabilities.join(", ") : "-"}
          </div>
          <div className="kv-table__k">数据根目录</div>
          <div className="kv-table__v">{diag.data_root}</div>
          <div className="kv-table__k">引导配置文件</div>
          <div className="kv-table__v">{diag.config_file}</div>
          <div className="kv-table__k">正式资源快照</div>
          <div className="kv-table__v">
            {diag.resources.official_snapshot ?? "无"}
          </div>
          <div className="kv-table__k">超先行卡快照</div>
          <div className="kv-table__v">
            {diag.resources.prerelease_snapshot ?? "无"}
          </div>
        </div>
        <div className="row-gap">
          <button className="btn" onClick={() => api.openPath(diag.data_root)}>
            <FolderOpen size={14} /> 数据根目录
          </button>
          <button className="btn" onClick={() => api.openPath(diag.userdata_dir)}>
            <FolderOpen size={14} /> 用户数据 (userdata)
          </button>
          <button className="btn" onClick={() => api.openPath(diag.resources_dir)}>
            <FolderOpen size={14} /> 资源目录 (resources)
          </button>
          <button className="btn" onClick={() => api.openPath(diag.logs_dir)}>
            <FolderOpen size={14} /> 日志目录 (logs)
          </button>
        </div>
      </section>

      <section className="glass-card">
        <div className="row-between" style={{ marginBottom: 10 }}>
          <div className="tabs">
            <button
              className={`tab-btn ${tab === "launcher" ? "tab-btn--active" : ""}`}
              onClick={() => setTab("launcher")}
            >
              启动器日志 ({diag.launcher_logs.length})
            </button>
            <button
              className={`tab-btn ${tab === "game" ? "tab-btn--active" : ""}`}
              onClick={() => setTab("game")}
            >
              游戏 error.log
            </button>
          </div>
        </div>

        <div className="log-box">
          {tab === "launcher" ? (
            diag.launcher_logs.length === 0 ? (
              <span style={{ color: "var(--text-muted)" }}>暂无日志记录。</span>
            ) : (
              diag.launcher_logs.map((entry, i) => (
                <div key={i} className={`log-line--${entry.level}`}>
                  [{entry.timestamp}] [{entry.level}] {entry.message}
                </div>
              ))
            )
          ) : diag.game_error_log ? (
            diag.game_error_log
          ) : (
            <span style={{ color: "var(--text-muted)" }}>当前没有游戏 error.log 记录。</span>
          )}
        </div>
      </section>
    </div>
  );
}
