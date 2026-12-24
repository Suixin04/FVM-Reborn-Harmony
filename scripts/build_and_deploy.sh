#!/usr/bin/env bash
set -euo pipefail

# Strict emulator allowlist: ONLY *_1 emulators (5559 = Huawei_TripleFold_1, 5561 = MateBook Pro_1).
# NEVER touch 127.0.0.1:5555 (Huawei_TripleFold) or 127.0.0.1:5557 (MateBook Pro)!
ALLOWED_EMULATORS=("127.0.0.1:5559" "127.0.0.1:5561")
FORBIDDEN_EMULATORS=("127.0.0.1:5555" "127.0.0.1:5557")

DEVECO_ROOT="/Applications/DevEco-Studio.app/Contents"
export DEVECO_SDK_HOME="$DEVECO_ROOT/sdk"
export JAVA_HOME="$DEVECO_ROOT/jbr/Contents/Home"
export PATH="$JAVA_HOME/bin:$DEVECO_ROOT/tools/node/bin:$DEVECO_ROOT/tools/hvigor/bin:$DEVECO_ROOT/tools/ohpm/bin:$DEVECO_ROOT/sdk/default/openharmony/toolchains:$PATH"

PROJECT_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
HAP_PATH="$PROJECT_ROOT/entry/build/default/outputs/default/entry-default-signed.hap"
UNSIGNED_HAP_PATH="$PROJECT_ROOT/entry/build/default/outputs/default/entry-default-unsigned.hap"
BUILD_PROFILE_PATH="$PROJECT_ROOT/build-profile.json5"
LOCAL_BUILD_PROFILE_PATH="$PROJECT_ROOT/build-profile.local.json5"
BUILD_PROFILE_BACKUP=""
BUILD_PROFILE_SWAPPED=0
BUNDLE_NAME="com.suixin.fvm"
ABILITY_NAME="EntryAbility"

usage() {
  echo "Usage: $0 [build|deploy|run|logs] [--target <serial> | --all-emulators]"
  echo "  Allowed emulators: ${ALLOWED_EMULATORS[*]}"
  exit 1
}

is_forbidden() {
  local t="$1"
  for f in "${FORBIDDEN_EMULATORS[@]}"; do
    if [[ "$t" == "$f" ]]; then
      return 0
    fi
  done
  return 1
}

is_allowed_or_usb() {
  local t="$1"
  if is_forbidden "$t"; then
    echo "ERROR: Target '$t' is FORBIDDEN (one of the 2 reserved emulators). Aborting!" >&2
    exit 2
  fi
  for a in "${ALLOWED_EMULATORS[@]}"; do
    if [[ "$t" == "$a" ]]; then
      return 0
    fi
  done
  # Non-localhost USB/Wi-Fi real HarmonyOS device is allowed
  if [[ "$t" != 127.0.0.1:* ]]; then
    return 0
  fi
  echo "ERROR: Localhost emulator '$t' is NOT in allowlist (${ALLOWED_EMULATORS[*]}). Aborting!" >&2
  exit 2
}

restore_build_profile() {
  if [[ "${BUILD_PROFILE_SWAPPED:-0}" -eq 1 ]]; then
    if [[ -n "${BUILD_PROFILE_BACKUP:-}" && -f "$BUILD_PROFILE_BACKUP" ]]; then
      cp "$BUILD_PROFILE_BACKUP" "$BUILD_PROFILE_PATH"
      rm -f "$BUILD_PROFILE_BACKUP"
    fi
    BUILD_PROFILE_SWAPPED=0
    BUILD_PROFILE_BACKUP=""
  fi
}

do_build() {
  echo "=== Syncing ohpm & Building signed HAP ==="
  cd "$PROJECT_ROOT"
  if [[ -f "$LOCAL_BUILD_PROFILE_PATH" ]]; then
    BUILD_PROFILE_BACKUP="$(mktemp "${TMPDIR:-/tmp}/fvm-build-profile.XXXXXX")"
    cp "$BUILD_PROFILE_PATH" "$BUILD_PROFILE_BACKUP"
    BUILD_PROFILE_SWAPPED=1
    trap restore_build_profile EXIT INT TERM
    cp "$LOCAL_BUILD_PROFILE_PATH" "$BUILD_PROFILE_PATH"
  fi
  ohpm install --all --registry https://ohpm.openharmony.cn/ohpm/ --strict_ssl true >/dev/null 2>&1 || true
  hvigorw assembleHap --mode module -p product=default -p buildMode=debug --no-daemon
  restore_build_profile
  if [[ -f "$HAP_PATH" ]]; then
    ls -lh "$HAP_PATH"
    return 0
  fi
  if [[ -f "$UNSIGNED_HAP_PATH" ]]; then
    echo "WARN: Signed HAP not found at $HAP_PATH" >&2
    echo "Hint: 请在 DevEco Studio 中开启自动签名，或配置 build-profile.local.json5 后重新执行 ./scripts/build_and_deploy.sh build。" >&2
    ls -lh "$UNSIGNED_HAP_PATH"
    return 0
  fi
  echo "ERROR: HAP not found at $HAP_PATH (or fallback $UNSIGNED_HAP_PATH)" >&2
  exit 3
}

do_deploy_one() {
  local target="$1"
  is_allowed_or_usb "$target"
  echo "=== Installing HAP to $target ==="
  hdc -t "$target" install -r "$HAP_PATH"
}

do_run_one() {
  local target="$1"
  is_allowed_or_usb "$target"
  echo "=== Launching $BUNDLE_NAME/$ABILITY_NAME on $target ==="
  hdc -t "$target" shell aa force-stop "$BUNDLE_NAME" || true
  hdc -t "$target" shell aa start -a "$ABILITY_NAME" -b "$BUNDLE_NAME"
}

CMD="${1:-run}"
shift || true

TARGETS=()
while [[ $# -gt 0 ]]; do
  case "$1" in
    --target)
      TARGETS+=("$2")
      shift 2
      ;;
    --all-emulators)
      TARGETS=("${ALLOWED_EMULATORS[@]}")
      shift
      ;;
    *)
      usage
      ;;
  esac
done

if [[ ${#TARGETS[@]} -eq 0 ]]; then
  TARGETS=("${ALLOWED_EMULATORS[@]}")
fi

case "$CMD" in
  build)
    do_build
    ;;
  deploy)
    do_build
    for t in "${TARGETS[@]}"; do
      do_deploy_one "$t"
    done
    ;;
  run)
    do_build
    for t in "${TARGETS[@]}"; do
      do_deploy_one "$t"
      do_run_one "$t"
    done
    ;;
  logs)
    for t in "${TARGETS[@]}"; do
      is_allowed_or_usb "$t"
      echo "=== Recent FVM hilog on $t ==="
      hdc -t "$t" shell "hilog -x | grep -E 'FVM_|fvm_native' | tail -n 60"
    done
    ;;
  *)
    usage
    ;;
esac
