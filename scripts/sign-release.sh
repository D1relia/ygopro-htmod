#!/usr/bin/env bash
set -euo pipefail

KEY_DIR="$HOME/.htmod-release"
PRIV_KEY="$KEY_DIR/ed25519_private.pem"
PUB_KEY="$KEY_DIR/ed25519_public.pem"

show_pubkey_hex() {
  local hex
  hex="$(openssl pkey -in "$PRIV_KEY" -pubout -outform DER | tail -c 32 | od -An -tx1 | tr -d ' \n')"
  echo "Ed25519 Public Key (32-byte hex): $hex"
}

sign_file() {
  local target="$1"
  local sig="${target}.sig"
  openssl pkeyutl -sign -inkey "$PRIV_KEY" -rawin -in "$target" -out "$sig"
  openssl pkeyutl -verify -pubin -inkey "$PUB_KEY" -rawin -in "$target" -sigfile "$sig"
  echo "Signed and verified: $sig"
}

case "${1:-}" in
  --init-key)
    mkdir -p "$KEY_DIR"
    chmod 700 "$KEY_DIR"
    if [ ! -f "$PRIV_KEY" ]; then
      openssl genpkey -algorithm ED25519 -out "$PRIV_KEY"
      chmod 600 "$PRIV_KEY"
      echo "Generated private key at: $PRIV_KEY (KEEP SECRET, NEVER COMMIT!)"
    else
      echo "Using existing private key at: $PRIV_KEY"
    fi
    openssl pkey -in "$PRIV_KEY" -pubout -out "$PUB_KEY"
    show_pubkey_hex
    ;;
  --manifest)
    [ -n "${2:-}" ] || { echo "Missing manifest path" >&2; exit 1; }
    [ -f "$PRIV_KEY" ] || { echo "Private key missing at $PRIV_KEY. Run --init-key first." >&2; exit 1; }
    [ -f "$PUB_KEY" ] || openssl pkey -in "$PRIV_KEY" -pubout -out "$PUB_KEY"
    sign_file "$2"
    ;;
  --release)
    [ -n "${2:-}" ] || { echo "Missing release tag" >&2; exit 1; }
    [ -f "$PRIV_KEY" ] || { echo "Private key missing at $PRIV_KEY. Run --init-key first." >&2; exit 1; }
    [ -f "$PUB_KEY" ] || openssl pkey -in "$PRIV_KEY" -pubout -out "$PUB_KEY"
    TMP_DIR="$(mktemp -d)"
    trap 'rm -rf "$TMP_DIR"' EXIT
    gh release download "$2" -p "manifest.json" -D "$TMP_DIR" --clobber
    sign_file "$TMP_DIR/manifest.json"
    gh release upload "$2" "$TMP_DIR/manifest.json.sig" --clobber
    echo "Uploaded manifest.json.sig to release $2 successfully."
    ;;
  *)
    echo "Usage:"
    echo "  ./scripts/sign-release.sh --init-key"
    echo "  ./scripts/sign-release.sh --manifest path/to/manifest.json"
    echo "  ./scripts/sign-release.sh --release standalone-v1.24"
    exit 1
    ;;
esac
