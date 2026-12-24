param(
    [switch]$InitKey,
    [string]$ManifestPath,
    [string]$ReleaseTag
)

$ErrorActionPreference = "Stop"

function Resolve-OpenSSL {
    $cmd = Get-Command openssl -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    $gitPaths = @(
        "C:\Program Files\Git\usr\bin\openssl.exe",
        "C:\Program Files\Git\mingw64\bin\openssl.exe"
    )
    foreach ($p in $gitPaths) {
        if (Test-Path $p) { return $p }
    }
    throw "OpenSSL not found. Install Git for Windows or add openssl to PATH."
}

$openssl = Resolve-OpenSSL
$keyDir = Join-Path $env:USERPROFILE ".htmod-release"
$privKey = Join-Path $keyDir "ed25519_private.pem"
$pubKey = Join-Path $keyDir "ed25519_public.pem"

function Show-PublicKeyHex {
    $tmpDer = Join-Path $env:TEMP ("htmod_pub_{0}.der" -f $PID)
    try {
        & $openssl pkey -in $privKey -pubout -outform DER -out $tmpDer
        if ($LASTEXITCODE -ne 0) { throw "Failed to export DER public key." }
        $bytes = [System.IO.File]::ReadAllBytes($tmpDer)
        $raw = $bytes[($bytes.Length - 32)..($bytes.Length - 1)]
        $hex = ($raw | ForEach-Object { $_.ToString("x2") }) -join ""
        Write-Host "Ed25519 Public Key (32-byte hex): $hex"
    } finally {
        if (Test-Path $tmpDer) { Remove-Item -Force $tmpDer }
    }
}

if ($InitKey) {
    New-Item -ItemType Directory -Force -Path $keyDir | Out-Null
    if (-not (Test-Path $privKey)) {
        & $openssl genpkey -algorithm ED25519 -out $privKey
        if ($LASTEXITCODE -ne 0) { throw "Failed to generate Ed25519 private key." }
        Write-Host "Generated private key at: $privKey (KEEP SECRET, NEVER COMMIT!)"
    } else {
        Write-Host "Using existing private key at: $privKey"
    }
    & $openssl pkey -in $privKey -pubout -out $pubKey
    if ($LASTEXITCODE -ne 0) { throw "Failed to export Ed25519 public key." }
    Show-PublicKeyHex
    exit 0
}

if (-not (Test-Path $privKey)) {
    throw "Private key not found at $privKey. Run with -InitKey first."
}
if (-not (Test-Path $pubKey)) {
    & $openssl pkey -in $privKey -pubout -out $pubKey
}

function Sign-File([string]$PathToSign) {
    $full = (Resolve-Path $PathToSign).Path
    $sigPath = "$full.sig"
    & $openssl pkeyutl -sign -inkey $privKey -rawin -in $full -out $sigPath | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "Signing failed for $full" }
    & $openssl pkeyutl -verify -pubin -inkey $pubKey -rawin -in $full -sigfile $sigPath | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "Signature self-verification failed for $sigPath" }
    Write-Host "Signed and verified: $sigPath"
    return $sigPath
}

if ($ManifestPath) {
    Sign-File $ManifestPath | Out-Null
    exit 0
}

if ($ReleaseTag) {
    $tmpDir = Join-Path $env:TEMP ("htmod_sign_{0}" -f $PID)
    New-Item -ItemType Directory -Force -Path $tmpDir | Out-Null
    try {
        gh release download $ReleaseTag -p "manifest.json" -D $tmpDir --clobber
        if ($LASTEXITCODE -ne 0) { throw "Failed to download manifest.json from release $ReleaseTag" }
        $sig = Sign-File (Join-Path $tmpDir "manifest.json")
        gh release upload $ReleaseTag $sig --clobber
        if ($LASTEXITCODE -ne 0) { throw "Failed to upload manifest.json.sig to release $ReleaseTag" }
        Write-Host "Uploaded manifest.json.sig to release $ReleaseTag successfully."
    } finally {
        if (Test-Path $tmpDir) { Remove-Item -Recurse -Force $tmpDir }
    }
    exit 0
}

Write-Host "Usage:"
Write-Host "  .\scripts\sign-release.ps1 -InitKey"
Write-Host "  .\scripts\sign-release.ps1 -ManifestPath path\to\manifest.json"
Write-Host "  .\scripts\sign-release.ps1 -ReleaseTag standalone-v1.24"
