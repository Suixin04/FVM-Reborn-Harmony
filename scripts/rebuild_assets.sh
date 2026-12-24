#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

PYTHON="${PYTHON:-python3}"
PIPELINE="$ROOT/tools/port_pipeline"

detect_uv() {
  if command -v uv >/dev/null 2>&1; then
    command -v uv
  elif [[ -x "$HOME/.local/bin/uv" ]]; then
    echo "$HOME/.local/bin/uv"
  fi
}

run_pack_atlases() {
  local uv_bin
  uv_bin="$(detect_uv || true)"
  if [[ -n "$uv_bin" ]]; then
    echo "[rebuild_assets] 使用 uv + pillow 运行 pack_atlases.py"
    "$uv_bin" run --with pillow "$PYTHON" -B "$PIPELINE/pack_atlases.py" --groups all --workers 8
    return
  fi
  if ! "$PYTHON" -B -c "import PIL" >/dev/null 2>&1; then
    echo "ERROR: 未找到 uv，且当前 $PYTHON 缺少 Pillow（PIL）。" >&2
    echo "请安装 uv（https://docs.astral.sh/uv/）或执行：$PYTHON -m pip install pillow" >&2
    exit 1
  fi
  echo "[rebuild_assets] 使用系统 $PYTHON + Pillow 运行 pack_atlases.py"
  "$PYTHON" -B "$PIPELINE/pack_atlases.py" --groups all --workers 8
}

usage() {
  cat <<'EOF'
Usage: ./scripts/rebuild_assets.sh [--verify-only | --data-only]

  (no args)       全量重建：extract_tables.py -> pack_atlases.py -> convert_audio.py -> verify_assets.py
  --verify-only   仅运行 verify_assets.py 校验既有产物
  --data-only     仅重建数据表：extract_tables.py -> verify_assets.py --data-only
EOF
}

MODE="${1:-full}"
case "$MODE" in
  --verify-only)
    echo "[rebuild_assets] 仅校验资产（verify_assets.py）"
    "$PYTHON" -B "$PIPELINE/verify_assets.py"
    ;;
  --data-only)
    echo "[rebuild_assets] 仅重建数据表"
    "$PYTHON" -B "$PIPELINE/extract_tables.py"
    "$PYTHON" -B "$PIPELINE/verify_assets.py" --data-only
    ;;
  full|--full)
    echo "[rebuild_assets] 全量重建离线资产"
    "$PYTHON" -B "$PIPELINE/extract_tables.py"
    run_pack_atlases
    "$PYTHON" -B "$PIPELINE/convert_audio.py" --workers 8
    "$PYTHON" -B "$PIPELINE/verify_assets.py"
    ;;
  -h|--help)
    usage
    ;;
  *)
    usage >&2
    exit 2
    ;;
esac

echo "[rebuild_assets] 完成"
