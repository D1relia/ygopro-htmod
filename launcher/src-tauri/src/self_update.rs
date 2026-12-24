use crate::config::write_atomic_json;
use crate::kernel::{
    current_json_path, load_current_kernel, probe_kernel, CurrentKernelPointer,
};
use crate::logger::AppLogger;
use base64::Engine;
use chrono::Local;
use ed25519_dalek::{Signature, VerifyingKey};
use futures_util::StreamExt;
use reqwest::{Client, StatusCode};
use serde::{Deserialize, Serialize};
use sha2::{Digest, Sha256};
use std::collections::HashSet;
use std::fs::{self, File};
use std::io::{Read, Write};
use std::path::{Component, Path, PathBuf};
use std::time::{Duration, Instant};
use tauri::{AppHandle, Emitter};
use zip::ZipArchive;

/// Developer Ed25519 32-byte raw public key (hex).
/// Private key lives ONLY outside the repo at `%USERPROFILE%\.htmod-release\ed25519_private.pem`.
pub const EMBEDDED_ED25519_PUBKEY_HEX: &str =
    "a8485e66e4cea1cd5065cfa7467bbce0835319fe6cc446b02b5bcaaf421ef193";

const GITHUB_RELEASE_BASE: &str =
    "https://github.com/D1relia/ygopro-htmod/releases/latest/download";

