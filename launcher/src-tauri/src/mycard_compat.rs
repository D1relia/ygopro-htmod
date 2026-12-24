use crate::kernel::resolve_active_kernel_paths;
use serde::Serialize;
use std::fs;
use std::path::{Path, PathBuf};
use walkdir::WalkDir;

#[cfg(target_os = "macos")]
use std::process::Command;

#[derive(Debug, Clone, Serialize)]
pub struct ImportReport {
    pub source_dir: String,
    pub decks_copied: usize,
    pub decks_skipped: usize,
    pub replays_copied: usize,
    pub replays_skipped: usize,
}

#[derive(Debug, Clone, Serialize)]
pub struct CompatSyncReport {
    pub target_dir: String,
    pub kernel_updated: bool,
    pub textures_copied: usize,
    pub fonts_copied: usize,
    pub macos_resigned: bool,
}

pub fn is_valid_mycard_dir(path: &Path) -> bool {
    if !path.is_dir() {
        return false;
    }
    path.join("cards.cdb").is_file()
        || path.join("ygopro.exe").is_file()
        || path.join("ygopro.app").is_dir()
        || path.join("YGOPro.app").is_dir()
}

pub fn detect_mycard_dirs() -> Vec<String> {
    let mut candidates: Vec<PathBuf> = Vec::new();

    #[cfg(windows)]
    {
        if let Some(roaming) = dirs::data_dir() {
            candidates.push(roaming.join("MyCardLibrary").join("ygopro"));
        }
        for drive in ["C:\\", "D:\\", "E:\\", "F:\\"] {
            candidates.push(PathBuf::from(drive).join("MyCardLibrary").join("ygopro"));
        }
    }

    #[cfg(target_os = "macos")]
    {
        if let Some(home) = dirs::home_dir() {
            candidates.push(
                home.join("Library")
                    .join("Application Support")
                    .join("MyCardLibrary")
                    .join("ygopro"),
            );
        }
    }

    let mut found = Vec::new();
    for c in candidates {
        if is_valid_mycard_dir(&c) {
            let s = c.to_string_lossy().to_string();
            if !found.contains(&s) {
                found.push(s);
            }
        }
    }
    found
}

fn copy_tree_skip_existing(src_dir: &Path, dst_dir: &Path) -> Result<(usize, usize), String> {
    if !src_dir.is_dir() {
        return Ok((0, 0));
    }
    fs::create_dir_all(dst_dir)
        .map_err(|e| format!("无法创建目录 {}: {e}", dst_dir.display()))?;

    let mut copied = 0usize;
    let mut skipped = 0usize;
    for entry in WalkDir::new(src_dir).into_iter() {
        let entry = entry.map_err(|e| format!("读取源目录失败 {}: {e}", src_dir.display()))?;
        if !entry.file_type().is_file() {
            continue;
        }
        let rel = entry
            .path()
            .strip_prefix(src_dir)
            .map_err(|e| format!("计算相对路径失败: {e}"))?;
        let target = dst_dir.join(rel);
        if target.exists() {
            skipped += 1;
            continue;
        }
        if let Some(parent) = target.parent() {
            fs::create_dir_all(parent)
                .map_err(|e| format!("创建目标子目录失败 {}: {e}", parent.display()))?;
        }
        fs::copy(entry.path(), &target).map_err(|e| {
            format!(
                "复制文件失败 {} -> {}: {e}",
                entry.path().display(),
                target.display()
            )
        })?;
        copied += 1;
    }
    Ok((copied, skipped))
}

pub fn import_mycard_userdata(mycard_dir: &Path, userdata_dir: &Path) -> Result<ImportReport, String> {
    if !mycard_dir.is_dir() {
        return Err(format!("萌卡目录不存在: {}", mycard_dir.display()));
    }
    fs::create_dir_all(userdata_dir)
        .map_err(|e| format!("无法创建用户数据目录 {}: {e}", userdata_dir.display()))?;

    // Strictly import ONLY deck/ and replay/; NEVER import system.conf.
    let (decks_copied, decks_skipped) =
        copy_tree_skip_existing(&mycard_dir.join("deck"), &userdata_dir.join("deck"))?;
    let (replays_copied, replays_skipped) =
        copy_tree_skip_existing(&mycard_dir.join("replay"), &userdata_dir.join("replay"))?;

    Ok(ImportReport {
        source_dir: mycard_dir.to_string_lossy().to_string(),
        decks_copied,
        decks_skipped,
        replays_copied,
        replays_skipped,
    })
}

fn copy_tree_overwrite(src_dir: &Path, dst_dir: &Path) -> Result<usize, String> {
    if !src_dir.is_dir() {
        return Ok(0);
    }
    fs::create_dir_all(dst_dir)
        .map_err(|e| format!("无法创建目录 {}: {e}", dst_dir.display()))?;
    let mut count = 0usize;
    for entry in WalkDir::new(src_dir).into_iter() {
        let entry = entry.map_err(|e| format!("遍历资源目录失败: {e}"))?;
        if !entry.file_type().is_file() {
            continue;
        }
        let rel = entry
            .path()
            .strip_prefix(src_dir)
            .map_err(|e| format!("计算相对路径失败: {e}"))?;
        let target = dst_dir.join(rel);
        if let Some(parent) = target.parent() {
            fs::create_dir_all(parent)
                .map_err(|e| format!("创建目标子目录失败 {}: {e}", parent.display()))?;
        }
        fs::copy(entry.path(), &target).map_err(|e| {
            format!(
                "写入文件失败 {} -> {}: {e}",
                entry.path().display(),
                target.display()
            )
        })?;
        count += 1;
    }
    Ok(count)
}

