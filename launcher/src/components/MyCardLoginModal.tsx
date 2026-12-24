import { useState, type FormEvent } from "react";
import { Lock, X, ShieldCheck } from "lucide-react";
import { api } from "../api/tauri";
import type { MyCardAccountInfo } from "../types/api";

interface MyCardLoginModalProps {
  onClose: () => void;
  onSuccess: (info: MyCardAccountInfo) => void;
}

export function MyCardLoginModal({ onClose, onSuccess }: MyCardLoginModalProps) {
  const [account, setAccount] = useState("");
  const [password, setPassword] = useState("");
  const [loading, setLoading] = useState(false);
  const [error, setError] = useState<string | null>(null);

  const handleSubmit = async (e: FormEvent) => {
    e.preventDefault();
    if (!account.trim() || !password) return;
    setLoading(true);
    setError(null);
    try {
      const info = await api.mycardLogin(account.trim(), password);
      onSuccess(info);
    } catch (err) {
      setError(String(err));
    } finally {
      setLoading(false);
    }
  };

  return (
    <div className="modal-backdrop" onClick={onClose}>
      <div className="modal-card" onClick={(e) => e.stopPropagation()}>
        <div className="row-between" style={{ marginBottom: 14 }}>
          <h2 className="card-title" style={{ margin: 0 }}>
            <Lock size={15} color="#38BDF8" />
            登录 MyCard 账号
          </h2>
          <button
            className="btn"
            style={{ padding: "4px 6px", border: "none", background: "transparent" }}
            onClick={onClose}
            aria-label="关闭登录窗"
          >
            <X size={16} />
          </button>
        </div>

        <form onSubmit={handleSubmit} style={{ display: "flex", flexDirection: "column", gap: 12 }}>
          <div className="field">
            <label className="field__label">用户名 / 邮箱</label>
            <input
              className="input"
              value={account}
              onChange={(e) => setAccount(e.target.value)}
              placeholder="输入萌卡账号"
              autoFocus
            />
          </div>
          <div className="field">
            <label className="field__label">密码</label>
            <input
              className="input"
              type="password"
              value={password}
              onChange={(e) => setPassword(e.target.value)}
              placeholder="输入密码（仅用于换取 Token，不落盘明文）"
            />
          </div>

          {error && <div className="banner banner--error">{error}</div>}

          <div
            style={{
              display: "flex",
              alignItems: "center",
              gap: 6,
              fontSize: 11.5,
              color: "var(--text-muted)",
            }}
          >
            <ShieldCheck size={13} color="#34D399" />
            会话凭据加密保存于系统钥匙串（Windows DPAPI / macOS Keychain）
          </div>

          <div className="row-between" style={{ marginTop: 4 }}>
            <button type="button" className="btn" onClick={onClose}>
              取消
            </button>
            <button
              type="submit"
              className="btn btn--primary"
              disabled={loading || !account.trim() || !password}
            >
              {loading ? "登录中…" : "登录"}
            </button>
          </div>
        </form>
      </div>
    </div>
  );
}