const BUILTIN_MIRROR_PREFIXES: &[&str] = &[
    "",
    "https://gh-proxy.com/",
    "https://ghfast.top/",
    "https://mirror.ghproxy.com/",
];

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct ComponentArtifact {
    pub file: String,
    pub sha256: String,
    pub size: u64,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct ReleaseManifest {
    pub build_id: String,
    pub htmod_version: String,
    #[serde(default)]
    pub launcher_version: Option<String>,
    #[serde(default)]
    pub release_notes: Option<String>,
    #[serde(default)]
    pub published_at: Option<String>,
    #[serde(default)]
    pub core_windows_x64: Option<ComponentArtifact>,
    #[serde(default)]
    pub core_macos_universal: Option<ComponentArtifact>,
    #[serde(default)]
    pub assets: Option<ComponentArtifact>,
    #[serde(default)]
    pub launcher_windows_nsis: Option<ComponentArtifact>,
    #[serde(default)]
    pub launcher_macos_dmg: Option<ComponentArtifact>,
}

#[derive(Debug, Clone, Serialize)]
pub struct MirrorLatency {
    pub prefix: String,
    pub label: String,
    pub ok: bool,
    pub latency_ms: Option<u64>,
    pub error: Option<String>,
}

#[derive(Debug, Clone, Serialize)]
pub struct SelfUpdateCheckResult {
    pub manifest: ReleaseManifest,
    pub active_mirror: String,
    pub current_build_id: Option<String>,
    pub current_launcher_version: String,
    pub kernel_update_available: bool,
    pub assets_update_available: bool,
    pub launcher_update_available: bool,
    pub can_rollback: bool,
    pub previous_build_id: Option<String>,
}

#[derive(Debug, Clone, Serialize)]
pub struct SelfUpdateProgressEvent {
    pub stage: String,
    pub message: String,
    pub bytes_downloaded: u64,
    pub bytes_total: u64,
    pub mirror: String,
}

fn emit_self_update(
    app: Option<&AppHandle>,
    stage: &str,
    message: impl Into<String>,
    bytes_downloaded: u64,
    bytes_total: u64,
    mirror: &str,
) {
    if let Some(handle) = app {
        let _ = handle.emit(
            "self-update-progress",
            SelfUpdateProgressEvent {
                stage: stage.to_string(),
                message: message.into(),
                bytes_downloaded,
                bytes_total,
                mirror: mirror.to_string(),
            },
        );
    }
}

fn build_client(timeout_secs: u64) -> Result<Client, String> {
    Client::builder()
        .connect_timeout(Duration::from_secs(10))
        .read_timeout(Duration::from_secs(timeout_secs))
        .user_agent("YGOPro-HTmod-Launcher/0.2")
        .build()
        .map_err(|e| format!("初始化 HTTP 客户端失败: {e}"))
}

fn build_mirror_url(prefix: &str, filename: &str) -> String {
    let origin = format!("{GITHUB_RELEASE_BASE}/{filename}");
    let trimmed = prefix.trim();
    if trimmed.is_empty() {
        origin
    } else if trimmed.ends_with('/') {
        format!("{trimmed}{origin}")
    } else {
        format!("{trimmed}/{origin}")
    }
}

fn candidate_mirrors(custom_prefix: Option<&str>) -> Vec<String> {
    let mut out = Vec::new();
    if let Some(c) = custom_prefix {
        let t = c.trim();
        if !t.is_empty() {
            out.push(t.to_string());
        }
    }
    for m in BUILTIN_MIRROR_PREFIXES {
        let s = (*m).to_string();
        if !out.contains(&s) {
            out.push(s);
        }
    }
    out
}

fn mirror_label(prefix: &str) -> String {
    if prefix.trim().is_empty() {
        "GitHub 直连".to_string()
    } else {
        prefix
            .trim()
            .trim_start_matches("https://")
            .trim_start_matches("http://")
            .trim_end_matches('/')
            .to_string()
    }
}

pub async fn probe_mirrors(custom_prefix: Option<&str>) -> Vec<MirrorLatency> {
    let Ok(client) = build_client(6) else {
        return Vec::new();
    };
    let mirrors = candidate_mirrors(custom_prefix);
    let mut tasks = Vec::new();
    for prefix in mirrors {
        let c = client.clone();
        tasks.push(tokio::spawn(async move {
            let url = build_mirror_url(&prefix, "manifest.json");
            let label = mirror_label(&prefix);
            let start = Instant::now();
            match c.head(&url).send().await {
                Ok(resp) if resp.status().is_success() || resp.status() == StatusCode::NOT_FOUND => {
                    MirrorLatency {
                        prefix,
                        label,
                        ok: true,
                        latency_ms: Some(start.elapsed().as_millis() as u64),
                        error: None,
                    }
                }
                Ok(resp) => MirrorLatency {
                    prefix,
                    label,
                    ok: false,
                    latency_ms: None,
                    error: Some(format!("HTTP {}", resp.status().as_u16())),
                },
                Err(e) => MirrorLatency {
                    prefix,
                    label,
                    ok: false,
                    latency_ms: None,
                    error: Some(e.to_string()),
                },
            }
        }));
    }

    let mut results = Vec::new();
    for t in tasks {
        if let Ok(r) = t.await {
            results.push(r);
        }
    }
    results.sort_by_key(|r| (if r.ok { 0 } else { 1 }, r.latency_ms.unwrap_or(u64::MAX)));
    results
}

fn decode_signature_bytes(raw: &[u8]) -> Result<[u8; 64], String> {
    if raw.len() == 64 {
        let mut arr = [0u8; 64];
        arr.copy_from_slice(raw);
        return Ok(arr);
    }
    if let Ok(text) = std::str::from_utf8(raw) {
        let trimmed = text.trim();
        if trimmed.len() == 128 {
            if let Ok(decoded) = hex::decode(trimmed) {
                if decoded.len() == 64 {
                    let mut arr = [0u8; 64];
                    arr.copy_from_slice(&decoded);
                    return Ok(arr);
                }
            }
        }
        if let Ok(decoded) = base64::engine::general_purpose::STANDARD.decode(trimmed) {
            if decoded.len() == 64 {
                let mut arr = [0u8; 64];
                arr.copy_from_slice(&decoded);
                return Ok(arr);
            }
        }
    }
    Err(format!("Ed25519 签名长度非法（{} 字节）", raw.len()))
}

pub fn verify_manifest_signature(
    pubkey_hex: &str,
    manifest_bytes: &[u8],
    sig_bytes: &[u8],
) -> Result<(), String> {
    let pk_vec = hex::decode(pubkey_hex.trim())
        .map_err(|e| format!("内置公钥 Hex 解码失败: {e}"))?;
    let pk_arr: [u8; 32] = pk_vec
        .try_into()
        .map_err(|_| "内置 Ed25519 公钥长度必须为 32 字节".to_string())?;
    let vk = VerifyingKey::from_bytes(&pk_arr)
        .map_err(|e| format!("内置 Ed25519 公钥无效: {e}"))?;
    let sig_arr = decode_signature_bytes(sig_bytes)?;
    let sig = Signature::from_bytes(&sig_arr);
    vk.verify_strict(manifest_bytes, &sig)
        .map_err(|_| "Ed25519 清单签名校验失败（清单可能被篡改或未由开发者私钥签署）".to_string())
}

fn parse_semver(v: &str) -> (u64, u64, u64) {
    let clean = v.trim().trim_start_matches('v').trim_start_matches('V');
    let mut parts = clean.split('.').map(|s| {
        s.chars()
            .take_while(|c| c.is_ascii_digit())
            .collect::<String>()
            .parse::<u64>()
            .unwrap_or(0)
    });
    (
        parts.next().unwrap_or(0),
        parts.next().unwrap_or(0),
        parts.next().unwrap_or(0),
    )
}

pub fn is_newer_semver(remote: &str, local: &str) -> bool {
    parse_semver(remote) > parse_semver(local)
}

fn platform_core_artifact(manifest: &ReleaseManifest) -> Option<&ComponentArtifact> {
    #[cfg(windows)]
    {
        manifest.core_windows_x64.as_ref()
    }
    #[cfg(target_os = "macos")]
    {
        manifest.core_macos_universal.as_ref()
    }
    #[cfg(not(any(windows, target_os = "macos")))]
    {
        None
    }
}

fn platform_launcher_artifact(manifest: &ReleaseManifest) -> Option<&ComponentArtifact> {
    #[cfg(windows)]
    {
        manifest.launcher_windows_nsis.as_ref()
    }
    #[cfg(target_os = "macos")]
    {
        manifest.launcher_macos_dmg.as_ref()
    }
    #[cfg(not(any(windows, target_os = "macos")))]
    {
        None
    }
}

fn kernel_rel_for_platform() -> &'static str {
    #[cfg(windows)]
    {
        "kernel/ygopro.exe"
    }
    #[cfg(not(windows))]
    {
        "kernel/ygopro"
    }
}