pub fn sync_htmod_to_mycard(versions_dir: &Path, mycard_dir: &Path) -> Result<CompatSyncReport, String> {
    if !is_valid_mycard_dir(mycard_dir) {
        return Err(format!(
            "所选目录不是有效的萌卡 YGOPro 目录: {}",
            mycard_dir.display()
        ));
    }
    let (_ptr, _ver_dir, exe_path, assets_dir) = resolve_active_kernel_paths(versions_dir)
        .ok_or_else(|| "当前没有已就绪的 HTmod 内核可供同步。".to_string())?;

    #[allow(unused_mut)]
    let mut macos_resigned = false;

    #[cfg(windows)]
    {
        let target_exe = mycard_dir.join("ygopro.exe");
        fs::copy(&exe_path, &target_exe).map_err(|e| {
            format!(
                "覆盖 {} 失败（请确认萌卡游戏已完全关闭）: {e}",
                target_exe.display()
            )
        })?;
    }

    #[cfg(target_os = "macos")]
    {
        use std::os::unix::fs::PermissionsExt;
        let app_bundle = if mycard_dir.join("ygopro.app").is_dir() {
            mycard_dir.join("ygopro.app")
        } else if mycard_dir.join("YGOPro.app").is_dir() {
            mycard_dir.join("YGOPro.app")
        } else {
            return Err("未在该目录找到 ygopro.app 或 YGOPro.app".to_string());
        };

        let plist = app_bundle.join("Contents").join("Info.plist");
        let exec_name = Command::new("/usr/libexec/PlistBuddy")
            .args(["-c", "Print :CFBundleExecutable"])
            .arg(&plist)
            .output()
            .ok()
            .and_then(|o| {
                if o.status.success() {
                    let s = String::from_utf8_lossy(&o.stdout).trim().to_string();
                    if s.is_empty() { None } else { Some(s) }
                } else {
                    None
                }
            })
            .unwrap_or_else(|| "ygopro".to_string());

        let target_bin = app_bundle.join("Contents").join("MacOS").join(&exec_name);
        if let Some(parent) = target_bin.parent() {
            fs::create_dir_all(parent).map_err(|e| format!("创建 MacOS 目录失败: {e}"))?;
        }
        fs::copy(&exe_path, &target_bin)
            .map_err(|e| format!("覆盖 {} 失败: {e}", target_bin.display()))?;
        let mut perms = fs::metadata(&target_bin)
            .map_err(|e| format!("读取权限失败: {e}"))?
            .permissions();
        perms.set_mode(0o755);
        fs::set_permissions(&target_bin, perms)
            .map_err(|e| format!("设置执行权限失败: {e}"))?;

        let _ = Command::new("xattr").args(["-cr"]).arg(&app_bundle).status();
        let sign_status = Command::new("codesign")
            .args(["--force", "--deep", "--sign", "-"])
            .arg(&app_bundle)
            .status()
            .map_err(|e| format!("执行 codesign 失败: {e}"))?;
        if !sign_status.success() {
            return Err("macOS ad-hoc 重签名失败".to_string());
        }
        macos_resigned = true;
    }

    let mut textures_copied = 0usize;
    let mut fonts_copied = 0usize;
    if let Some(assets) = assets_dir {
        textures_copied = copy_tree_overwrite(&assets.join("textures"), &mycard_dir.join("textures"))?;
        fonts_copied = copy_tree_overwrite(&assets.join("fonts"), &mycard_dir.join("fonts"))?;
    }

    Ok(CompatSyncReport {
        target_dir: mycard_dir.to_string_lossy().to_string(),
        kernel_updated: true,
        textures_copied,
        fonts_copied,
        macos_resigned,
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn import_skips_existing_and_ignores_system_conf() {
        let base = std::env::temp_dir().join(format!("htmod_import_test_{}", std::process::id()));
        let _ = fs::remove_dir_all(&base);
        let src = base.join("mycard");
        let dst = base.join("userdata");
        fs::create_dir_all(src.join("deck").join("meta")).unwrap();
        fs::create_dir_all(src.join("replay")).unwrap();
        fs::create_dir_all(dst.join("deck").join("meta")).unwrap();

        fs::write(src.join("deck").join("a.ydk"), b"new-a").unwrap();
        fs::write(src.join("deck").join("meta").join("b.ydk"), b"new-b").unwrap();
        fs::write(src.join("replay").join("r1.yrp"), b"replay-1").unwrap();
        fs::write(src.join("system.conf"), b"modern_ui = 0").unwrap();
        fs::write(dst.join("deck").join("meta").join("b.ydk"), b"existing-b").unwrap();

        let report = import_mycard_userdata(&src, &dst).unwrap();
        assert_eq!(report.decks_copied, 1);
        assert_eq!(report.decks_skipped, 1);
        assert_eq!(report.replays_copied, 1);
        assert_eq!(report.replays_skipped, 0);
        assert_eq!(
            fs::read(dst.join("deck").join("meta").join("b.ydk")).unwrap(),
            b"existing-b"
        );
        assert!(!dst.join("system.conf").exists());

        let _ = fs::remove_dir_all(&base);
    }
}
