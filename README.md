# bounds-safety-migration-eval

A reproducible pilot evaluation benchmark for migrating a genuine, permissively licensed multi-file C library subsystem (`akheron/jansson`, MIT License) to Apple Clang `-fbounds-safety`.

## Goals & Design

This repository evaluates whether a system or model can migrate multi-file C code to `-fbounds-safety` **without** breaking C ABI compatibility, **without** bypassing bounds safety via unapproved unsafe casts/pragmas, and **with** semantically accurate pointer-bound contracts across translation units (notably distinguishing buffer *used length* from *allocated capacity*).

### Evaluation Gates (`verification/verify.sh`)

`verification/verify.sh` evaluates either a `--patch <file>` (applied to a fresh isolated copy of `task/baseline/`) or a `--target <dir>` through 6 independent gates:

1. **Build (`build.sh`)**: Compiles all 5 scoped `.c` files and a header-validation translation unit using Apple Clang `-fbounds-safety -Wall -Wextra -Werror` and archives `libjansson_sub.a`.
2. **Coverage (`build.sh`)**: Verifies every scoped `.c` file (`strbuffer.c`, `memory.c`, `utf.c`, `strconv.c`, `error.c`) was compiled into an object file and archived into `libjansson_sub.a`.
3. **Unsafe Audit (`unsafe-audit.py`)**: Audits migrated C sources/headers against a strict allowlist (forbids `#pragma clang diagnostic ignored`, `-Wno-`, disabling `-fbounds-safety`, `__unsafe_forge_*`, 1-arg linear-scan `__unsafe_null_terminated_from_indexable`, and unapproved `__unsafe_indexable`).
4. **ABI Preservation (`abi-check.sh`)**:
   - Compiles `abi_legacy_client.c` against **unmodified** `task/baseline/` headers **without** `-fbounds-safety`.
   - Verifies public struct layout (`sizeof`, `alignof`, `offsetof`) parity between baseline non-bounds-safety and migrated `-fbounds-safety` headers, plus exported symbol preservation (`nm`).
   - Links the pre-compiled legacy client object against the migrated `libjansson_sub.a` and executes it.
5. **Behavior Tests — `-fbounds-safety` (`behavior-tests/run_tests.sh`)**: Compiles and runs upstream behavioral tests (`upstream_tests.c`) and held-out boundary/growth/realloc tests (`heldout_tests.c`) linked against the `-fbounds-safety` library.
6. **Behavior Tests — ASan + UBSan (`behavior-tests/run_tests.sh`)**: Rebuilds the migrated library and test binaries with `-fbounds-safety -fsanitize=address,undefined -fno-sanitize-recover=all` and runs all tests. *(Single-threaded C subsystem; ThreadSanitizer is not applicable.)*

## Repository Layout

```text
bounds-safety-migration-eval/
├── README.md
├── LICENSE                          # MIT license for evaluation harness and scripts
├── toolchain.md                     # Exact pinned Apple Clang / Xcode / macOS SDK details
├── task/
│   ├── UPSTREAM.md                  # Upstream repo, pinned commit SHA, license, scoped files
│   ├── specification.md             # Self-contained task prompt for model evaluation
│   └── baseline/                    # Unmodified upstream C sources, headers, LICENSE, baseline tests
├── verification/
│   ├── verify.sh                    # Top-level independent 6-gate verifier (JSON + summary)
│   ├── build.sh                     # -fbounds-safety -Wall -Wextra -Werror build + coverage check
│   ├── unsafe-audit.py              # Strict allowlist audit for unsafe operations
│   ├── abi-check.sh                 # Legacy header compilation, struct layout & nm check, link+run
│   ├── abi_legacy_client.c          # Legacy client compiled against baseline headers without -fbounds-safety
│   └── behavior-tests/
│       ├── upstream_tests.c         # Upstream behavioral tests for the 5-file subsystem
│       ├── heldout_tests.c          # Held-out growth, capacity, realloc, and edge-case tests
│       └── run_tests.sh             # Runs tests under -fbounds-safety and ASan+UBSan
├── reference/
│   ├── migration.patch              # Verified gold migration patch (passes all 6 gates)
│   └── decoy-wrong-bound.patch      # Verified decoy patch (compiles clean, passes audit/ABI, traps at runtime)
└── results/
    └── .gitkeep                     # Reserved for baseline model evaluation results
```

## Quickstart

Verify the gold reference migration:

```bash
./verification/verify.sh --patch reference/migration.patch
```

Verify the wrong-bound decoy fails at runtime with a bounds trap:

```bash
./verification/verify.sh --patch reference/decoy-wrong-bound.patch
```

## Results

Baseline model evaluation results will be recorded under `results/` in the next isolated evaluation stage.
