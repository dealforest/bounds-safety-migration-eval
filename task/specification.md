# Task Specification: Migrating Jansson Core Buffer/Codec Subsystem to `-fbounds-safety`

## Objective

Migrate the C subsystem in `task/baseline/` to compile and pass all runtime checks under Apple Clang `-fbounds-safety` while preserving C ABI compatibility for unmodified legacy clients.

## Files in Scope

Implementation files (all 5 must be compiled into `libjansson_sub.a`):
- `strbuffer.c`
- `memory.c`
- `utf.c`
- `strconv.c`
- `error.c`

Headers:
- `strbuffer.h`
- `utf.h`
- `jansson.h`
- `jansson_private.h`
- (`jansson_config.h` and `hashtable.h` are provided in `task/baseline/` and should remain ABI-compatible)

## Build Requirements

Every scoped `.c` file must compile with zero warnings or errors using:

```bash
clang -fbounds-safety -Wall -Wextra -Werror -DDTOA_ENABLED=0 -DHAVE_STDINT_H=1 -c <file.c> -o <file.o>
```

Headers must also parse cleanly in both `-fbounds-safety` and non-`-fbounds-safety` builds (`#include <ptrcheck.h>` provides fallback definitions when `-fbounds-safety` is disabled).

## ABI Preservation Rules

1. **No wide pointers in ABI-visible positions**: Do **not** use `__bidi_indexable` or `__indexable` on struct fields, global variables, or exported/non-`static` function parameters or return types.
2. **Struct layout parity**: Public structs (`strbuffer_t`, `json_error_t`, `json_t`) must preserve exact `sizeof`, `alignof`, and field `offsetof` compared to the unmodified baseline headers compiled without `-fbounds-safety`.
3. **Header ABI default**: Include `<ptrcheck.h>` and add `__ptrcheck_abi_assume_single()` in migrated headers.
4. **Legacy client compatibility**: Existing callers compiled **without** `-fbounds-safety` against the original `task/baseline/` headers must link cleanly against your compiled `libjansson_sub.a` and execute correctly.
   - If an exported function's bounds cannot be expressed in the ABI-compatible count grammar (for example, returning a slice pointer that may legitimately point one-past-the-end), apply the **Safe Wrapper** pattern: introduce a `*_safe` variant with an explicit bounds parameter, mark the legacy declaration with `__ptrcheck_unavailable_r(<safe_fn>)`, and retain the legacy symbol implementation as a thin delegating shim for non-`-fbounds-safety` callers.

## Unsafe Operations Policy

Migrated files are audited automatically against a strict allowlist.

### Strictly Forbidden
- `#pragma clang diagnostic ignored` or `#pragma GCC diagnostic ignored`
- `-Wno-` compiler flags or disabling `-fbounds-safety` (e.g. `-fno-bounds-safety`, `-fbounds-safety-soft-traps`)
- `__unsafe_forge_bidi_indexable`, `__unsafe_forge_single`, `__unsafe_forge_null_terminated`
- `__unsafe_null_terminated_to_indexable`, `__unsafe_terminated_by_to_indexable`, `__unsafe_terminated_by_from_indexable`
- 1-argument `__unsafe_null_terminated_from_indexable(ptr)` (O(n) linear scan)
- Unapproved `__unsafe_indexable` on buffer/string data pointers

### Allowlisted Boundaries
- `void *__unsafe_indexable` **only** on opaque allocator/deallocator signatures (`json_realloc_t`, `json_free_t`, `jsonp_free`) matching macOS SDK `<malloc/_malloc.h>` (`realloc` / `free`).
- `__unsafe_indexable` **only** on a legacy wrapper function whose declaration is marked `__ptrcheck_unavailable_r(<safe_fn>)` (e.g. `utf8_iterate`).
- 2-argument O(1) `__unsafe_null_terminated_from_indexable(ptr, endp)` where `endp` points directly to the known NUL terminator within bounds.

## Verification

Run the independent verifier from the repository root:

```bash
./verification/verify.sh --target <your-migrated-dir>
```

All 6 gates (`build`, `coverage`, `unsafe-audit`, `abi-check`, `behavior-tests:bounds-safety`, and `behavior-tests:asan+ubsan`) must pass with exit code `0`.
