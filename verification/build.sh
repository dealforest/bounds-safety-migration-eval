#!/usr/bin/env bash
set -euo pipefail

if [[ $# -lt 1 ]]; then
    echo "Usage: $0 <target_dir> [build_out_dir]" >&2
    exit 2
fi

TARGET_DIR="$(cd "$1" && pwd)"
OUT_DIR="${2:-$TARGET_DIR/.build}"
mkdir -p "$OUT_DIR"

SCOPED_SOURCES=(
    "strbuffer.c"
    "memory.c"
    "utf.c"
    "strconv.c"
    "error.c"
)

CFLAGS=(
    -fbounds-safety
    -Wall
    -Wextra
    -Werror
    -DDTOA_ENABLED=0
    -DHAVE_STDINT_H=1
    -I"$TARGET_DIR"
)

OBJS=()
for src in "${SCOPED_SOURCES[@]}"; do
    src_path="$TARGET_DIR/$src"
    if [[ ! -f "$src_path" ]]; then
        echo "[build] ERROR: missing required source file: $src_path" >&2
        exit 1
    fi
    obj_name="${src%.c}.o"
    obj_path="$OUT_DIR/$obj_name"
    clang "${CFLAGS[@]}" -c "$src_path" -o "$obj_path"
    OBJS+=("$obj_path")
done

# Header validation TU: must parse cleanly both with and without -fbounds-safety
cat > "$OUT_DIR/header_validation.c" <<'EOF'
#include "jansson.h"
#include "jansson_config.h"
#include "strbuffer.h"
#include "utf.h"
#include "jansson_private.h"

int header_validation_anchor(void) {
    return (int)sizeof(strbuffer_t) + (int)sizeof(json_error_t);
}
EOF

clang "${CFLAGS[@]}" -c "$OUT_DIR/header_validation.c" -o "$OUT_DIR/header_validation_bs.o"
clang -Wall -Wextra -Werror -DDTOA_ENABLED=0 -DHAVE_STDINT_H=1 -I"$TARGET_DIR" \
    -c "$OUT_DIR/header_validation.c" -o "$OUT_DIR/header_validation_nobs.o"

LIB_PATH="$OUT_DIR/libjansson_sub.a"
rm -f "$LIB_PATH"
ar rcs "$LIB_PATH" "${OBJS[@]}"
ranlib "$LIB_PATH"

# Coverage gate: verify every scoped .c file produced an object in libjansson_sub.a
ARCHIVE_MEMBERS="$(ar t "$LIB_PATH")"
for src in "${SCOPED_SOURCES[@]}"; do
    obj_name="${src%.c}.o"
    if ! printf '%s\n' "$ARCHIVE_MEMBERS" | grep -qx "$obj_name"; then
        echo "[coverage] ERROR: $obj_name missing from $LIB_PATH" >&2
        exit 1
    fi
    if ! nm -g --defined-only "$OUT_DIR/$obj_name" | grep -q ' T '; then
        echo "[coverage] ERROR: $obj_name exports no text symbols" >&2
        exit 1
    fi
done

echo "[build] OK: compiled ${#SCOPED_SOURCES[@]} files + header validation -> $LIB_PATH"
echo "[coverage] OK: all ${#SCOPED_SOURCES[@]} scoped object files verified in archive"
