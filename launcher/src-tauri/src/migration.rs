use serde::Serialize;
use std::fs;
use std::path::{Path, PathBuf};
use tauri::{AppHandle, Emitter};
use walkdir::WalkDir;

const MIGRATED_DIRS: &[&str] = &["userdata", "versions", "resources", "overlays"];

#[derive(Debug, Clone, Serialize)]
pub struct MigrationProgressEvent {
    pub stage: String,
    pub message: String,
    pub current: usize,
    pub total: usize,
    pub bytes_copied: u64,
    pub bytes_total: u64,
}

fn strip_windows_verbatim(path: PathBuf) -> PathBuf {
    #[cfg(windows)]
    {
        let s = path.to_string_lossy();
        if let Some(rest) = s.strip_prefix(r"\\?\UNC\") {
            return PathBuf::from(format!(r"\\{rest}"));
        }
        if let Some(rest) = s.strip_prefix(r"\\?\") {
            return PathBuf::from(rest);
        }
    }
    path
}

fn normalize_for_compare(path: &Path) -> PathBuf {
    let mut missing: Vec<std::ffi::OsString> = Vec::new();
    let mut cursor = path;
    while !cursor.exists() {
        if let Some(name) = cursor.file_name() {
            missing.push(name.to_os_string());
        }
        match cursor.parent() {
            Some(parent) if parent != cursor => cursor = parent,
            _ => break,
        }
    }
    let mut resolved = fs::canonicalize(cursor).unwrap_or_else(|_| cursor.to_path_buf());
    for part in missing.into_iter().rev() {
        resolved.push(part);
    }
    let clean = strip_windows_verbatim(resolved);
    #[cfg(windows)]
    {
        PathBuf::from(clean.to_string_lossy().to_ascii_lowercase())
    }
    #[cfg(not(windows))]
    {
        clean
    }
}

pub fn validate_migration_paths(old_root: &Path, new_root: &Path) -> Result<(), String> {
    if new_root.as_os_str().is_empty() {
        return Err("目标数据目录不能为空。".to_string());
    }
    let old_norm = normalize_for_compare(old_root);
    let new_norm = normalize_for_compare(new_root);

    if old_norm == new_norm {
        return Err("新目录与当前数据目录相同，无需迁移。".to_string());
    }
    if new_norm.starts_with(&old_norm) {
        return Err("不能将数据目录迁移到当前数据目录的子目录中。".to_string());
    }
    if old_norm.starts_with(&new_norm) {
        return Err("不能将数据目录迁移到当前数据目录的父目录中。".to_string());
    }
    Ok(())
}

