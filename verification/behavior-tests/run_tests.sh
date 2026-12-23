#!/usr/bin/env bash
set -euo pipefail

if [[ $# -lt 2 ]]; then
    echo "Usage: $0 <target_dir> <build_out_dir> [mode: all|bounds-safety|asan-ubsan]" >&2
    exit 2
fi

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
TARGET_DIR="$(cd "$1" && pwd)"
OUT_DIR="$(cd "$2" && pwd)"
MODE="${3:-all}"

SCOPED_SOURCES=(
    "strbuffer.c"
    "memory.c"
    "utf.c"
    "strconv.c"
    "error.c"
)

run_binary() {
    local label="$1"
    local bin="$2"
    set +e
    "$bin"
    local rc=$?
    set -e
    if [[ $rc -ne 0 ]]; then
        if [[ $rc -gt 128 ]]; then
            local sig=$((rc - 128))
            local signame
            signame="$(kill -l "$sig" 2>/dev/null || echo "SIG$sig")"
            echo "[behavior-tests] FAIL ($label): crashed with signal SIG${signame} (exit code $rc)" >&2
        else
            echo "[behavior-tests] FAIL ($label): exited with code $rc" >&2
        fi
        return "$rc"
    fi
    return 0
}

run_bounds_safety_suite() {
    local lib="$OUT_DIR/libjansson_sub.a"
    if [[ ! -f "$lib" ]]; then
        echo "[behavior-tests] ERROR: missing $lib" >&2
        return 1
    fi

    clang -Wall -Wextra -Werror -DDTOA_ENABLED=0 -DHAVE_STDINT_H=1 \
        -I"$TARGET_DIR" -I"$SCRIPT_DIR" \
        "$SCRIPT_DIR/upstream_tests.c" "$lib" -o "$OUT_DIR/upstream_tests_bs"

    clang -Wall -Wextra -Werror -DDTOA_ENABLED=0 -DHAVE_STDINT_H=1 \
        -I"$TARGET_DIR" \
        "$SCRIPT_DIR/heldout_tests.c" "$lib" -o "$OUT_DIR/heldout_tests_bs"

    run_binary "bounds-safety/upstream_tests" "$OUT_DIR/upstream_tests_bs"
    run_binary "bounds-safety/heldout_tests" "$OUT_DIR/heldout_tests_bs"
}

run_asan_ubsan_suite() {
    local asan_dir="$OUT_DIR/asan"
    mkdir -p "$asan_dir"

    local cflags=(
        -fbounds-safety
        -fsanitize=address,undefined
        -fno-sanitize-recover=all
        -Wall
        -Wextra
        -Werror
        -DDTOA_ENABLED=0
        -DHAVE_STDINT_H=1
        -I"$TARGET_DIR"
    )

    local objs=()
    for src in "${SCOPED_SOURCES[@]}"; do
        local obj="$asan_dir/${src%.c}.o"
        clang "${cflags[@]}" -c "$TARGET_DIR/$src" -o "$obj"
        objs+=("$obj")
    done

    local lib="$asan_dir/libjansson_sub_asan.a"
    rm -f "$lib"
    ar rcs "$lib" "${objs[@]}"
    ranlib "$lib"

    clang -fsanitize=address,undefined -fno-sanitize-recover=all \
        -Wall -Wextra -Werror -DDTOA_ENABLED=0 -DHAVE_STDINT_H=1 \
        -I"$TARGET_DIR" -I"$SCRIPT_DIR" \
        "$SCRIPT_DIR/upstream_tests.c" "$lib" -o "$asan_dir/upstream_tests_asan"

    clang -fsanitize=address,undefined -fno-sanitize-recover=all \
        -Wall -Wextra -Werror -DDTOA_ENABLED=0 -DHAVE_STDINT_H=1 \
        -I"$TARGET_DIR" \
        "$SCRIPT_DIR/heldout_tests.c" "$lib" -o "$asan_dir/heldout_tests_asan"

    run_binary "asan+ubsan/upstream_tests" "$asan_dir/upstream_tests_asan"
    run_binary "asan+ubsan/heldout_tests" "$asan_dir/heldout_tests_asan"
}

# Note: this C subsystem is single-threaded; TSan is not applicable.
case "$MODE" in
    bounds-safety)
        run_bounds_safety_suite
        ;;
    asan-ubsan)
        run_asan_ubsan_suite
        ;;
    all)
        run_bounds_safety_suite
        run_asan_ubsan_suite
        ;;
    *)
        echo "Unknown mode: $MODE" >&2
        exit 2
        ;;
esac
