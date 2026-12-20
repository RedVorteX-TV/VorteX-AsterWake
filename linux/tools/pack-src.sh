#!/bin/sh
# The source the Linux Prepare packs with, without the game profiles nobody here uses: the pack tools once per AppImage commit, and only the profile of
# the game being prepared (or the ones chosen in the launcher's Game profiles). AppRun and the GTK/PyQt launchers run it from the AppImage
# (usr/share/asterwake/pack-src.sh); the release assets it reads are made by linux/tools/release-assets.sh.
#   pack-src.sh tools                 <env>/src-<commit12>: the release's asterwake-pack-tools-<commit12>.tar.gz, else GitHub's archive of the commit
#                                     without the Switch 1 profiles and the documentation's pictures; then linux-pack.sh setup (Python, .NET)
#   pack-src.sh profile <ID>          the profile of <ID> for this commit: in the source when the archive brought it, else <env>/profiles/<ID> from the
#                                     release's asterwake-profile-<ID>.tar.gz (checked against profiles.tsv: same commit, sha256). Prints its folder
#   pack-src.sh list                  <env>/profiles-<commit12>.tsv: the release's profiles.tsv, when the release has it for this commit. Prints its path
#   pack-src.sh remove <ID>           deletes <env>/profiles/<ID>
# Environment: NX_SRC_COMMIT, NX_SRC_URL (the repository), NX_SRC_REPO (owner/repo of the releases), NX_SRC_RELEASE (armada-X.Y.Z); the AppImage's
# usr/share/asterwake/source has them (commit, url, updates, release) and is read when they are unset. NX_PACK_ENV: the environment folder.
set -e
ENV=${NX_PACK_ENV:-${XDG_DATA_HOME:-$HOME/.local/share}/asterwake/packer}
S=${NX_SOURCE_FILE:-$(dirname "$0")/source}
val() { [ -f "$S" ] && awk -v k="$1" '$1 == k { print $2; exit }' "$S" || true; }
C=${NX_SRC_COMMIT:-$(val commit)}; U=${NX_SRC_URL:-$(val url)}; R=${NX_SRC_REPO:-$(val updates)}; REL=${NX_SRC_RELEASE:-$(val release)}
[ -n "$C" ] && [ -n "$U" ] || { echo "[RED] no source commit and repository (usr/share/asterwake/source)"; exit 1; }
C12=$(echo "$C" | cut -c1-12); SRC="$ENV/src-$C12"; PROF="$ENV/profiles"
ASSETS=${NX_SRC_ASSETS:-}; [ -n "$ASSETS" ] || case "$REL" in ''|dev) ;; *) [ -n "$R" ] && ASSETS="https://github.com/$R/releases/download/Asterwake-$REL" ;; esac
# (curl gives up on a dead connection: 30 s to connect, under 1 KB/s for 90 s)
get() { curl -fsSL --retry 3 --connect-timeout 30 --speed-limit 1024 --speed-time 90 "$@"; }
mb() { du -sm "$1" 2>/dev/null | cut -f1; }
digest() { sha256sum "$1" 2>/dev/null | cut -d' ' -f1; }

# The release's profiles.tsv for this commit (first line "# commit <sha>"), cached beside the env: the path, or nothing
list() {
  L="$ENV/profiles-$C12.tsv"
  if [ ! -s "$L" ] && [ -n "$ASSETS" ]; then
    mkdir -p "$ENV"; get -o "$L.part" "$ASSETS/profiles.tsv" 2>/dev/null && [ "$(sed -n '1s/^# commit //p' "$L.part")" = "$C" ] && mv "$L.part" "$L" || rm -f "$L.part"
  fi
  [ -s "$L" ] && echo "$L" || true
}