async fn fetch_verified_manifest(
    client: &Client,
    custom_prefix: Option<&str>,
) -> Result<(ReleaseManifest, String), String> {
    let mirrors = candidate_mirrors(custom_prefix);
    let mut last_err = String::new();

    for prefix in mirrors {
        let label = mirror_label(&prefix);
        let manifest_url = build_mirror_url(&prefix, "manifest.json");
        let sig_url = build_mirror_url(&prefix, "manifest.json.sig");

        let manifest_resp = match client.get(&manifest_url).send().await {
            Ok(r) if r.status().is_success() => r,
            Ok(r) => {
                last_err = format!("{label} manifest.json 返回 HTTP {}", r.status().as_u16());
                continue;
            }
            Err(e) => {
                last_err = format!("{label} manifest.json 连接失败: {e}");
                continue;
            }
        };
        let manifest_bytes = match manifest_resp.bytes().await {
            Ok(b) => b.to_vec(),
            Err(e) => {
                last_err = format!("{label} 读取 manifest.json 失败: {e}");
                continue;
            }
        };

        let sig_resp = match client.get(&sig_url).send().await {
            Ok(r) if r.status().is_success() => r,
            Ok(r) => {
                last_err = format!("{label} manifest.json.sig 返回 HTTP {}", r.status().as_u16());
                continue;
            }
            Err(e) => {
                last_err = format!("{label} manifest.json.sig 连接失败: {e}");
                continue;
            }
        };
        let sig_bytes = match sig_resp.bytes().await {
            Ok(b) => b.to_vec(),
            Err(e) => {
                last_err = format!("{label} 读取 manifest.json.sig 失败: {e}");
                continue;
            }
        };

        verify_manifest_signature(EMBEDDED_ED25519_PUBKEY_HEX, &manifest_bytes, &sig_bytes)?;
        let manifest: ReleaseManifest = serde_json::from_slice(&manifest_bytes)
            .map_err(|e| format!("解析已验签的 manifest.json 失败: {e}"))?;
        return Ok((manifest, prefix));
    }

    Err(format!("未能获取有效的签名更新清单（{last_err}）"))
}

