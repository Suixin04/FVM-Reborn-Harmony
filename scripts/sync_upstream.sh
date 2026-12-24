#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

BRANCH="${1:-develop}"
if [[ $# -gt 1 ]]; then
  echo "Usage: $0 [branch]   (default: develop)" >&2
  exit 2
fi

if [[ -n "$(git status --porcelain)" ]]; then
  echo "ERROR: 工作区不干净，请先提交或暂存所有改动后再同步上游。" >&2
  git status --short >&2
  exit 1
fi

echo "[sync_upstream] git fetch upstream $BRANCH"
git fetch upstream "$BRANCH"
echo "[sync_upstream] git merge upstream/$BRANCH"
git merge "upstream/$BRANCH"

echo "[sync_upstream] 重建/校验离线资产"
./scripts/rebuild_assets.sh

CMAKE_BIN="${CMAKE_BIN:-}"
if [[ -z "$CMAKE_BIN" ]]; then
  CMAKE_BIN="$(command -v cmake || true)"
fi
if [[ -z "$CMAKE_BIN" && -x "/Applications/DevEco-Studio.app/Contents/sdk/default/openharmony/native/build-tools/cmake/bin/cmake" ]]; then
  CMAKE_BIN="/Applications/DevEco-Studio.app/Contents/sdk/default/openharmony/native/build-tools/cmake/bin/cmake"
fi
if [[ -z "$CMAKE_BIN" ]]; then
  echo "ERROR: 找不到 cmake，请通过 CMAKE_BIN 指定路径。" >&2
  exit 1
fi

echo "[sync_upstream] 配置并构建 Headless 测试"
"$CMAKE_BIN" -S tests/headless -B tests/build
"$CMAKE_BIN" --build tests/build -j
./tests/build/fvm_headless_tests
echo "[sync_upstream] 上游同步与回归完成"
