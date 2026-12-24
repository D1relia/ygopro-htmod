use chrono::Local;
use serde::Serialize;
use std::collections::VecDeque;
use std::fs::{self, OpenOptions};
use std::io::Write;
use std::path::{Path, PathBuf};
use std::sync::Mutex;

const MAX_MEMORY_ENTRIES: usize = 500;
const MAX_LOG_FILE_BYTES: u64 = 2 * 1024 * 1024;

#[derive(Debug, Clone, Serialize)]
pub struct LogEntry {
    pub timestamp: String,
    pub level: String,
    pub message: String,
}

struct LoggerInner {
    log_file: PathBuf,
    entries: VecDeque<LogEntry>,
}

pub struct AppLogger {
    inner: Mutex<LoggerInner>,
}

impl AppLogger {
    pub fn new(logs_dir: &Path) -> Self {
        let _ = fs::create_dir_all(logs_dir);
        let log_file = logs_dir.join("launcher.log");
        Self {
            inner: Mutex::new(LoggerInner {
                log_file,
                entries: VecDeque::with_capacity(MAX_MEMORY_ENTRIES),
            }),
        }
    }

    pub fn set_logs_dir(&self, logs_dir: &Path) {
        let _ = fs::create_dir_all(logs_dir);
        if let Ok(mut guard) = self.inner.lock() {
            guard.log_file = logs_dir.join("launcher.log");
        }
    }

    pub fn log(&self, level: &str, message: impl AsRef<str>) {
        let msg = message.as_ref().to_string();
        let timestamp = Local::now().format("%Y-%m-%d %H:%M:%S%.3f").to_string();
        let entry = LogEntry {
            timestamp: timestamp.clone(),
            level: level.to_string(),
            message: msg.clone(),
        };
        let line = format!("[{timestamp}] [{level}] {msg}\n");

        if let Ok(mut guard) = self.inner.lock() {
            if guard.entries.len() >= MAX_MEMORY_ENTRIES {
                guard.entries.pop_front();
            }
            guard.entries.push_back(entry);

            rotate_if_needed(&guard.log_file);
            if let Some(parent) = guard.log_file.parent() {
                let _ = fs::create_dir_all(parent);
            }
            if let Ok(mut file) = OpenOptions::new()
                .create(true)
                .append(true)
                .open(&guard.log_file)
            {
                let _ = file.write_all(line.as_bytes());
            }
        }
    }

    pub fn info(&self, message: impl AsRef<str>) {
        self.log("INFO", message);
    }

    pub fn warn(&self, message: impl AsRef<str>) {
        self.log("WARN", message);
    }

    pub fn error(&self, message: impl AsRef<str>) {
        self.log("ERROR", message);
    }

    pub fn recent(&self, limit: usize) -> Vec<LogEntry> {
        let Ok(guard) = self.inner.lock() else {
            return Vec::new();
        };
        let total = guard.entries.len();
        let skip = total.saturating_sub(limit);
        guard.entries.iter().skip(skip).cloned().collect()
    }
}

fn rotate_if_needed(path: &Path) {
    let Ok(meta) = fs::metadata(path) else {
        return;
    };
    if meta.len() >= MAX_LOG_FILE_BYTES {
        let backup = path.with_extension("log.1");
        let _ = fs::remove_file(&backup);
        let _ = fs::rename(path, backup);
    }
}

pub fn read_tail_lines(path: &Path, max_lines: usize) -> String {
    let Ok(content) = fs::read_to_string(path) else {
        return String::new();
    };
    let lines: Vec<&str> = content.lines().collect();
    let start = lines.len().saturating_sub(max_lines);
    lines[start..].join("\n")
}