tools() {
  [ -x "$SRC/linux/tools/linux-pack.sh" ] && [ -x "$ENV/venv/bin/python" ] && [ -x "$ENV/dotnet/dotnet" ] && { echo "ready: $SRC"; return; }
  mkdir -p "$ENV"; P="$SRC.part"; rm -rf "$P"; mkdir -p "$P"
  T="asterwake-pack-tools-$C12.tar.gz"; got=
  if [ -n "$ASSETS" ] && L=$(list) && [ -n "$L" ]; then
    want=$(awk -F'\t' -v f="$T" '$1 == "tools" && $2 == f { print $3; exit }' "$L")
    echo "stage: Downloading the pack tools…"
    if [ -n "$want" ] && get -o "$ENV/$T" "$ASSETS/$T" && [ "$(digest "$ENV/$T")" = "$want" ]; then
      tar -xzf "$ENV/$T" -C "$P" --strip-components=1 && got="$T ($(($(stat -c %s "$ENV/$T") / 1048576)) MB)"
    fi
    rm -f "$ENV/$T"
  fi
  if [ -z "$got" ]; then
    # no release assets for this commit: GitHub's archive of it, without what no Prepare here reads (Switch 1 profiles: this AppImage runs no Switch 1 game)
    echo "stage: Downloading the Asterwake source…"; rm -rf "$P"; mkdir -p "$P"
    get "$U/archive/$C.tar.gz" | tar -xz -C "$P" --strip-components=1 --wildcards --exclude='*/dm/games/0100*' --exclude='*/docs/images' --exclude='*/wiki/images' ||
      { rm -rf "$P"; echo "[RED] downloading $U/archive/$C.tar.gz failed (no network, or GitHub did not answer)"; exit 1; }
    got="$U/archive/$C.tar.gz"
  fi
  echo "pack tools: $got, $(mb "$P") MB on disk"
  echo "stage: Python packages and the .NET 10 runtime (several minutes)…"
  NX_PACK_ENV="$ENV" "$P/linux/tools/linux-pack.sh" setup
  rm -rf "$SRC"; mv "$P" "$SRC"
  for o in "$ENV"/src-* "$ENV"/profiles-*.tsv; do case "$o" in "$SRC"|"$ENV/profiles-$C12.tsv") ;; *) rm -rf "$o" ;; esac; done
  echo "ready: $SRC"
}

profile() {
  exec 3>&1 1>&2   # (stdout is the profile's folder alone: messages go to stderr, which the launcher's log shows)
  i=$(echo "$1" | tr a-f A-F)
  case "$i" in [0-9A-F][0-9A-F][0-9A-F][0-9A-F][0-9A-F][0-9A-F][0-9A-F][0-9A-F][0-9A-F][0-9A-F][0-9A-F][0-9A-F][0-9A-F][0-9A-F][0-9A-F][0-9A-F]) ;;
    *) echo "[RED] $1 is not a title ID"; exit 1 ;; esac
  [ -f "$SRC/dm/games/$i/game.tsv" ] && { echo "$SRC/dm/games/$i" >&3; return; }
  D="$PROF/$i"
  [ -f "$D/game.tsv" ] && [ "$(cat "$D/.commit" 2>/dev/null)" = "$C" ] && { echo "$D" >&3; return; }
  L=$(list); [ -n "$L" ] || { echo "[RED] no profile of $i for this version (the release has no profiles.tsv for commit $C12)"; exit 1; }
  row=$(awk -F'\t' -v i="$i" '$1 == i { print; exit }' "$L")
  [ -n "$row" ] || { echo "[RED] Asterwake has no profile for $i"; exit 1; }
  f=$(echo "$row" | cut -f6); want=$(echo "$row" | cut -f7)
  mkdir -p "$PROF"; rm -rf "$D.part" "$PROF/$f"; mkdir -p "$D.part"
  echo "stage: Downloading the game profile ($(echo "$row" | cut -f2))…"
  get -o "$PROF/$f" "$ASSETS/$f" || { rm -rf "$D.part" "$PROF/$f"; echo "[RED] downloading $f failed"; exit 1; }
  [ "$(digest "$PROF/$f")" = "$want" ] || { rm -rf "$D.part" "$PROF/$f"; echo "[RED] $f is not the release's file (sha256)"; exit 1; }
  tar -xzf "$PROF/$f" -C "$D.part" --strip-components=1; rm -f "$PROF/$f"
  [ -f "$D.part/game.tsv" ] || { rm -rf "$D.part"; echo "[RED] $f has no game.tsv"; exit 1; }
  echo "$C" > "$D.part/.commit"; rm -rf "$D"; mv "$D.part" "$D"
  echo "profile $i: $(mb "$D") MB"
  echo "$D" >&3
}

case "$1" in
  tools) tools ;;
  profile) profile "$2" ;;
  list) list ;;
  remove) i=$(echo "$2" | tr a-f A-F); [ -n "$i" ] && rm -rf "${PROF:?}/$i" ;;
  *) sed -n '2,15p' "$0" | sed 's/^# \{0,1\}//'; exit 2 ;;
esac
