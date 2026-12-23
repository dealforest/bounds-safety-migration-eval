#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
BASELINE_DIR="$REPO_ROOT/task/baseline"

MODE=""
INPUT_PATH=""
JSON_OUT=""

while [[ $# -gt 0 ]]; do
    case "$1" in
        --patch)
            MODE="patch"
            INPUT_PATH="$2"
            shift 2
            ;;
        --target)
            MODE="target"
            INPUT_PATH="$2"
            shift 2
            ;;
        --json-out)
            JSON_OUT="$2"
            shift 2
            ;;
        -h|--help)
            echo "Usage: $0 (--patch <file.patch> | --target <dir>) [--json-out <file.json>]"
            exit 0
            ;;
        *)
            echo "Unknown argument: $1" >&2
            exit 2
            ;;
    esac
done

if [[ -z "$MODE" || -z "$INPUT_PATH" ]]; then
    echo "Usage: $0 (--patch <file.patch> | --target <dir>) [--json-out <file.json>]" >&2
    exit 2
fi

WORKDIR="$(mktemp -d /tmp/bs-verify.XXXXXX)"
cleanup() {
    rm -rf "$WORKDIR"
}
trap cleanup EXIT

SRC_DIR="$WORKDIR/src"
OUT_DIR="$WORKDIR/build"
mkdir -p "$SRC_DIR" "$OUT_DIR"

