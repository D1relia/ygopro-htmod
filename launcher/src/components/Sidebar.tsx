import { Swords, SlidersHorizontal, FolderSync, Terminal } from "lucide-react";
import type { AppOverview, NavPage } from "../types/api";

interface SidebarProps {
  active: NavPage;
  onSelect: (page: NavPage) => void;
  overview: AppOverview | null;
  hasUpdate?: boolean;
}

const NAV_ITEMS: { id: NavPage; label: string; icon: typeof Swords }[] = [
  { id: "play", label: "决斗", icon: Swords },
  { id: "settings", label: "游戏设置", icon: SlidersHorizontal },
  { id: "console", label: "控制台", icon: FolderSync },
  { id: "diagnostics", label: "日志诊断", icon: Terminal },
];

export function Sidebar({ active, onSelect, overview, hasUpdate }: SidebarProps) {
  const preReady = Boolean(overview?.resources.prerelease_snapshot);
  return (
    <aside className="sidebar">
      <nav className="sidebar__nav">
        {NAV_ITEMS.map((item) => {
          const Icon = item.icon;
          const isActive = active === item.id;
          return (
            <button
              key={item.id}
              className={`nav-item ${isActive ? "nav-item--active" : ""}`}
              onClick={() => onSelect(item.id)}
            >
              <Icon size={16} />
              <span style={{ flex: 1 }}>{item.label}</span>
              {item.id === "console" && hasUpdate && (
                <span className="badge badge--cyan" style={{ padding: "1px 6px", fontSize: 10.5 }}>
                  新版本
                </span>
              )}
            </button>
          );
        })}
      </nav>

      <div className="sidebar__status">
        <div className="status-row">
          <span>
            <span
              className={`status-dot ${
                overview?.kernel_ready ? "status-dot--ok" : "status-dot--warn"
              }`}
            />
            内核
          </span>
          <span>
            {overview?.kernel_ready
              ? `v${overview.kernel_meta?.htmod_version ?? "就绪"}`
              : "未释放"}
          </span>
        </div>
        <div className="status-row">
          <span>
            <span
              className={`status-dot ${
                overview?.resources_ready ? "status-dot--ok" : "status-dot--warn"
              }`}
            />
            正式资源
          </span>
          <span>{overview?.resources.official_version ?? "待同步"}</span>
        </div>
        <div className="status-row">
          <span>
            <span
              className={`status-dot ${
                !overview?.enable_prerelease
                  ? "status-dot--muted"
                  : preReady
                  ? "status-dot--ok"
                  : "status-dot--warn"
              }`}
            />
            超先行卡
          </span>
          <span>
            {!overview?.enable_prerelease
              ? "已关闭"
              : overview?.resources.prerelease_version ?? "待同步"}
          </span>
        </div>
        <div className="status-row">
          <span>运行窗口</span>
          <span>{overview?.running_game_count ?? 0}</span>
        </div>
      </div>
    </aside>
  );
}
