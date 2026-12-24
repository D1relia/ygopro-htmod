import { useEffect, useState } from "react";
import { getCurrentWindow } from "@tauri-apps/api/window";
import { Minus, Square, X, Copy } from "lucide-react";

interface TitleBarProps {
  platform: string;
  launcherVersion: string;
  htmodVersion?: string;
}

export function TitleBar({ platform, launcherVersion, htmodVersion }: TitleBarProps) {
  const isMac = platform === "macos";
  const [maximized, setMaximized] = useState(false);

  useEffect(() => {
    if (isMac) return;
    const win = getCurrentWindow();
    win.isMaximized().then(setMaximized).catch(() => {});
    const unlistenPromise = win.onResized(() => {
      win.isMaximized().then(setMaximized).catch(() => {});
    });
    return () => {
      unlistenPromise.then((fn) => fn()).catch(() => {});
    };
  }, [isMac]);

  const handleMinimize = () => {
    getCurrentWindow().minimize().catch(() => {});
  };

  const handleToggleMaximize = () => {
    getCurrentWindow().toggleMaximize().catch(() => {});
  };

  const handleClose = () => {
    getCurrentWindow().close().catch(() => {});
  };

  return (
    <header
      className={`titlebar ${isMac ? "titlebar--macos" : ""}`}
      data-tauri-drag-region
    >
      <div className="titlebar__brand" data-tauri-drag-region>
        <span className="titlebar__logo" />
        <span className="titlebar__title">YGOPro-HTmod</span>
        <span className="titlebar__version">
          {htmodVersion ? `HTmod v${htmodVersion}` : `Launcher v${launcherVersion}`}
        </span>
      </div>

      {!isMac && (
        <div className="titlebar__controls">
          <button
            className="titlebar__btn"
            onClick={handleMinimize}
            title="最小化"
            aria-label="最小化"
          >
            <Minus size={14} />
          </button>
          <button
            className="titlebar__btn"
            onClick={handleToggleMaximize}
            title={maximized ? "还原" : "最大化"}
            aria-label={maximized ? "还原" : "最大化"}
          >
            {maximized ? <Copy size={12} /> : <Square size={12} />}
          </button>
          <button
            className="titlebar__btn titlebar__btn--close"
            onClick={handleClose}
            title="关闭"
            aria-label="关闭"
          >
            <X size={15} />
          </button>
        </div>
      )}
    </header>
  );
}
