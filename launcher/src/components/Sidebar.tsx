import { Home, FolderSync, SlidersHorizontal, Terminal } from "lucide-react";
import type { AppOverview, NavPage } from "../types/api";

interface SidebarProps {
  active: NavPage;
  onSelect: (page: NavPage) => void;
  overview: AppOverview | null;
}

const NAV_ITEMS: { id: NavPage; label: string; icon: typeof Home }[] = [
  { id: "home", label: "首页", icon: Home },
  { id: "compat", label: "数据与兼容", icon: FolderSync },
  { id: "settings", label: "游戏设置", icon: SlidersHorizontal },
  { id: "diagnostics", label: "日志诊断", icon: Terminal },
];

export function Sidebar({ active, onSelect, overview }: SidebarProps) {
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
              <Icon size={17} />
              <span>{item.label}</span>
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
            内核状态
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
            资源快照
          </span>
          <span>
            {overview?.resources.official_version ?? "待同步"}
          </span>
        </div>
        <div className="status-row">
          <span>运行中窗口</span>
          <span>{overview?.running_game_count ?? 0}</span>
        </div>
      </div>
    </aside>
  );
}
