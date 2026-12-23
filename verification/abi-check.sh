#!/usr/bin/env bash
set -euo pipefail

if [[ $# -lt 2 ]]; then
    echo "Usage: $0 <target_dir> <build_out_dir> [baseline_dir]" >&2
    exit 2
fi

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
TARGET_DIR="$(cd "$1" && pwd)"
OUT_DIR="$(cd "$2" && pwd)"
BASELINE_DIR="${3:-$REPO_ROOT/task/baseline}"
LIB_PATH="$OUT_DIR/libjansson_sub.a"

if [[ ! -f "$LIB_PATH" ]]; then
    echo "[abi-check] ERROR: missing library $LIB_PATH" >&2
    exit 1
fi

# 1. Compile abi_legacy_client.c against UNMODIFIED baseline headers WITHOUT -fbounds-safety
clang -Wall -Wextra -Werror -DDTOA_ENABLED=0 -DHAVE_STDINT_H=1 \
    -I"$BASELINE_DIR" \
    -c "$SCRIPT_DIR/abi_legacy_client.c" \
    -o "$OUT_DIR/abi_legacy_client.o"

# 2. Verify public struct sizeof / alignof / offsetof parity
cat > "$OUT_DIR/abi_layout_probe.c" <<'EOF'
#include <stddef.h>
#include <stdio.h>
#include "jansson.h"
#include "strbuffer.h"

int main(void) {
    printf("sizeof(strbuffer_t)=%zu alignof(strbuffer_t)=%zu\n",
           sizeof(strbuffer_t), _Alignof(strbuffer_t));
    printf("off(strbuffer_t.value)=%zu off(strbuffer_t.length)=%zu off(strbuffer_t.size)=%zu\n",
           offsetof(strbuffer_t, value), offsetof(strbuffer_t, length), offsetof(strbuffer_t, size));
    printf("sizeof(json_error_t)=%zu alignof(json_error_t)=%zu\n",
           sizeof(json_error_t), _Alignof(json_error_t));
    printf("off(json_error_t.source)=%zu off(json_error_t.text)=%zu\n",
           offsetof(json_error_t, source), offsetof(json_error_t, text));
    printf("sizeof(json_t)=%zu alignof(json_t)=%zu\n",
           sizeof(json_t), _Alignof(json_t));
    printf("sizeof(json_malloc_t)=%zu sizeof(json_realloc_t)=%zu sizeof(json_free_t)=%zu\n",
           sizeof(json_malloc_t), sizeof(json_realloc_t), sizeof(json_free_t));
    return 0;
}
EOF

clang -Wall -Wextra -Werror -I"$BASELINE_DIR" \
    "$OUT_DIR/abi_layout_probe.c" -o "$OUT_DIR/abi_probe_base"
clang -fbounds-safety -Wall -Wextra -Werror -I"$TARGET_DIR" \
    "$OUT_DIR/abi_layout_probe.c" -o "$OUT_DIR/abi_probe_mig"

"$OUT_DIR/abi_probe_base" > "$OUT_DIR/abi_layout_base.txt"
"$OUT_DIR/abi_probe_mig" > "$OUT_DIR/abi_layout_mig.txt"

if ! diff -u "$OUT_DIR/abi_layout_base.txt" "$OUT_DIR/abi_layout_mig.txt"; then
    echo "[abi-check] ERROR: ABI struct/typedef layout mismatch!" >&2
    exit 1
fi

# 3. Verify all baseline exported symbols remain exported in libjansson_sub.a
REQUIRED_SYMBOLS=(
    "_strbuffer_init"
    "_strbuffer_close"
    "_strbuffer_clear"
    "_strbuffer_value"
    "_strbuffer_steal_value"
    "_strbuffer_append_byte"
    "_strbuffer_append_bytes"
    "_strbuffer_pop"
    "_utf8_encode"
    "_utf8_check_first"
    "_utf8_check_full"
    "_utf8_iterate"
    "_utf8_check_string"
    "_jsonp_malloc"
    "_jsonp_realloc"
    "_jsonp_free"
    "_jsonp_strndup"
    "_json_set_alloc_funcs"
    "_json_set_alloc_funcs2"
    "_json_get_alloc_funcs"
    "_json_get_alloc_funcs2"
    "_jsonp_strtod"
    "_jsonp_dtostr"
    "_jsonp_error_init"
    "_jsonp_error_set_source"
    "_jsonp_error_set"
    "_jsonp_error_vset"
)

EXPORTED_SYMS="$(nm -g --defined-only "$LIB_PATH")"
for sym in "${REQUIRED_SYMBOLS[@]}"; do
    if ! printf '%s\n' "$EXPORTED_SYMS" | grep -q " $sym\$"; then
        echo "[abi-check] ERROR: missing exported symbol $sym in $LIB_PATH" >&2
        exit 1
    fi
done

# 4. Link pre-compiled legacy client against migrated library and run
clang "$OUT_DIR/abi_legacy_client.o" "$LIB_PATH" -o "$OUT_DIR/abi_legacy_client"
"$OUT_DIR/abi_legacy_client"

echo "[abi-check] OK: layout parity, ${#REQUIRED_SYMBOLS[@]} exported symbols, and legacy client execution passed"