pub async fn check_htmod_updates(
    versions_dir: &Path,
    custom_prefix: Option<&str>,
) -> Result<SelfUpdateCheckResult, String> {
    let client = build_client(15)?;
    let (manifest, active_mirror) = fetch_verified_manifest(&client, custom_prefix).await?;
    let current = load_current_kernel(versions_dir);
    let current_launcher = env!("CARGO_PKG_VERSION").to_string();

    let kernel_update_available = match (platform_core_artifact(&manifest), &current) {
        (Some(art), Some(cur)) => {
            cur.build_id != manifest.build_id
                && cur.core_sha256.as_deref() != Some(art.sha256.as_str())
        }
        (Some(_), None) => true,
        (None, _) => false,
    };
    let assets_update_available = match (manifest.assets.as_ref(), &current) {
        (Some(art), Some(cur)) => {
            cur.build_id != manifest.build_id
                && cur.assets_sha256.as_deref() != Some(art.sha256.as_str())
        }
        (Some(_), None) => true,
        (None, _) => false,
    };
    let launcher_update_available = manifest
        .launcher_version
        .as_deref()
        .map(|rv| is_newer_semver(rv, &current_launcher))
        .unwrap_or(false)
        && platform_launcher_artifact(&manifest).is_some();

    let prev_id = current.as_ref().and_then(|c| c.previous_build_id.clone());
    let can_rollback = prev_id
        .as_ref()
        .map(|id| versions_dir.join(id).is_dir())
        .unwrap_or(false);

    Ok(SelfUpdateCheckResult {
        manifest,
        active_mirror,
        current_build_id: current.map(|c| c.build_id),
        current_launcher_version: current_launcher,
        kernel_update_available,
        assets_update_available,
        launcher_update_available,
        can_rollback,
        previous_build_id: prev_id,
    })
}

fn sha256_file(path: &Path) -> Result<String, String> {
    let mut file = File::open(path).map_err(|e| format!("打开文件失败: {e}"))?;
    let mut hasher = Sha256::new();
    let mut buf = [0u8; 64 * 1024];
    loop {
        let n = file.read(&mut buf).map_err(|e| format!("读取文件失败: {e}"))?;
        if n == 0 {
            break;
        }
        hasher.update(&buf[..n]);
    }
    Ok(hex::encode(hasher.finalize()))
}

async fn download_artifact_verified(
    client: &Client,
    art: &ComponentArtifact,
    dest_dir: &Path,
    custom_prefix: Option<&str>,
    app: Option<&AppHandle>,
) -> Result<PathBuf, String> {
    fs::create_dir_all(dest_dir).map_err(|e| format!("创建缓存目录失败: {e}"))?;
    let target = dest_dir.join(&art.file);
    let part = dest_dir.join(format!("{}.part", art.file));

    if target.is_file() {
        let tp = target.clone();
        if let Ok(Ok(h)) = tokio::task::spawn_blocking(move || sha256_file(&tp)).await {
            if h.eq_ignore_ascii_case(&art.sha256) {
                return Ok(target);
            }
        }
        let _ = fs::remove_file(&target);
    }

    let mirrors = candidate_mirrors(custom_prefix);
    let mut last_err = String::new();
    for prefix in mirrors {
        let url = build_mirror_url(&prefix, &art.file);
        let label = mirror_label(&prefix);
        let resp = match client.get(&url).send().await {
            Ok(r) if r.status().is_success() => r,
            Ok(r) => {
                last_err = format!("{label} 返回 HTTP {}", r.status().as_u16());
                continue;
            }
            Err(e) => {
                last_err = format!("{label} 连接失败: {e}");
                continue;
            }
        };

        let mut out = match File::create(&part) {
            Ok(f) => f,
            Err(e) => {
                last_err = format!("创建临时文件失败: {e}");
                continue;
            }
        };
        let mut downloaded = 0u64;
        let mut stream = resp.bytes_stream();
        let mut last_emit = Instant::now();
        let mut ok = true;

        while let Some(item) = stream.next().await {
            match item {
                Ok(chunk) => {
                    if let Err(e) = out.write_all(&chunk) {
                        last_err = format!("写入失败: {e}");
                        ok = false;
                        break;
                    }
                    downloaded = downloaded.saturating_add(chunk.len() as u64);
                    if last_emit.elapsed() >= Duration::from_millis(120) {
                        emit_self_update(
                            app,
                            "downloading",
                            format!("正在下载 {}…", art.file),
                            downloaded,
                            art.size,
                            &label,
                        );
                        last_emit = Instant::now();
                    }
                }
                Err(e) => {
                    last_err = format!("{label} 下载中断: {e}");
                    ok = false;
                    break;
                }
            }
        }
        let _ = out.flush();
        drop(out);
        if !ok {
            continue;
        }

        emit_self_update(app, "verifying", format!("正在校验 {} SHA-256…", art.file), art.size, art.size, &label);
        let pp = part.clone();
        let actual = tokio::task::spawn_blocking(move || sha256_file(&pp))
            .await
            .map_err(|e| format!("校验线程异常: {e}"))??;
        if !actual.eq_ignore_ascii_case(&art.sha256) {
            let _ = fs::remove_file(&part);
            last_err = format!("{label} 校验不匹配（期望 {}，实际 {actual}）", art.sha256);
            continue;
        }

        #[cfg(windows)]
        {
            if target.exists() {
                let _ = fs::remove_file(&target);
            }
        }
        fs::rename(&part, &target).map_err(|e| format!("提交下载包失败: {e}"))?;
        return Ok(target);
    }

    Err(format!("下载 {} 失败: {last_err}", art.file))
}

