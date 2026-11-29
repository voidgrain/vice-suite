#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
RELEASES_DIR="$ROOT_DIR/releases"
BUILD_DIR="$ROOT_DIR/build"
PS5_IP="${PS5_IP:-}"
PS5_FTP_PORT="${PS5_FTP_PORT:-1337}"
PS5_PAYLOAD_DIR="/data/etaHEN/payloads"

cmd="${1:-}"
shift || true

read_version() {
    tr -d ' \t\r\n' < "$ROOT_DIR/VERSION"
}

git_sha() {
    git -C "$ROOT_DIR" rev-parse --short HEAD 2>/dev/null || echo "dev"
}

git_dirty() {
    if ! git -C "$ROOT_DIR" rev-parse --is-inside-work-tree >/dev/null 2>&1; then
        echo ""
        return
    fi
    if git -C "$ROOT_DIR" diff --quiet 2>/dev/null && git -C "$ROOT_DIR" diff --cached --quiet 2>/dev/null; then
        echo ""
    else
        echo "-dirty"
    fi
}

cmd_archive() {
    local force=0
    if [[ "${1:-}" == "--force" ]]; then
        force=1
    fi

    for f in vice_suite.elf ViceSuiteLoader.elf ViceSuiteAutoLoader.elf; do
        if [[ ! -f "$BUILD_DIR/$f" ]]; then
            echo "ERROR: missing $BUILD_DIR/$f - run 'make' first." >&2
            exit 1
        fi
    done

    local ver sha dirty rel_id dest
    ver="$(read_version)"
    sha="$(git_sha)"
    dirty="$(git_dirty)"
    rel_id="v${ver}-${sha}${dirty}"
    dest="$RELEASES_DIR/$rel_id"

    if [[ -d "$dest" && "$force" -ne 1 ]]; then
        echo "Release already archived at $dest (pass --force to overwrite)."
        exit 0
    fi

    mkdir -p "$dest"
    cp "$BUILD_DIR/vice_suite.elf" "$dest/"
    cp "$BUILD_DIR/ViceSuiteLoader.elf" "$dest/"
    cp "$BUILD_DIR/ViceSuiteAutoLoader.elf" "$dest/"

    local subj
    subj="$(git -C "$ROOT_DIR" log -1 --format=%s 2>/dev/null || echo "initial build")"
    {
        echo "version=${ver}"
        echo "release_id=${rel_id}"
        echo "commit=${sha}${dirty}"
        echo "archived_at=$(date -u +%Y-%m-%dT%H:%M:%SZ)"
        echo "subject=${subj}"
        echo "--- sha256 ---"
        (cd "$dest" && shasum -a 256 vice_suite.elf ViceSuiteLoader.elf ViceSuiteAutoLoader.elf)
    } > "$dest/manifest.txt"

    if [[ -L "$RELEASES_DIR/latest" ]]; then
        local cur_latest
        cur_latest="$(readlink "$RELEASES_DIR/latest")"
        if [[ "$cur_latest" != "$rel_id" ]]; then
            ln -sfn "$cur_latest" "$RELEASES_DIR/previous"
        fi
    fi
    ln -sfn "$rel_id" "$RELEASES_DIR/latest"

    echo "Archived release: $rel_id"
    cat "$dest/manifest.txt"
}

cmd_list() {
    if [[ ! -d "$RELEASES_DIR" ]]; then
        echo "No archived releases yet."
        exit 0
    fi
    local latest_id="" prev_id=""
    [[ -L "$RELEASES_DIR/latest" ]] && latest_id="$(readlink "$RELEASES_DIR/latest")"
    [[ -L "$RELEASES_DIR/previous" ]] && prev_id="$(readlink "$RELEASES_DIR/previous")"

    printf "%-24s %-22s %-10s %s\n" "RELEASE" "ARCHIVED (UTC)" "TAG" "SUBJECT"
    printf "%-24s %-22s %-10s %s\n" "-------" "--------------" "---" "-------"
    for d in "$RELEASES_DIR"/v*; do
        [[ -d "$d" ]] || continue
        local id tag="" ts="?" subj=""
        id="$(basename "$d")"
        [[ "$id" == "$latest_id" ]] && tag="latest"
        [[ "$id" == "$prev_id" ]] && tag="previous"
        if [[ -f "$d/manifest.txt" ]]; then
            ts="$(grep '^archived_at=' "$d/manifest.txt" | head -n1 | cut -d= -f2-)"
            subj="$(grep '^subject=' "$d/manifest.txt" | head -n1 | cut -d= -f2-)"
        fi
        printf "%-24s %-22s %-10s %s\n" "$id" "$ts" "$tag" "$subj"
    done
}

resolve_release_dir() {
    local target="${1:-latest}"
    if [[ "$target" == "build" ]]; then
        echo "$BUILD_DIR"
        return 0
    fi
    if [[ -L "$RELEASES_DIR/$target" ]]; then
        echo "$RELEASES_DIR/$(readlink "$RELEASES_DIR/$target")"
        return 0
    fi
    if [[ -d "$RELEASES_DIR/$target" ]]; then
        echo "$RELEASES_DIR/$target"
        return 0
    fi
    echo "ERROR: release '$target' not found in $RELEASES_DIR" >&2
    exit 1
}

cmd_deploy() {
    if [[ -z "$PS5_IP" ]]; then
        echo "ERROR: set PS5_IP before deploying, e.g. PS5_IP=192.168.1.x make deploy" >&2
        exit 1
    fi

    local target="${1:-latest}"
    local src_dir rel_name
    src_dir="$(resolve_release_dir "$target")"
    rel_name="$(basename "$src_dir")"

    for f in ViceSuiteLoader.elf ViceSuiteAutoLoader.elf; do
        if [[ ! -f "$src_dir/$f" ]]; then
            echo "ERROR: $src_dir/$f not found" >&2
            exit 1
        fi
    done

    local base_url="ftp://${PS5_IP}:${PS5_FTP_PORT}${PS5_PAYLOAD_DIR}"
    echo "Deploying ${rel_name} -> ${PS5_IP}:${PS5_FTP_PORT} ..."

    curl -sS --max-time 15 -T "$src_dir/ViceSuiteLoader.elf" "${base_url}/ViceSuiteLoader.elf"
    curl -sS --max-time 15 -T "$src_dir/ViceSuiteAutoLoader.elf" "${base_url}/ViceSuiteAutoLoader.elf"

    if [[ "$rel_name" != "build" ]]; then
        curl -sS --max-time 15 --ftp-create-dirs -T "$src_dir/ViceSuiteLoader.elf" "${base_url}/archive/${rel_name}/ViceSuiteLoader.elf"
        curl -sS --max-time 15 --ftp-create-dirs -T "$src_dir/ViceSuiteAutoLoader.elf" "${base_url}/archive/${rel_name}/ViceSuiteAutoLoader.elf"
        if [[ -f "$src_dir/manifest.txt" ]]; then
            curl -sS --max-time 15 --ftp-create-dirs -T "$src_dir/manifest.txt" "${base_url}/archive/${rel_name}/manifest.txt"
        fi
    fi

    echo "Deployed ${rel_name} cleanly (active + PS5 archive/${rel_name})."
}

case "$cmd" in
    archive)  cmd_archive "$@" ;;
    list)     cmd_list ;;
    deploy)   cmd_deploy "${1:-latest}" ;;
    rollback) cmd_deploy "previous" ;;
    *)
        echo "Usage: $0 {archive [--force]|list|deploy [latest|previous|build|<release-id>]|rollback}" >&2
        exit 1
        ;;
esac
