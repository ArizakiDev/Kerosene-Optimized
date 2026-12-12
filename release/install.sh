#!/usr/bin/env bash
# =================================================================================================
#  Kerosene {VERSION} - Linux / Proton installer
#
#  Extract the zip, then run:  ./install.sh
#  Finds your emulator's folder (LarpCity on Linux, or VIctory / darner in a Wine/Proton prefix),
#  copies Kerosene in, and leaves exactly one copy of Kerosene and one of ViceHook there.
#
#  Options:
#    ./install.sh [victory|darner|both]      which emulator (victory-darner zip)
#    ./install.sh "/path/to/Larp"            which larp folder (larp zip)
#    -y, --yes                               don't ask; install into what it finds
#    -n, --dry-run                           show what would be done without changing files
#    -h, --help                              show this help
# =================================================================================================
set -euo pipefail

VER="{VERSION}"
if [[ "$VER" == "{"* ]]; then
  VER="dev"
fi

SRC="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
YES=0
DRY_RUN=0
WANT=""
NDONE=0
NMOVED=0
NOTE_SRC=0

usage() {
  cat <<EOF
Kerosene $VER installer (Linux / Proton)

Usage:
  ./install.sh [options] [target]

Options:
  -y, --yes       Non-interactive: install without prompting if target is unambiguous
  -n, --dry-run   Preview actions without modifying any files
  -h, --help      Show this help

Target (optional):
  /path/to/Larp               larp folder (containing bin/larp.exe) or its bin/ folder
  victory | darner | both     emulator name (for victory-darner package)
EOF
}

while [[ $# -gt 0 ]]; do
  case "$1" in
    -y|--yes) YES=1; shift ;;
    -n|--dry-run) DRY_RUN=1; shift ;;
    -h|--help) usage; exit 0 ;;
    -*)
      echo "Unknown option: $1" >&2
      usage >&2
      exit 1
      ;;
    *)
      if [[ -n "$WANT" ]]; then
        echo "Unexpected extra argument: $1" >&2
        exit 1
      fi
      WANT="$1"
      shift
      ;;
  esac
done

echo
echo " Kerosene $VER installer (Linux / Proton)"
echo " ========================================="
if [[ "$DRY_RUN" -eq 1 ]]; then
  echo " [DRY-RUN] No files will be modified."
fi
echo

if [[ ! -f "$SRC/mods/Kerosene.asi" || ! -f "$SRC/mods/ViceHook.dll" || ! -d "$SRC/mods/Kerosene" ]]; then
  echo " The Kerosene files aren't next to install.sh." >&2
  echo " Extract the whole zip first, then run ./install.sh from the extracted folder." >&2
  exit 1
fi

STAMP="$(date +%Y-%m-%d_%H%M%S)"
CFG_DIR="${XDG_CONFIG_HOME:-$HOME/.config}/Kerosene"
REMEMBER_FILE="$CFG_DIR/installer-larp-folder.txt"

run_cmd() {
  if [[ "$DRY_RUN" -eq 1 ]]; then
    echo "   [dry-run] $*"
  else
    "$@"
  fi
}

realpath_dir() {
  local p="$1"
  if [[ -d "$p" ]]; then
    (cd "$p" && pwd)
  else
    printf '%s\n' "${p%/}"
  fi
}