pub fn extract_zip_safe(zip_path: &Path, dest_dir: &Path) -> Result<usize, String> {
    let file = File::open(zip_path).map_err(|e| format!("打开 zip 失败: {e}"))?;
    let mut archive = ZipArchive::new(file).map_err(|e| format!("解析 zip 失败: {e}"))?;
    let mut count = 0usize;

    for i in 0..archive.len() {
        let mut entry = archive.by_index(i).map_err(|e| format!("读取 zip 条目失败: {e}"))?;
        let raw_name = entry.name().replace('\\', "/");
        if raw_name.contains('\0') || raw_name.contains(':') || raw_name.starts_with('/') {
            return Err(format!("安全拦截：压缩包包含非法路径 {raw_name}"));
        }
        let path = Path::new(&raw_name);
        for comp in path.components() {
            if !matches!(comp, Component::Normal(_)) {
                return Err(format!("安全拦截：压缩包包含路径穿越 {raw_name}"));
            }
        }
        let out_path = dest_dir.join(path);
        if entry.is_dir() {
            fs::create_dir_all(&out_path).map_err(|e| format!("创建目录失败: {e}"))?;
            continue;
        }
        if let Some(parent) = out_path.parent() {
            fs::create_dir_all(parent).map_err(|e| format!("创建父目录失败: {e}"))?;
        }
        let mut out = File::create(&out_path).map_err(|e| format!("创建解压文件失败: {e}"))?;
        std::io::copy(&mut entry, &mut out).map_err(|e| format!("写入解压文件失败: {e}"))?;
        count += 1;
    }
    Ok(count)
}

fn copy_dir_all(src: &Path, dst: &Path) -> Result<(), String> {
    for entry in walkdir::WalkDir::new(src).into_iter() {
        let entry = entry.map_err(|e| format!("遍历目录失败: {e}"))?;
        let rel = entry.path().strip_prefix(src).map_err(|e| format!("相对路径失败: {e}"))?;
        let target = dst.join(rel);
        if entry.file_type().is_dir() {
            fs::create_dir_all(&target).map_err(|e| format!("创建目录失败: {e}"))?;
        } else if entry.file_type().is_file() {
            if let Some(parent) = target.parent() {
                fs::create_dir_all(parent).map_err(|e| format!("创建父目录失败: {e}"))?;
            }
            fs::copy(entry.path(), &target).map_err(|e| format!("复制文件失败: {e}"))?;
        }
    }
    Ok(())
}

#[cfg(unix)]
fn set_exec(path: &Path) -> Result<(), String> {
    use std::os::unix::fs::PermissionsExt;
    let mut perms = fs::metadata(path).map_err(|e| e.to_string())?.permissions();
    perms.set_mode(0o755);
    fs::set_permissions(path, perms).map_err(|e| e.to_string())
}