pub fn migrate_data_directories(
    old_root: &Path,
    new_root: &Path,
    app: Option<&AppHandle>,
) -> Result<(usize, u64), String> {
    validate_migration_paths(old_root, new_root)?;
    fs::create_dir_all(new_root)
        .map_err(|e| format!("无法创建目标目录 {}: {e}", new_root.display()))?;

    let mut plan: Vec<(PathBuf, PathBuf, u64)> = Vec::new();
    let mut total_bytes: u64 = 0;

    for sub in MIGRATED_DIRS {
        let src_sub = old_root.join(sub);
        if !src_sub.is_dir() {
            continue;
        }
        let cache_downloads = old_root.join("resources").join("cache").join("downloads");
        for entry in WalkDir::new(&src_sub).into_iter() {
            let entry = entry.map_err(|e| format!("扫描目录失败 {}: {e}", src_sub.display()))?;
            if entry.path().starts_with(&cache_downloads) {
                continue;
            }
            if !entry.file_type().is_file() {
                continue;
            }
            let rel = entry
                .path()
                .strip_prefix(old_root)
                .map_err(|e| format!("计算相对路径失败: {e}"))?;
            let size = entry
                .metadata()
                .map_err(|e| format!("读取文件信息失败 {}: {e}", entry.path().display()))?
                .len();
            total_bytes = total_bytes.saturating_add(size);
            plan.push((entry.path().to_path_buf(), new_root.join(rel), size));
        }
    }

    let total_files = plan.len();
    let mut copied_bytes: u64 = 0;
    let mut last_emit = std::time::Instant::now();

    for (idx, (src, dst, expected_size)) in plan.iter().enumerate() {
        if let Some(parent) = dst.parent() {
            fs::create_dir_all(parent)
                .map_err(|e| format!("创建目标目录失败 {}: {e}", parent.display()))?;
        }
        let written = fs::copy(src, dst).map_err(|e| {
            format!(
                "迁移复制失败 {} -> {}: {e}",
                src.display(),
                dst.display()
            )
        })?;
        let actual_size = fs::metadata(dst)
            .map_err(|e| format!("校验目标文件失败 {}: {e}", dst.display()))?
            .len();
        if written != *expected_size || actual_size != *expected_size {
            return Err(format!(
                "迁移校验失败 {}: 期望 {} 字节，实际 {} 字节",
                dst.display(),
                expected_size,
                actual_size
            ));
        }
        copied_bytes = copied_bytes.saturating_add(actual_size);

        if let Some(handle) = app {
            if idx + 1 == total_files || last_emit.elapsed().as_millis() >= 80 {
                let _ = handle.emit(
                    "migration-progress",
                    MigrationProgressEvent {
                        stage: "copying".to_string(),
                        message: format!("正在迁移并校验文件 ({}/{})", idx + 1, total_files),
                        current: idx + 1,
                        total: total_files,
                        bytes_copied: copied_bytes,
                        bytes_total: total_bytes,
                    },
                );
                last_emit = std::time::Instant::now();
            }
        }
    }

    Ok((total_files, copied_bytes))
}

pub fn cleanup_old_data_directories(old_root: &Path) {
    for sub in MIGRATED_DIRS {
        let dir = old_root.join(sub);
        if dir.is_dir() {
            let _ = fs::remove_dir_all(&dir);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn reject_nested_migration_paths() {
        let base = std::env::temp_dir().join(format!("htmod_mig_val_{}", std::process::id()));
        let _ = fs::remove_dir_all(&base);
        fs::create_dir_all(base.join("old")).unwrap();
        assert!(validate_migration_paths(&base.join("old"), &base.join("old").join("sub")).is_err());
        assert!(validate_migration_paths(&base.join("old"), &base).is_err());
        assert!(validate_migration_paths(&base.join("old"), &base.join("old")).is_err());
        assert!(validate_migration_paths(&base.join("old"), &base.join("new")).is_ok());
        let _ = fs::remove_dir_all(&base);
    }

    #[test]
    fn migrate_copies_and_verifies_files() {
        let base = std::env::temp_dir().join(format!("htmod_mig_run_{}", std::process::id()));
        let _ = fs::remove_dir_all(&base);
        let old = base.join("old");
        let new = base.join("new");
        fs::create_dir_all(old.join("userdata").join("deck")).unwrap();
        fs::create_dir_all(old.join("resources").join("cache").join("downloads")).unwrap();
        fs::write(old.join("userdata").join("deck").join("t.ydk"), b"#main\n89631139\n").unwrap();
        fs::write(old.join("resources").join("cache").join("downloads").join("x.part"), b"skip").unwrap();
        fs::write(old.join("launcher_config.json"), b"{}").unwrap();

        let (count, _bytes) = migrate_data_directories(&old, &new, None).unwrap();
        assert_eq!(count, 1);
        assert!(new.join("userdata").join("deck").join("t.ydk").is_file());
        assert!(!new.join("resources").join("cache").join("downloads").join("x.part").exists());
        cleanup_old_data_directories(&old);
        assert!(!old.join("userdata").exists());
        assert!(old.join("launcher_config.json").exists());
        let _ = fs::remove_dir_all(&base);
    }
}