# ---- Backup & duplicate helpers ------------------------------------------------------------------
prune_backups() {
  local bkroot="$1"
  [[ -d "$bkroot" ]] || return 0
  local dirs=()
  while IFS= read -r d; do
    dirs+=("$d")
  done < <(find "$bkroot" -mindepth 1 -maxdepth 1 -type d | sort -r)
  if (( ${#dirs[@]} > 3 )); then
    for d in "${dirs[@]:3}"; do
      run_cmd rm -rf "$d"
    done
  fi
}

save_to_backup() {
  local bk="$1"
  local item="$2"
  local reason="${3:-}"
  [[ -e "$item" ]] || return 0
  run_cmd mkdir -p "$bk"
  local base
  base="$(basename "$item")"
  local dest="$bk/$base"
  if [[ -e "$dest" ]]; then
    dest="$bk/${base}.$(date +%s)"
  fi
  if [[ -n "$reason" ]]; then
    echo "   Moved out ($reason): $item"
    NMOVED=$((NMOVED + 1))
  fi
  run_cmd mv "$item" "$dest"
}

save_if_different() {
  local bk="$1"
  local existing="$2"
  local incoming="$3"
  [[ -e "$existing" ]] || return 0
  if cmp -s "$existing" "$incoming" 2>/dev/null; then
    return 0
  fi
  save_to_backup "$bk" "$existing" ""
}

install_mods() {
  local target_mods="$1"
  local label="$2"
  local bk_parent="$3"
  local menu_key="${4:-}"

  local bkroot="$bk_parent/Kerosene-backup"
  local bk="$bkroot/$STAMP"

  echo
  echo " $label:"
  echo "   \"$target_mods\""

  local same=0
  if [[ -d "$target_mods" ]] && [[ "$(realpath_dir "$target_mods")" == "$(realpath_dir "$SRC/mods")" ]]; then
    same=1
    NOTE_SRC=1
  fi

  if [[ ! -d "$target_mods" ]]; then
    run_cmd mkdir -p "$target_mods"
  fi

  # Remove duplicate .asi copies (other names containing Kerosene, or ViceVI.asi)
  if [[ -d "$target_mods" ]]; then
    while IFS= read -r -d '' f; do
      local bn
      bn="$(basename "$f")"
      if [[ "${bn,,}" == "kerosene.asi" ]]; then
        continue
      fi
      if [[ "${bn,,}" == "vicevi.asi" ]] || grep -qa "Kerosene" "$f" 2>/dev/null; then
        save_to_backup "$bk" "$f" "another copy of Kerosene"
      fi
    done < <(find "$target_mods" -maxdepth 1 -type f -iname "*.asi" -print0)

    # Remove duplicate ViceHook*.dll copies
    while IFS= read -r -d '' f; do
      local bn
      bn="$(basename "$f")"
      if [[ "${bn,,}" == "vicehook.dll" ]]; then
        continue
      fi
      if [[ "${bn,,}" == vicehook*.dll ]]; then
        save_to_backup "$bk" "$f" "another copy of ViceHook"
      fi
    done < <(find "$target_mods" -maxdepth 1 -type f -iname "*.dll" -print0)

    # Remove stray mods/mods or mods/Kerosene-*
    if [[ -f "$target_mods/mods/Kerosene.asi" ]]; then
      if [[ "$(realpath_dir "$target_mods/mods")" != "$(realpath_dir "$SRC/mods")" ]]; then
        save_to_backup "$bk" "$target_mods/mods" "a second copy in mods/mods"
      fi
    fi
    while IFS= read -r -d '' d; do
      if [[ -f "$d/Kerosene.asi" || -f "$d/mods/Kerosene.asi" ]]; then
        save_to_backup "$bk" "$d" "extracted zip inside mods"
      fi
    done < <(find "$target_mods" -maxdepth 1 -type d -name "Kerosene-*" -print0)
  fi

  if [[ "$same" -eq 0 ]]; then
    save_if_different "$bk" "$target_mods/Kerosene.asi" "$SRC/mods/Kerosene.asi"
    save_if_different "$bk" "$target_mods/ViceHook.dll" "$SRC/mods/ViceHook.dll"
    if [[ -d "$target_mods/Kerosene" ]]; then
      save_to_backup "$bk" "$target_mods/Kerosene" ""
    fi

    run_cmd cp -f "$SRC/mods/Kerosene.asi" "$target_mods/Kerosene.asi"
    run_cmd cp -f "$SRC/mods/ViceHook.dll" "$target_mods/ViceHook.dll"
    run_cmd cp -a "$SRC/mods/Kerosene" "$target_mods/Kerosene"
  fi

  if [[ "$DRY_RUN" -eq 0 ]]; then
    cmp -s "$SRC/mods/Kerosene.asi" "$target_mods/Kerosene.asi" || { echo " Copy check failed: Kerosene.asi" >&2; exit 1; }
    cmp -s "$SRC/mods/ViceHook.dll" "$target_mods/ViceHook.dll" || { echo " Copy check failed: ViceHook.dll" >&2; exit 1; }
    [[ -f "$target_mods/Kerosene/banner.png" ]] || { echo " Copy check failed: Kerosene/banner.png missing" >&2; exit 1; }
  fi

  echo "   Installed: Kerosene.asi, ViceHook.dll and the Kerosene folder."
  if [[ -d "$bk" ]]; then
    echo "   Old files saved in \"$bk\""
  fi
  if [[ -n "$menu_key" ]]; then
    echo "   In game, open the menu with $menu_key."
  fi
  NDONE=$((NDONE + 1))
  prune_backups "$bkroot"
}

# ---- larp mode (when bin/xinput1_4.dll is present) ------------------------------------------------
is_larp_dir() {
  local p="$1"
  [[ -d "$p" ]] || return 1
  p="$(realpath_dir "$p")"
  if compgen -G "$p/bin/larp*.exe" >/dev/null; then
    LARP_RESOLVED="$p"
    return 0
  fi
  if compgen -G "$p/larp*.exe" >/dev/null && [[ "${p##*/}" == "bin" ]]; then
    LARP_RESOLVED="$(dirname "$p")"
    return 0
  fi
  return 1
}

install_larp() {
  local r
  r="$(realpath_dir "$1")"
  local ld="$r/bin/xinput1_4.dll"
  local bk="$r/Kerosene-backup/$STAMP"
  local ld_same=0

  if [[ -f "$ld" ]]; then
    if cmp -s "$SRC/bin/xinput1_4.dll" "$ld" 2>/dev/null; then
      ld_same=1
    elif [[ ! -f "$r/mods/ViceHookLoader.log" && ! -f "$r/mods/ViceHook.dll" ]]; then
      echo
      echo " \"$r\""
      echo "   bin/xinput1_4.dll already exists and does not look like ViceHook's loader."
      if [[ "$YES" -eq 0 ]]; then
        read -r -p "   Replace it? [y/N] " ans
        if [[ ! "$ans" =~ ^[Yy]$ ]]; then
          echo "   Skipped this folder; nothing was changed in it."
          return 0
        fi
      fi
    fi
  fi

  install_mods "$r/mods" "larp" "$r" ""

  if [[ "$ld_same" -eq 0 ]] && [[ "$(realpath_dir "$SRC")" != "$r" ]]; then
    save_if_different "$bk" "$ld" "$SRC/bin/xinput1_4.dll"
    run_cmd cp -f "$SRC/bin/xinput1_4.dll" "$ld"
  fi

  if [[ "$DRY_RUN" -eq 0 ]]; then
    cmp -s "$SRC/bin/xinput1_4.dll" "$ld" || { echo " Copy check failed: bin/xinput1_4.dll" >&2; exit 1; }
  fi
  echo "   Installed: bin/xinput1_4.dll (starts ViceHook when larp starts)."

  # Clean up misplaced copies
  for wrong in "$r/bin/Kerosene.asi" "$r/Kerosene.asi"; do
    [[ -f "$wrong" ]] && save_to_backup "$bk" "$wrong" "Kerosene.asi in the wrong folder"
  done
  for wrong in "$r/bin/ViceHook.dll" "$r/ViceHook.dll"; do
    [[ -f "$wrong" ]] && save_to_backup "$bk" "$wrong" "ViceHook.dll in the wrong folder"
  done

  echo "   In game, open the menu with F4 (larp uses F5/F7)."
  echo "   Proton tip: if Kerosene doesn't load, launch larp with WINEDLLOVERRIDES=\"xinput1_4=n,b\"."

  if [[ "$DRY_RUN" -eq 0 ]]; then
    mkdir -p "$CFG_DIR"
    printf '%s\n' "$r" > "$REMEMBER_FILE"
  fi
  prune_backups "$r/Kerosene-backup"
}

run_larp_mode() {
  echo " This package is for larp / LarpCity (CNF)."
  echo

  if [[ -n "$WANT" ]]; then
    if is_larp_dir "$WANT"; then
      install_larp "$LARP_RESOLVED"
      return
    else
      echo " There's no bin/larp*.exe in \"$WANT\"." >&2
      exit 1
    fi
  fi

  declare -a cands=()
  add_cand() {
    local d="$1"
    is_larp_dir "$d" || return 0
    local item
    for item in "${cands[@]+"${cands[@]}"}"; do
      [[ "$item" == "$LARP_RESOLVED" ]] && return 0
    done
    cands+=("$LARP_RESOLVED")
  }

  # 1. Extracted directly into larp folder
  if is_larp_dir "$SRC"; then
    if [[ "$YES" -eq 1 ]]; then
      install_larp "$LARP_RESOLVED"
      return
    fi
    echo " This zip was extracted into larp's folder:"
    echo "   \"$LARP_RESOLVED\""
    read -r -p " Install there? [Y/n] " ans
    if [[ -z "$ans" || "$ans" =~ ^[Yy]$ ]]; then
      install_larp "$LARP_RESOLVED"
      return
    fi
  fi

  # 2. Remembered folder
  if [[ -f "$REMEMBER_FILE" ]]; then
    local rem
    rem="$(head -n1 "$REMEMBER_FILE" | tr -d '\r')"
    [[ -n "$rem" ]] && add_cand "$rem"
  fi

  # 3. Running larp process
  while IFS= read -r cmdline; do
    if [[ "$cmdline" =~ ([^[:space:]\"]+/bin/larp[^[:space:]\"]*\.exe) ]]; then
      add_cand "$(dirname "$(dirname "${BASH_REMATCH[1]}")")"
    fi
  done < <(ps -eo args= 2>/dev/null | grep -i "larp.*\.exe" || true)

  # 4. Common Linux / Wine / Proton locations
  for probe in \
    "$HOME/Games/larp/Larp" \
    "$HOME/Games/Larp" \
    "$HOME/larp/Larp" \
    "$HOME/Larp" \
    "$HOME/Downloads/Larp" \
    "$HOME/Downloads/larp/Larp" \
    "$HOME/Desktop/Larp" \
    "$HOME/.local/share/larp/pfx/drive_c/users/"*"/AppData/Local/larp" \
    "$HOME/.local/share/larp/Larp"; do
    [[ -e "$probe" ]] && add_cand "$probe"
  done

  if (( ${#cands[@]} == 0 )); then
    echo " Couldn't find a larp folder automatically."
    if [[ "$YES" -eq 1 ]]; then
      exit 1
    fi
    while true; do
      read -r -p " Enter path to larp folder (containing bin/larp.exe), or empty to quit: " p
      [[ -z "$p" ]] && { echo " Cancelled."; exit 0; }
      p="${p/#\~/$HOME}"
      if is_larp_dir "$p"; then
        install_larp "$LARP_RESOLVED"
        return
      fi
      echo " There's no bin/larp*.exe in \"$p\"."
    done
  elif (( ${#cands[@]} == 1 )); then
    echo " Found larp:"
    echo "   \"${cands[0]}\""
    if [[ "$YES" -eq 1 ]]; then
      install_larp "${cands[0]}"
      return
    fi
    read -r -p " Install there? [Y/n] " ans
    if [[ -z "$ans" || "$ans" =~ ^[Yy]$ ]]; then
      install_larp "${cands[0]}"
      return
    fi
    echo " Cancelled."
    exit 0
  else
    echo " Found larp in multiple folders:"
    local i
    for i in "${!cands[@]}"; do
      echo "   [$((i + 1))] \"${cands[$i]}\""
    done
    if [[ "$YES" -eq 1 ]]; then
      echo " Multiple matches with --yes; pass the exact path: ./install.sh -y \"/path/to/Larp\"" >&2
      exit 1
    fi
    read -r -p " Pick a number (or A for all, Q to quit): " pick
    case "$pick" in
      [Qq]|"") echo " Cancelled."; exit 0 ;;
      [Aa])
        for d in "${cands[@]}"; do
          install_larp "$d"
        done
        ;;
      *)
        if [[ "$pick" =~ ^[0-9]+$ ]] && (( pick >= 1 && pick <= ${#cands[@]} )); then
          install_larp "${cands[$((pick - 1))]}"
        else
          echo " Invalid selection." >&2
          exit 1
        fi
        ;;
    esac
  fi
}

# ---- VIctory / foxhound / Ocean Drive / darner mode (Wine/Proton prefixes) -----------------------
run_vd_mode() {
  echo " This package is for VIctory, foxhound, Ocean Drive and darner (Wine/Proton)."
  echo

  declare -a vic_dirs=()
  declare -a dar_dirs=()

  while IFS= read -r -d '' d; do
    vic_dirs+=("$d")
  done < <(find "$HOME/.local/share" "$HOME/.wine" 2>/dev/null -maxdepth 11 -type d -name "victory" -path "*/AppData/Local/victory" -print0 || true)

  while IFS= read -r -d '' d; do
    dar_dirs+=("$d")
  done < <(find "$HOME/.local/share" "$HOME/.wine" 2>/dev/null -maxdepth 11 -type d -name "darner" -path "*/AppData/Local/darner" -print0 || true)

  local do_v=0 do_d=0
  case "${WANT,,}" in
    victory|foxhound|oceandrive) do_v=1 ;;
    darner) do_d=1 ;;
    both) do_v=1; do_d=1 ;;
    "")
      if (( ${#vic_dirs[@]} > 0 && ${#dar_dirs[@]} > 0 )); then
        if [[ "$YES" -eq 1 ]]; then
          do_v=1; do_d=1
        else
          echo " Found both VIctory and darner prefixes."
          read -r -p " Install into [1] VIctory, [2] darner, [3] both, [Q] quit: " pick
          case "$pick" in
            1) do_v=1 ;;
            2) do_d=1 ;;
            3) do_v=1; do_d=1 ;;
            *) echo " Cancelled."; exit 0 ;;
          esac
        fi
      elif (( ${#vic_dirs[@]} > 0 )); then
        do_v=1
      elif (( ${#dar_dirs[@]} > 0 )); then
        do_d=1
      else
        echo " Couldn't find a VIctory or darner Wine/Proton prefix under ~/.local/share or ~/.wine." >&2
        echo " Launch the emulator once first, or pass a custom mods path." >&2
        exit 1
      fi
      ;;
    *)
      if [[ -d "$WANT" ]]; then
        install_mods "$WANT/mods" "Custom emulator" "$WANT" "F7 (VIctory) / F6 (darner)"
        return
      fi
      echo " Unknown target: $WANT" >&2
      exit 1
      ;;
  esac

  if [[ "$do_v" -eq 1 ]]; then
    for d in "${vic_dirs[@]}"; do
      install_mods "$d/mods" "VIctory / foxhound / Ocean Drive" "$d" "F7"
    done
  fi
  if [[ "$do_d" -eq 1 ]]; then
    for d in "${dar_dirs[@]}"; do
      install_mods "$d/mods" "darner" "$d" "F6"
    done
  fi
}

if [[ -f "$SRC/bin/xinput1_4.dll" ]]; then
  run_larp_mode
else
  run_vd_mode
fi

echo
if (( NDONE == 0 )); then
  echo " Nothing was installed."
else
  echo " Done: Kerosene $VER is installed."
  if (( NMOVED > 0 )); then
    echo " Extra copies moved out so nothing runs twice: $NMOVED (saved in Kerosene-backup)."
  fi
  if [[ "$NOTE_SRC" -eq 1 ]]; then
    echo " Extracted inside mods/: you can remove \"$SRC\" if needed."
  fi
  echo " Start the game: a notification says \"Kerosene ... ready\". Help: INSTALL.txt, https://kerosene.gg"
fi