#[cfg(not(unix))]
fn set_exec(_path: &Path) -> Result<(), String> {
    Ok(())
}

fn gc_old_versions(versions_dir: &Path, current_id: &str, previous_id: Option<&str>, logger: &AppLogger) {
    let mut keep = HashSet::new();
    keep.insert(current_id);
    if let Some(prev) = previous_id {
        keep.insert(prev);
    }
    let Ok(rd) = fs::read_dir(versions_dir) else {
        return;
    };
    for entry in rd.flatten() {
        let name = entry.file_name().to_string_lossy().to_string();
        if name == "installers" || name == "cache" || keep.contains(name.as_str()) {
            continue;
        }
        let path = entry.path();
        if path.is_dir() {
            if let Err(e) = fs::remove_dir_all(&path) {
                logger.warn(format!("清理旧内核版本失败 {name}: {e}"));
            }
        }
    }
}

pub async fn apply_kernel_update(
    versions_dir: &Path,
    custom_prefix: Option<&str>,
    app: Option<&AppHandle>,
    logger: &AppLogger,
) -> Result<CurrentKernelPointer, String> {
    let client = build_client(60)?;
    emit_self_update(app, "manifest", "正在拉取并校验 Ed25519 更新清单…", 0, 0, "");
    let (manifest, _mirror) = fetch_verified_manifest(&client, custom_prefix).await?;
    let current = load_current_kernel(versions_dir);

    let cache_dir = versions_dir.join("cache");
    let staging_dir = versions_dir.join(format!("{}.staging", manifest.build_id));
    let final_dir = versions_dir.join(&manifest.build_id);
    let _ = fs::remove_dir_all(&staging_dir);
    fs::create_dir_all(&staging_dir).map_err(|e| format!("创建内核暂存目录失败: {e}"))?;

    let kernel_rel = kernel_rel_for_platform().to_string();
    let mut new_core_sha = current.as_ref().and_then(|c| c.core_sha256.clone());
    let mut new_assets_sha = current.as_ref().and_then(|c| c.assets_sha256.clone());

    // Core component
    if let Some(core_art) = platform_core_artifact(&manifest) {
        let reuse = current
            .as_ref()
            .filter(|c| c.core_sha256.as_deref() == Some(core_art.sha256.as_str()));
        if let Some(cur) = reuse {
            let src = versions_dir.join(&cur.build_id).join(&cur.kernel_rel);
            let dst = staging_dir.join(&kernel_rel);
            if let Some(parent) = dst.parent() {
                fs::create_dir_all(parent).map_err(|e| e.to_string())?;
            }
            fs::copy(&src, &dst).map_err(|e| format!("复用本地内核失败: {e}"))?;
        } else {
            let zip_path = download_artifact_verified(&client, core_art, &cache_dir, custom_prefix, app).await?;
            let sd = staging_dir.clone();
            tokio::task::spawn_blocking(move || extract_zip_safe(&zip_path, &sd))
                .await
                .map_err(|e| format!("解压线程异常: {e}"))??;
            new_core_sha = Some(core_art.sha256.clone());
        }
    } else if let Some(cur) = &current {
        let src = versions_dir.join(&cur.build_id).join(&cur.kernel_rel);
        let dst = staging_dir.join(&kernel_rel);
        if let Some(parent) = dst.parent() {
            fs::create_dir_all(parent).map_err(|e| e.to_string())?;
        }
        fs::copy(&src, &dst).map_err(|e| format!("复制当前内核失败: {e}"))?;
    } else {
        return Err("更新清单缺少当前平台的内核组件。".to_string());
    }

    let staged_exe = staging_dir.join(&kernel_rel);
    set_exec(&staged_exe)?;

    // Assets component
    if let Some(assets_art) = manifest.assets.as_ref() {
        let reuse = current
            .as_ref()
            .filter(|c| c.assets_sha256.as_deref() == Some(assets_art.sha256.as_str()));
        if let Some(cur) = reuse {
            let src_assets = versions_dir.join(&cur.build_id).join("assets");
            if src_assets.is_dir() {
                copy_dir_all(&src_assets, &staging_dir.join("assets"))?;
            }
        } else {
            let zip_path = download_artifact_verified(&client, assets_art, &cache_dir, custom_prefix, app).await?;
            let sd = staging_dir.clone();
            tokio::task::spawn_blocking(move || extract_zip_safe(&zip_path, &sd))
                .await
                .map_err(|e| format!("解压线程异常: {e}"))??;
            new_assets_sha = Some(assets_art.sha256.clone());
        }
    } else if let Some(cur) = &current {
        let src_assets = versions_dir.join(&cur.build_id).join("assets");
        if src_assets.is_dir() {
            copy_dir_all(&src_assets, &staging_dir.join("assets"))?;
        }
    }

    emit_self_update(app, "probing", "正在执行 --version-json 隔离自检…", 0, 0, "");
    let meta = probe_kernel(&staged_exe)?;

    if final_dir.exists() {
        let _ = fs::remove_dir_all(&final_dir);
    }
    fs::rename(&staging_dir, &final_dir).map_err(|e| format!("提交新版本目录失败: {e}"))?;

    let prev_id = current
        .as_ref()
        .map(|c| c.build_id.clone())
        .filter(|id| id != &manifest.build_id);
    let pointer = CurrentKernelPointer {
        build_id: manifest.build_id.clone(),
        htmod_version: manifest.htmod_version.clone(),
        kernel_rel,
        assets_rel: "assets".to_string(),
        installed_at: Local::now().to_rfc3339(),
        meta,
        core_sha256: new_core_sha,
        assets_sha256: new_assets_sha,
        previous_build_id: prev_id.clone(),
    };
    write_atomic_json(&current_json_path(versions_dir), &pointer)?;
    gc_old_versions(versions_dir, &pointer.build_id, prev_id.as_deref(), logger);

    logger.info(format!(
        "HTmod 本体热更完成并自检通过: {} (v{})",
        pointer.build_id, pointer.htmod_version
    ));
    emit_self_update(app, "done", format!("已切换至 HTmod v{}", pointer.htmod_version), 0, 0, "");
    Ok(pointer)
}

