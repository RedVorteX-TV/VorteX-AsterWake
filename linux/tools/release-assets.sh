#!/bin/sh
# The files to attach to a GitHub release of this fork beside Asterwake-aarch64.AppImage, so the Linux Prepare downloads only what it needs
# (linux/tools/pack-src.sh): the pack tools without the game profiles, one archive per profile, and profiles.tsv listing them.
#   linux/tools/release-assets.sh <out folder> [commit]     (default commit: HEAD; it must be the commit the release's AppImage was built from)
# profiles.tsv: "# commit <sha>", then rows  <ID> <name> <switch 1|2> <bytes on disk> <readiness> <file> <sha256>,  and one row
# tools <file> <sha256>.  Upload every file of <out folder> to the release.
set -e
OUT=${1:?usage: release-assets.sh <out folder> [commit]}; ROOT=$(cd "$(dirname "$0")/../.." && pwd); cd "$ROOT"
C=$(git rev-parse "${2:-HEAD}"); C12=$(echo "$C" | cut -c1-12)
mkdir -p "$OUT"; rm -f "$OUT"/asterwake-pack-tools-*.tar.gz "$OUT"/asterwake-profile-*.tar.gz "$OUT/profiles.tsv"
T="asterwake-pack-tools-$C12.tar.gz"
# (what no Prepare reads: every profile folder, the documentation's and the wiki's pictures)
git archive --format=tar --prefix="asterwake-$C12/" "$C" -- . ':(exclude,glob)dm/games/[0-9A-F]*/**' ':(exclude)docs/images' ':(exclude)wiki/images' | gzip -9n > "$OUT/$T"
L="$OUT/profiles.tsv"; printf '# commit %s\n' "$C" > "$L"
printf 'tools\t%s\t%s\n' "$T" "$(sha256sum "$OUT/$T" | cut -d' ' -f1)" >> "$L"
for d in $(git ls-tree --name-only "$C" dm/games/ | grep -E '/[0-9A-F]{16}$'); do
  i=${d##*/}; git cat-file -e "$C:$d/game.tsv" 2>/dev/null || continue
  name=$(git show "$C:$d/game.tsv" | awk -F'\t' '$1 == "name" { print $2; exit }')
  ready=$(git show "$C:$d/readiness.tsv" 2>/dev/null | awk -F'\t' '$1 == "status" { print $2; exit }')
  case "$i" in 0400*) sw=2 ;; *) sw=1 ;; esac
  bytes=$(git ls-tree -r -l "$C" "$d/" | awk '{ s += $4 } END { print s + 0 }')
  f="asterwake-profile-$i.tar.gz"
  git archive --format=tar --prefix="$i/" "$C:$d" | gzip -9n > "$OUT/$f"
  printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\n' "$i" "${name:-$i}" "$sw" "$bytes" "${ready:--}" "$f" "$(sha256sum "$OUT/$f" | cut -d' ' -f1)" >> "$L"
done
echo "$(ls "$OUT" | wc -l) files in $OUT ($(du -sh "$OUT" | cut -f1)): upload them all to the release built from $C12"
