#!/bin/sh
# export_github.sh -- github_repo/: the files to put on GitHub, taken from
# what git tracks here (and new files not ignored yet): the source, the build
# files, tools/, tests/, README.md, NOTES.md, LICENSE and the icon. Never the
# game's files, build outputs, logs from a console or backups (.gitignore
# keeps them out of git), and not PLAN.md (working notes). The android32
# runtime, a symlink here, is a git submodule there: .gitmodules is written
# and runtime/ left as its empty folder. github_repo/.git, if there is one,
# is kept. Nothing is pushed.
#
#   tools/export_github.sh
set -e
HERE="$(cd "$(dirname "$0")/.." && pwd)"
cd "$HERE"
OUT=github_repo
mkdir -p "$OUT"
find "$OUT" -mindepth 1 -maxdepth 1 ! -name .git -exec rm -rf {} +
git ls-files --cached --others --exclude-standard |
  grep -v -e '^PLAN\.md$' -e "^$OUT/" |
  while IFS= read -r f; do [ -f "$f" ] && printf '%s\n' "$f"; done |
  tar -cf - -T - | tar -xf - -C "$OUT"
cat > "$OUT/.gitmodules" <<'EOF'
[submodule "runtime"]
	path = runtime
	url = https://github.com/aks796/android32.git
EOF
mkdir -p "$OUT/runtime"
echo "$OUT/: $(find "$OUT" -type f -not -path "$OUT/.git/*" | wc -l | tr -d ' ') files, $(du -sh "$OUT" | cut -f1)"
echo "runtime: android32 $(git -C runtime/ rev-parse --short HEAD 2>/dev/null || echo '?') (the submodule's commit)"