pub fn rollback_kernel(versions_dir: &Path, logger: &AppLogger) -> Result<CurrentKernelPointer, String> {
    let current = load_current_kernel(versions_dir)
        .ok_or_else(|| "当前没有已激活的内核版本。".to_string())?;
    let prev_id = current
        .previous_build_id
        .clone()
        .ok_or_else(|| "没有可回滚的上一可用内核版本。".to_string())?;
    let prev_exe = versions_dir.join(&prev_id).join(&current.kernel_rel);
    let meta = probe_kernel(&prev_exe)?;

    let rolled = CurrentKernelPointer {
        build_id: prev_id.clone(),
        htmod_version: meta.htmod_version.clone(),
        kernel_rel: current.kernel_rel.clone(),
        assets_rel: current.assets_rel.clone(),
        installed_at: Local::now().to_rfc3339(),
        meta,
        core_sha256: None,
        assets_sha256: None,
        previous_build_id: Some(current.build_id.clone()),
    };
    write_atomic_json(&current_json_path(versions_dir), &rolled)?;
    logger.info(format!("已回滚内核至上一版本: {prev_id}"));
    Ok(rolled)
}

pub async fn download_launcher_installer(
    versions_dir: &Path,
    custom_prefix: Option<&str>,
    app: Option<&AppHandle>,
) -> Result<PathBuf, String> {
    let client = build_client(90)?;
    let (manifest, _) = fetch_verified_manifest(&client, custom_prefix).await?;
    let art = platform_launcher_artifact(&manifest)
        .ok_or_else(|| "更新清单不包含当前平台的启动器安装包。".to_string())?;
    let dest = versions_dir.join("installers");
    let path = download_artifact_verified(&client, art, &dest, custom_prefix, app).await?;
    emit_self_update(app, "done", "安装包校验通过，正在准备升级…", art.size, art.size, "");
    Ok(path)
}

