use fs2::FileExt;
use std::collections::HashSet;
use std::fs::{self, File, OpenOptions};
use std::path::Path;
use std::process::Child;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex};

pub struct ProcessTracker {
    active_pids: Arc<Mutex<HashSet<u32>>>,
    sync_in_progress: AtomicBool,
}

impl Default for ProcessTracker {
    fn default() -> Self {
        Self {
            active_pids: Arc::new(Mutex::new(HashSet::new())),
            sync_in_progress: AtomicBool::new(false),
        }
    }
}

impl ProcessTracker {
    pub fn register(&self, child: Child) {
        self.register_with_exit(child, |_, _| {});
    }

    pub fn register_with_exit<F>(&self, mut child: Child, on_exit: F)
    where
        F: FnOnce(u32, Option<i32>) + Send + 'static,
    {
        let pid = child.id();
        if let Ok(mut set) = self.active_pids.lock() {
            set.insert(pid);
        }
        let pids = Arc::clone(&self.active_pids);
        std::thread::spawn(move || {
            let code = child.wait().ok().and_then(|s| s.code());
            if let Ok(mut set) = pids.lock() {
                set.remove(&pid);
            }
            on_exit(pid, code);
        });
    }

    pub fn prune_and_count(&self) -> usize {
        self.active_pids.lock().map(|s| s.len()).unwrap_or(0)
    }

    pub fn is_syncing(&self) -> bool {
        self.sync_in_progress.load(Ordering::SeqCst)
    }

    pub fn acquire_sync_guard(&self, lock_path: &Path) -> Result<SyncGuard<'_>, String> {
        let running = self.prune_and_count();
        if running > 0 {
            return Err(format!(
                "当前仍有 {running} 个游戏进程正在运行，请先关闭所有 YGOPro-HTmod 窗口后再执行此操作。"
            ));
        }
        if self
            .sync_in_progress
            .compare_exchange(false, true, Ordering::SeqCst, Ordering::SeqCst)
            .is_err()
        {
            return Err("已有资源同步或数据迁移任务正在进行，请稍候。".to_string());
        }

        if let Some(parent) = lock_path.parent() {
            let _ = fs::create_dir_all(parent);
        }
        let file = OpenOptions::new()
            .create(true)
            .read(true)
            .write(true)
            .truncate(false)
            .open(lock_path)
            .map_err(|e| {
                self.sync_in_progress.store(false, Ordering::SeqCst);
                format!("无法打开同步锁文件 {}: {e}", lock_path.display())
            })?;

        if let Err(e) = file.try_lock_exclusive() {
            self.sync_in_progress.store(false, Ordering::SeqCst);
            return Err(format!("另一个启动器实例正在占用数据目录锁: {e}"));
        }

        Ok(SyncGuard {
            file,
            flag: &self.sync_in_progress,
        })
    }
}

pub struct SyncGuard<'a> {
    file: File,
    flag: &'a AtomicBool,
}

impl Drop for SyncGuard<'_> {
    fn drop(&mut self) {
        let _ = self.file.unlock();
        self.flag.store(false, Ordering::SeqCst);
    }
}