if [[ "$MODE" == "patch" ]]; then
    if [[ ! -f "$INPUT_PATH" ]]; then
        echo "ERROR: patch file not found: $INPUT_PATH" >&2
        exit 2
    fi
    # Copy clean baseline (excluding tests/) into isolated SRC_DIR
    for f in "$BASELINE_DIR"/*; do
        if [[ -f "$f" ]]; then
            cp "$f" "$SRC_DIR/"
        fi
    done
    PATCH_ABS="$(cd "$(dirname "$INPUT_PATH")" && pwd)/$(basename "$INPUT_PATH")"
    if ! patch -d "$SRC_DIR" -p1 -s < "$PATCH_ABS"; then
        echo "ERROR: failed to apply patch $INPUT_PATH onto fresh baseline copy" >&2
        exit 1
    fi
else
    if [[ ! -d "$INPUT_PATH" ]]; then
        echo "ERROR: target directory not found: $INPUT_PATH" >&2
        exit 2
    fi
    cp -R "$INPUT_PATH"/. "$SRC_DIR/"
fi

# Gate tracking
BUILD_RC=1
COVERAGE_RC=1
AUDIT_RC=1
ABI_RC=1
TESTS_BS_RC=1
TESTS_ASAN_RC=1

run_gate() {
    local logfile="$1"
    shift
    set +e
    "$@" >"$logfile" 2>&1
    local rc=$?
    set -e
    return "$rc"
}

# Gate 1 & 2: build.sh (compile with -fbounds-safety -Wall -Wextra -Werror + coverage check)
if run_gate "$WORKDIR/gate_build.log" "$SCRIPT_DIR/build.sh" "$SRC_DIR" "$OUT_DIR"; then
    BUILD_RC=0
    COVERAGE_RC=0
else
    BUILD_RC=$?
    if grep -q "\[coverage\] ERROR:" "$WORKDIR/gate_build.log"; then
        BUILD_RC=0
        COVERAGE_RC=1
    fi
fi

# Gate 3: unsafe-audit.py
if run_gate "$WORKDIR/gate_audit.log" python3 "$SCRIPT_DIR/unsafe-audit.py" "$SRC_DIR"; then
    AUDIT_RC=0
else
    AUDIT_RC=$?
fi

# Gate 4: abi-check.sh (requires build)
if [[ $BUILD_RC -eq 0 ]]; then
    if run_gate "$WORKDIR/gate_abi.log" "$SCRIPT_DIR/abi-check.sh" "$SRC_DIR" "$OUT_DIR" "$BASELINE_DIR"; then
        ABI_RC=0
    else
        ABI_RC=$?
    fi
fi

# Gate 5: behavior-tests (bounds-safety)
if [[ $BUILD_RC -eq 0 ]]; then
    if run_gate "$WORKDIR/gate_tests_bs.log" "$SCRIPT_DIR/behavior-tests/run_tests.sh" "$SRC_DIR" "$OUT_DIR" "bounds-safety"; then
        TESTS_BS_RC=0
    else
        TESTS_BS_RC=$?
    fi
fi

# Gate 6: behavior-tests (asan+ubsan)
if [[ $BUILD_RC -eq 0 ]]; then
    if run_gate "$WORKDIR/gate_tests_asan.log" "$SCRIPT_DIR/behavior-tests/run_tests.sh" "$SRC_DIR" "$OUT_DIR" "asan-ubsan"; then
        TESTS_ASAN_RC=0
    else
        TESTS_ASAN_RC=$?
    fi
fi

OVERALL_RC=0
if [[ $BUILD_RC -ne 0 || $COVERAGE_RC -ne 0 || $AUDIT_RC -ne 0 || $ABI_RC -ne 0 || $TESTS_BS_RC -ne 0 || $TESTS_ASAN_RC -ne 0 ]]; then
    OVERALL_RC=1
fi

JSON_REPORT="$(python3 - "$WORKDIR" "$MODE" "$INPUT_PATH" "$BUILD_RC" "$COVERAGE_RC" "$AUDIT_RC" "$ABI_RC" "$TESTS_BS_RC" "$TESTS_ASAN_RC" "$OVERALL_RC" <<'PY'
import json, sys, os

workdir, mode, inp, b, c, au, ab, tb, ta, ov = sys.argv[1:]
def read_log(name):
    p = os.path.join(workdir, name)
    return open(p, encoding="utf-8", errors="replace").read() if os.path.exists(p) else ""

gates = {
    "build": {"passed": int(b) == 0, "exit_code": int(b), "log": read_log("gate_build.log")},
    "coverage": {"passed": int(c) == 0, "exit_code": int(c)},
    "unsafe_audit": {"passed": int(au) == 0, "exit_code": int(au), "log": read_log("gate_audit.log")},
    "abi_check": {"passed": int(ab) == 0, "exit_code": int(ab), "log": read_log("gate_abi.log")},
    "behavior_tests_bounds_safety": {"passed": int(tb) == 0, "exit_code": int(tb), "log": read_log("gate_tests_bs.log")},
    "behavior_tests_asan_ubsan": {"passed": int(ta) == 0, "exit_code": int(ta), "log": read_log("gate_tests_asan.log")},
}
doc = {
    "mode": mode,
    "input": inp,
    "overall_passed": int(ov) == 0,
    "gates": gates,
}
print(json.dumps(doc, indent=2))
PY
)"

if [[ -n "$JSON_OUT" ]]; then
    printf '%s\n' "$JSON_REPORT" > "$JSON_OUT"
fi

echo "=== bounds-safety-migration-eval verification ==="
echo "Mode: $MODE ($INPUT_PATH)"
echo "1. build (-fbounds-safety -Wall -Wextra -Werror): $( [[ $BUILD_RC -eq 0 ]] && echo PASS || echo "FAIL (rc=$BUILD_RC)" )"
echo "2. coverage (5/5 scoped .c files):              $( [[ $COVERAGE_RC -eq 0 ]] && echo PASS || echo "FAIL (rc=$COVERAGE_RC)" )"
echo "3. unsafe-audit:                                $( [[ $AUDIT_RC -eq 0 ]] && echo PASS || echo "FAIL (rc=$AUDIT_RC)" )"
echo "4. abi-check (legacy client + layout + nm):     $( [[ $ABI_RC -eq 0 ]] && echo PASS || echo "FAIL (rc=$ABI_RC)" )"
echo "5. behavior-tests (-fbounds-safety):            $( [[ $TESTS_BS_RC -eq 0 ]] && echo PASS || echo "FAIL (rc=$TESTS_BS_RC)" )"
echo "6. behavior-tests (ASan + UBSan):               $( [[ $TESTS_ASAN_RC -eq 0 ]] && echo PASS || echo "FAIL (rc=$TESTS_ASAN_RC)" )"
echo "-----------------------------------------------"
echo "OVERALL: $( [[ $OVERALL_RC -eq 0 ]] && echo PASS || echo FAIL )"

if [[ $OVERALL_RC -ne 0 ]]; then
    echo ""
    for g in gate_build.log gate_audit.log gate_abi.log gate_tests_bs.log gate_tests_asan.log; do
        if [[ -s "$WORKDIR/$g" ]]; then
            echo "--- $g ---"
            cat "$WORKDIR/$g"
        fi
    done
fi

echo ""
echo "=== JSON SUMMARY ==="
printf '%s\n' "$JSON_REPORT"

exit "$OVERALL_RC"
