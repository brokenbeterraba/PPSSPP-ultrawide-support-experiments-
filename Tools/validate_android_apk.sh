#!/usr/bin/env bash
set -euo pipefail

APK_DIR="${1:?Usage: validate_android_apk.sh APK_DIR BUILD_VARIANT SDK_ROOT NDK_ROOT}"
VARIANT="${2:?Missing build variant}"
SDK_ROOT="${3:?Missing Android SDK root}"
NDK_ROOT="${4:?Missing Android NDK root}"

APKSIGNER="$(find "$SDK_ROOT/build-tools" -type f -name apksigner -perm -u+x 2>/dev/null | sort -V | tail -n 1)"
AAPT="$(find "$SDK_ROOT/build-tools" -type f -name aapt -perm -u+x 2>/dev/null | sort -V | tail -n 1)"
ZIPALIGN="$(find "$SDK_ROOT/build-tools" -type f -name zipalign -perm -u+x 2>/dev/null | sort -V | tail -n 1)"
READELF="$NDK_ROOT/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-readelf"

for tool in "$APKSIGNER" "$AAPT" "$ZIPALIGN" "$READELF"; do
  if [ -z "$tool" ] || [ ! -x "$tool" ]; then
    echo "::error::Required APK validation tool is missing: $tool"
    exit 1
  fi
done

case "$VARIANT" in
  VR*) EXPECTED_ABIS=(arm64-v8a) ;;
  Legacy*) EXPECTED_ABIS=(armeabi-v7a arm64-v8a) ;;
  *) EXPECTED_ABIS=(armeabi-v7a arm64-v8a x86_64) ;;
esac

shopt -s nullglob
APKS=("$APK_DIR"/*.apk)
if [ "${#APKS[@]}" -eq 0 ]; then
  echo "::error::No APK was found in $APK_DIR"
  exit 1
fi

for apk in "${APKS[@]}"; do
  echo "Validating APK: $apk"
  unzip -tq "$apk"
  "$APKSIGNER" verify --verbose "$apk" >/dev/null
  "$ZIPALIGN" -c -P 16 -v 4 "$apk" >/dev/null

  BADGING="$("$AAPT" dump badging "$apk")"
  grep -q "sdkVersion:'21'" <<< "$BADGING" || {
    echo "::error::APK does not declare minSdk 21: $apk"
    exit 1
  }

  case "$VARIANT" in
    VR*|Legacy*) EXPECTED_TARGET_SDK="29" ;;
    *) EXPECTED_TARGET_SDK="37" ;;
  esac
  grep -q "targetSdkVersion:'$EXPECTED_TARGET_SDK'" <<< "$BADGING" || {
    echo "::error::Unexpected targetSdk in $apk; expected $EXPECTED_TARGET_SDK"
    exit 1
  }

  case "$VARIANT" in
    VR*) EXPECTED_PACKAGE="org.ppsspp.ppssppvr" ;;
    Legacy*) EXPECTED_PACKAGE="org.ppsspp.ppsspplegacy" ;;
    *) EXPECTED_PACKAGE="org.ppsspp.ppsspp" ;;
  esac
  grep -Fq "name='$EXPECTED_PACKAGE'" <<< "$BADGING" || {
    echo "::error::Unexpected application ID in $apk; expected $EXPECTED_PACKAGE"
    exit 1
  }

  CONTENTS="$(unzip -Z1 "$apk")"
  for abi in "${EXPECTED_ABIS[@]}"; do
    JNI_PATH="lib/$abi/libppsspp_jni.so"
    CPP_PATH="lib/$abi/libc++_shared.so"
    grep -Fxq "$JNI_PATH" <<< "$CONTENTS" || {
      echo "::error::Missing native PPSSPP library for $abi in $apk"
      exit 1
    }
    grep -Fxq "$CPP_PATH" <<< "$CONTENTS" || {
      echo "::error::Missing shared C++ runtime for $abi in $apk"
      exit 1
    }

    ABI_LIBS="$(grep -E "^lib/$abi/[^/]+\\.so$" <<< "$CONTENTS" || true)"
    if [ -z "$ABI_LIBS" ]; then
      echo "::error::No native shared libraries were packaged for $abi in $apk"
      exit 1
    fi

    while IFS= read -r so_path; do
      ELF_FILE="$(mktemp)"
      unzip -p "$apk" "$so_path" > "$ELF_FILE"
      ELF_HEADER="$("$READELF" --file-header "$ELF_FILE")"

      if [ "$so_path" = "$JNI_PATH" ]; then
        case "$abi" in
          arm64-v8a) grep -Eq 'Machine:.*AArch64' <<< "$ELF_HEADER" ;;
          armeabi-v7a) grep -Eq 'Machine:.*ARM' <<< "$ELF_HEADER" ;;
          x86_64) grep -Eq 'Machine:.*X86-64' <<< "$ELF_HEADER" ;;
        esac || {
          echo "::error::ELF architecture mismatch for $abi in $apk"
          rm -f "$ELF_FILE"
          exit 1
        }
      fi

      # 64-bit Android native libraries must have 16 KiB-compatible PT_LOAD alignment.
      if [ "$abi" = "arm64-v8a" ] || [ "$abi" = "x86_64" ]; then
        LOAD_ALIGNMENTS="$("$READELF" --program-headers --wide "$ELF_FILE" | awk '$1 == "LOAD" { print $NF }')"
        if [ -z "$LOAD_ALIGNMENTS" ]; then
          echo "::error::No ELF LOAD segments found in $so_path"
          rm -f "$ELF_FILE"
          exit 1
        fi
        while IFS= read -r alignment; do
          hex="${alignment#0x}"
          if ! [[ "$hex" =~ ^[0-9a-fA-F]+$ ]]; then
            echo "::error::Invalid ELF segment alignment '$alignment' in $so_path"
            rm -f "$ELF_FILE"
            exit 1
          fi
          alignment_value=$((16#$hex))
          if [ "$alignment_value" -lt 16384 ]; then
            echo "::error::16 KiB page compatibility failure: $so_path has PT_LOAD alignment $alignment"
            rm -f "$ELF_FILE"
            exit 1
          fi
        done <<< "$LOAD_ALIGNMENTS"
      fi
      rm -f "$ELF_FILE"
    done <<< "$ABI_LIBS"
  done

  echo "APK integrity, signature, package ID, minSdk, native ABI libraries and ELF headers passed."
done

echo "Android APK validation passed for variant $VARIANT."
