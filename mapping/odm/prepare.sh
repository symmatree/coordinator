#!/bin/bash
# Prepare an ODM checkout for its own Dockerfile: apply patches/odm/*.patch to it in name order, and
# stage patches/opensfm/*.patch where patches/odm/0002 hooks them into OpenSfM's build (there may be
# none). Prints the two lists as odm_patches= and opensfm_patches= lines for image labels.
#
#   mapping/odm/prepare.sh <ODM checkout>
set -euo pipefail
odm=$1
patches=$(cd "$(dirname "$0")" && pwd)/patches
shopt -s nullglob
odm_patches=("$patches"/odm/*.patch)
opensfm_patches=("$patches"/opensfm/*.patch)
for p in "${odm_patches[@]}"; do
  git -C "$odm" apply "$p"
  echo "applied $(basename "$p")" >&2
done
mkdir "$odm/SuperBuild/cmake/opensfm-patches"
for p in "${opensfm_patches[@]}"; do
  cp "$p" "$odm/SuperBuild/cmake/opensfm-patches/"
done
names() { for p in "$@"; do basename "$p"; done | tr '\n' ' '; }
echo "odm_patches=$(names "${odm_patches[@]}")"
echo "opensfm_patches=$(names "${opensfm_patches[@]}")"