#[cfg(windows)]
pub fn spawn_windows_silent_installer(
    setup_path: &Path,
    exe_path: &Path,
    parent_pid: u32,
    app: Option<&AppHandle>,
) -> Result<(), String> {
    use std::os::windows::process::CommandExt;
    use std::process::{Command, Stdio};

    const CREATE_NO_WINDOW: u32 = 0x08000000;
    const CREATE_NEW_PROCESS_GROUP: u32 = 0x00000200;

    let script = r#"
$pidToWait = [int]$env:HTMOD_PARENT_PID
$setup = $env:HTMOD_SETUP_PATH
$exe = $env:HTMOD_EXE_PATH
try { Wait-Process -Id $pidToWait -Timeout 15 -ErrorAction SilentlyContinue } catch {}
Start-Sleep -Milliseconds 400
$p = Start-Process -FilePath $setup -ArgumentList '/S' -Wait -PassThru
if ($p -and $p.ExitCode -eq 0) {
    if (Test-Path -LiteralPath $exe) {
        Start-Process -FilePath $exe
    } else {
        $fallback = Join-Path $env:LOCALAPPDATA 'YGOPro-HTmod\ygopro-htmod-launcher.exe'
        if (Test-Path -LiteralPath $fallback) {
            Start-Process -FilePath $fallback
        }
    }
} else {
    Start-Process -FilePath $setup
}
"#;

    Command::new("powershell.exe")
        .args(["-NoProfile", "-WindowStyle", "Hidden", "-Command", script])
        .env("HTMOD_PARENT_PID", parent_pid.to_string())
        .env("HTMOD_SETUP_PATH", setup_path)
        .env("HTMOD_EXE_PATH", exe_path)
        .stdin(Stdio::null())
        .stdout(Stdio::null())
        .stderr(Stdio::null())
        .creation_flags(CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP)
        .spawn()
        .map_err(|e| format!("拉起 Windows 静默更新助手失败: {e}"))?;

    emit_self_update(
        app,
        "restarting",
        "校验通过，正在静默升级并自动重启启动器…",
        1,
        1,
        "",
    );
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn ed25519_verify_valid_and_reject_tampered() {
        let msg = b"htmod-ed25519-test-vector";
        // Real signature produced by OpenSSL using the developer's private key outside this repo.
        let sig_hex = "318299642a7ae739a0815fccae7013fe9f787e7c4e7be34b09bfe5cd0a270abac94f5566b299ad77b63458668b95fe117fb6782ef6e3c8b574040f22b4741901";
        assert!(verify_manifest_signature(EMBEDDED_ED25519_PUBKEY_HEX, msg, sig_hex.as_bytes()).is_ok());

        let tampered = b"htmod-ed25519-test-vectoX";
        assert!(verify_manifest_signature(EMBEDDED_ED25519_PUBKEY_HEX, tampered, sig_hex.as_bytes()).is_err());

        let raw_sig = hex::decode(sig_hex).unwrap();
        assert!(verify_manifest_signature(EMBEDDED_ED25519_PUBKEY_HEX, msg, &raw_sig).is_ok());

        let b64_sig = base64::engine::general_purpose::STANDARD.encode(&raw_sig);
        assert!(verify_manifest_signature(EMBEDDED_ED25519_PUBKEY_HEX, msg, b64_sig.as_bytes()).is_ok());
    }

    #[test]
    fn semver_comparison_works() {
        assert!(is_newer_semver("0.2.0", "0.1.0"));
        assert!(is_newer_semver("v1.0.0", "0.9.9"));
        assert!(!is_newer_semver("0.1.0", "0.1.0"));
        assert!(!is_newer_semver("0.0.9", "0.1.0"));
    }

    #[test]
    fn safe_zip_rejects_traversal() {
        let base = std::env::temp_dir().join(format!("htmod_safezip_test_{}", std::process::id()));
        let _ = fs::remove_dir_all(&base);
        fs::create_dir_all(&base).unwrap();
        let bad_zip = base.join("bad.zip");
        {
            let f = File::create(&bad_zip).unwrap();
            let mut zw = zip::ZipWriter::new(f);
            zw.start_file("../evil.exe", zip::write::SimpleFileOptions::default()).unwrap();
            zw.write_all(b"boom").unwrap();
            zw.finish().unwrap();
        }
        assert!(extract_zip_safe(&bad_zip, &base.join("out")).is_err());
        let _ = fs::remove_dir_all(&base);
    }
}
