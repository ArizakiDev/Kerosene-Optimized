#!/usr/bin/env bash
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

echo "1) Syntax check..."
bash -n "$REPO_ROOT/release/install.sh"

# Build mock larp release package
PKG_LARP="$TMP/pkg_larp"
mkdir -p "$PKG_LARP/mods/Kerosene" "$PKG_LARP/bin"
cp "$REPO_ROOT/release/install.sh" "$PKG_LARP/install.sh"
printf 'NEW_ASI_Kerosene' > "$PKG_LARP/mods/Kerosene.asi"
printf 'NEW_VICEHOOK' > "$PKG_LARP/mods/ViceHook.dll"
printf 'PNG' > "$PKG_LARP/mods/Kerosene/banner.png"
printf 'NEW_LOADER' > "$PKG_LARP/bin/xinput1_4.dll"

# Mock LarpCity target with duplicates and misplaced files
TARGET_LARP="$TMP/home/Games/larp/Larp"
mkdir -p "$TARGET_LARP/bin" "$TARGET_LARP/mods/Kerosene"
printf 'MZ' > "$TARGET_LARP/bin/larp.exe"
printf 'OLD_ASI_Kerosene' > "$TARGET_LARP/mods/Kerosene.asi"
printf 'DUP_Kerosene' > "$TARGET_LARP/mods/Kerosene_backup.asi"
printf 'OLD_VICEVI' > "$TARGET_LARP/mods/ViceVI.asi"
printf 'DUP_VH' > "$TARGET_LARP/mods/ViceHook - Copy.dll"
printf 'MISPLACED' > "$TARGET_LARP/bin/Kerosene.asi"
printf 'MISPLACED' > "$TARGET_LARP/ViceHook.dll"
printf 'OLD_CFG' > "$TARGET_LARP/mods/Kerosene/user.txt"

export HOME="$TMP/home"
export XDG_CONFIG_HOME="$TMP/home/.config"

echo "2) Dry-run test..."
"$PKG_LARP/install.sh" --dry-run -y "$TARGET_LARP" >/dev/null
grep -q "OLD_ASI_Kerosene" "$TARGET_LARP/mods/Kerosene.asi"
[[ ! -d "$TARGET_LARP/Kerosene-backup" ]]

echo "3) Full larp install + duplicate cleanup test..."
"$PKG_LARP/install.sh" -y "$TARGET_LARP/bin" >/dev/null
cmp -s "$PKG_LARP/mods/Kerosene.asi" "$TARGET_LARP/mods/Kerosene.asi"
cmp -s "$PKG_LARP/mods/ViceHook.dll" "$TARGET_LARP/mods/ViceHook.dll"
cmp -s "$PKG_LARP/bin/xinput1_4.dll" "$TARGET_LARP/bin/xinput1_4.dll"
[[ -f "$TARGET_LARP/mods/Kerosene/banner.png" ]]
[[ ! -e "$TARGET_LARP/mods/Kerosene_backup.asi" ]]
[[ ! -e "$TARGET_LARP/mods/ViceVI.asi" ]]
[[ ! -e "$TARGET_LARP/mods/ViceHook - Copy.dll" ]]
[[ ! -e "$TARGET_LARP/bin/Kerosene.asi" ]]
[[ ! -e "$TARGET_LARP/ViceHook.dll" ]]
[[ -d "$TARGET_LARP/Kerosene-backup" ]]
grep -qx "$TARGET_LARP" "$XDG_CONFIG_HOME/Kerosene/installer-larp-folder.txt"

echo "4) Backup pruning (>3 installs) test..."
mkdir -p "$TARGET_LARP/Kerosene-backup/2026-01-01_000001" \
         "$TARGET_LARP/Kerosene-backup/2026-01-01_000002" \
         "$TARGET_LARP/Kerosene-backup/2026-01-01_000003"
printf 'CHANGED' > "$TARGET_LARP/mods/Kerosene.asi"
"$PKG_LARP/install.sh" -y >/dev/null
BK_COUNT=$(find "$TARGET_LARP/Kerosene-backup" -mindepth 1 -maxdepth 1 -type d | wc -l)
[[ "$BK_COUNT" -le 3 ]]

echo "5) VIctory Wine/Proton prefix auto-detection test..."
PKG_VD="$TMP/pkg_vd"
mkdir -p "$PKG_VD/mods/Kerosene"
cp "$REPO_ROOT/release/install.sh" "$PKG_VD/install.sh"
printf 'NEW_ASI_Kerosene' > "$PKG_VD/mods/Kerosene.asi"
printf 'NEW_VICEHOOK' > "$PKG_VD/mods/ViceHook.dll"
printf 'PNG' > "$PKG_VD/mods/Kerosene/banner.png"

VIC_PREFIX="$HOME/.local/share/Steam/steamapps/compatdata/999/pfx/drive_c/users/steamuser/AppData/Local/victory"
mkdir -p "$VIC_PREFIX"
"$PKG_VD/install.sh" -y >/dev/null
cmp -s "$PKG_VD/mods/Kerosene.asi" "$VIC_PREFIX/mods/Kerosene.asi"
cmp -s "$PKG_VD/mods/ViceHook.dll" "$VIC_PREFIX/mods/ViceHook.dll"
[[ -f "$VIC_PREFIX/mods/Kerosene/banner.png" ]]

echo "ALL TESTS PASSED!"
