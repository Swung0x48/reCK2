#!/bin/bash
# Script-state census (load time vs run time): a detached worktree of HEAD with its submodules cloned
# --shared from the main checkout's module repos (no network), build-tree-pitfalls.md recipe.
set -eu
MAIN=/d/repos/BallanceMMO
WT=/d/repos/BallanceMMO-strip
[ -d "$WT" ] || git -C "$MAIN" worktree add -b strip-presentation "$WT" collision-overhaul
git -C "$MAIN" submodule status --recursive | while read -r line; do
  case "$line" in -*) continue;; esac
  sha=$(echo "$line" | awk '{print $1}' | tr -d '+U')
  path=$(echo "$line" | awk '{print $2}')
  case "$path" in *RenderEngine/deps/bgfx*) continue;; esac
  if [ -e "$WT/$path/.git" ]; then echo "have $path"; continue; fi
  src=$(git -C "$MAIN/$path" rev-parse --absolute-git-dir)
  mkdir -p "$WT/$path"
  git clone -q --shared --no-checkout "$src" "$WT/$path"
  git -C "$WT/$path" checkout -q --detach "$sha"
  echo "ok $path $sha"
done
echo SETUP-DONE
