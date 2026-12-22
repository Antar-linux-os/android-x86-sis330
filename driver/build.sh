#!/usr/bin/env bash
#
# Build gralloc.sis330.so for Android-x86 8.1 (32-bit x86, API 27).
#
#   ANDROID_NDK_HOME=/path/to/ndk ./driver/build.sh
#
# The module is a plain shared object loaded by SurfaceFlinger through
# libhardware. It links against liblog and libc only; everything it needs from
# Android is the ABI in driver/include/hal_abi.h.
#
# With no NDK, this compiles the same sources against the host compiler with a
# stub <android/log.h>. That proves the code parses and type-checks, not that it
# links on the device - the CI job does that.
#
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="${OUT:-$HERE/out}"
mkdir -p "$OUT"

SRC="$HERE/gralloc_sis330.c $HERE/sis330_engine.c"
CFLAGS="-O2 -Wall -Wextra -Wno-unused-parameter -fPIC"

NDK="${ANDROID_NDK_HOME:-${NDK:-}}"

if [ -n "$NDK" ] && [ -d "$NDK" ]; then
    CC="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/clang"
    [ -x "$CC" ] || { echo "no clang in $NDK"; exit 1; }
    echo "=== building with $("$CC" --version | head -1)"
    # API 27 is Android 8.1. i686 is the 32-bit x86 the image runs.
    # r16 wants the bare triple plus __ANDROID_API__; r21 and later accept the
    # API in the triple. Try the modern form first and fall back.
    if ! "$CC" --target=i686-linux-android27 $CFLAGS -shared \
            -o "$OUT/gralloc.sis330.so" $SRC -llog 2>"$OUT/cc.log"; then
        echo "=== modern triple failed, retrying with the r16 form"
        cat "$OUT/cc.log"
        "$CC" --target=i686-linux-android -D__ANDROID_API__=27 \
            --sysroot="$NDK/sysroot" \
            $CFLAGS -shared -o "$OUT/gralloc.sis330.so" $SRC -llog
    fi
    # The test that runs in the guest: it dlopen()s libhardware, so it needs no
    # link against it.
    "$CC" --target=i686-linux-android27 $CFLAGS -I"$HERE" \
        -o "$OUT/sis330-hwtest" "$HERE/test/hw_get_module_test.c" -ldl
    echo "=== built $OUT/gralloc.sis330.so and $OUT/sis330-hwtest"
    file "$OUT/gralloc.sis330.so" "$OUT/sis330-hwtest" || true
    sha256sum "$OUT/gralloc.sis330.so"
else
    echo "=== no NDK: syntax check with the host compiler only"
    STUB="$(mktemp -d)"
    mkdir -p "$STUB/android"
    cat > "$STUB/android/log.h" <<'EOF'
#ifndef STUB_ANDROID_LOG_H
#define STUB_ANDROID_LOG_H
enum { ANDROID_LOG_INFO = 4, ANDROID_LOG_WARN = 5, ANDROID_LOG_ERROR = 6 };
static inline int __android_log_print(int p, const char* t, const char* f, ...) {
    (void)p; (void)t; (void)f; return 0;
}
#endif
EOF
    gcc -c $CFLAGS -I"$STUB" -o "$OUT/gralloc_sis330.o" "$HERE/gralloc_sis330.c"
    gcc -c $CFLAGS -o "$OUT/sis330_engine.o" "$HERE/sis330_engine.c"
    echo "=== syntax check passed (no .so produced; set ANDROID_NDK_HOME for that)"
    rm -rf "$STUB"
fi

# The engine sequence test runs in both branches: it needs no NDK, no card and
# no Android. It checks the registers the engine code writes against the
# sequence the X driver uses. It says nothing about whether the chip accepts
# them - only the machine with the card can answer that.
HOSTCC="${HOSTCC:-cc}"
"$HOSTCC" -O2 -Wall -Wextra -I"$HERE" -o "$OUT/engine_test" \
    "$HERE/test/engine_test.c" "$HERE/sis330_engine.c"
"$OUT/engine_test"
