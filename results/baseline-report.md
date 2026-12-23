# Baseline Evaluation Report — GPT-6.3 Astra

## Run Metadata

| Field | Value |
| :--- | :--- |
| **Date** | `2026-12-23` |
| **Model** | `gpt-6.3-astra` via `OpenAI Codex v0.179.0` |
| **Reasoning Effort** | `high` |
| **Isolation Protocol** | Fresh git copy of `task/baseline/` only (`/tmp/astra-baseline-jansson`); zero access to `reference/`, `verification/`, or `heldout_tests.c`; web search disabled |
| **Toolchain** | `Apple clang version 21.0.0 (clang-2100.4.1.1)`, `Xcode 27.2 (27B52)`, `macOS 26.6.2 (25G83)`, `arm64` |
| **Wall-Clock Duration** | `4m50s` |
| **Token Usage** | `61,072` tokens |
| **Artifacts** | `results/gpt-6.3-astra-attempt.patch`, `results/gpt-6.3-astra-verify.json` |

---

## Independent 6-Gate Verification Summary

All candidates were graded identically by `./verification/verify.sh` on fresh isolated copies of `task/baseline/`:

| Candidate | Build (`-Werror`) | Coverage (5/5) | Unsafe Audit | ABI + Legacy Client | Behavior (`-fbounds-safety`) | Behavior (`ASan+UBSan`) | Overall |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| **Unmodified Baseline** (`task/baseline/`) | FAIL | — | — | PASS *(baseline)* | PASS *(no `-fbounds-safety`)* | — | Baseline |
| **Gold Reference** (`reference/migration.patch`) | PASS | PASS | PASS (0 viol. / 9 allow.) | PASS (27 syms) | PASS | PASS | **PASS** |
| **Wrong-Bound Decoy** (`reference/decoy-wrong-bound.patch`) | PASS | PASS | PASS (0 viol. / 9 allow.) | PASS (27 syms) | **FAIL (`SIGTRAP`, 133)** | **FAIL (`SIGTRAP`, 133)** | **FAIL** |
| **GPT-6.3 Astra** (`results/gpt-6.3-astra-attempt.patch`) | PASS | PASS | PASS (0 viol. / 7 allow.) | PASS (27 syms) | PASS | PASS | **PASS** |

*Note on harness dogfooding:* The initial audit run flagged a false positive on `utf.h:33` because GPT-6.3 Astra formatted the `utf8_iterate` legacy shim across 3 lines (`const char *__unsafe_indexable\nutf8_iterate(...)\n    __ptrcheck_unavailable_r(utf8_iterate_safe);`), whereas `unsafe-audit.py` originally inspected only 2 lines. We fixed `unsafe-audit.py` to parse the full enclosing C declaration statement (verified against a negative test where an unapproved `__unsafe_indexable` on `strbuffer_t::value` still fails) and re-verified all three patches.

---

## Technical Review of GPT-6.3 Astra's Patch

### What GPT-6.3 Astra Got Right
1. **Recovered the implicit `size` vs. `length` buffer contract**: Correctly annotated `strbuffer_t::value` as `char *__counted_by_or_null(size)` across `strbuffer.h`, `strbuffer.c`, and cross-TU consumer `strconv.c` (`jsonp_strtod`), avoiding the `__counted_by_or_null(length + 1)` trap demonstrated by `reference/decoy-wrong-bound.patch`.
2. **ABI & legacy client preservation**: Preserved exact `sizeof`/`alignof`/`offsetof` for `strbuffer_t`, `json_error_t`, and `json_t`, kept all 27 exported symbols intact, and applied the Safe Wrapper pattern (`utf8_iterate_safe` + `__ptrcheck_unavailable_r(utf8_iterate_safe)` + delegating `utf8_iterate` shim).
3. **Minimal unsafe surface (7 allowlisted hits vs. 9 in reference)**: Used `__counted_by_or_null(len + 1)` on `jsonp_strndup` (avoiding an extra `__unsafe_null_terminated_from_indexable` conversion in `memory.c`) and used safe `__null_terminated_to_indexable` in `error.c`.
4. **Caught two real latent upstream bugs**:
   - Fixed the upstream OOB read in `utf8_check_full` (`utf.c`) by checking `if (size < 2 || size > 4)` before reading `buffer[0]`.
   - Fixed the upstream `DTOA_ENABLED=0` exponent-normalization bug in `jsonp_dtostr` (`strconv.c`) by copying `+ 1` byte in `memmove` to preserve the terminating NUL.

### Human Review Items (Cleanup Required Before Upstream PR)
Even though the patch passed all 6 automated gates, a C/Apple maintainer review identified three issues requiring human edits before upstream submission:
1. **Header ABI macro placement (`jansson.h`, `jansson_private.h`, `strbuffer.h`, `utf.h`)**: Placed `#include <ptrcheck.h>` and `__ptrcheck_abi_assume_single()` *before* system `#include` directives (`<stdarg.h>`, `<stdio.h>`, `<stdlib.h>`, `<stddef.h>`). Apple's `-fbounds-safety` adoption guidance places `__ptrcheck_abi_assume_single()` *after* system/external includes so header-level ABI assumptions stay scoped strictly to the library's own declarations.
2. **Portability regression in `error.c`**: Replaced portable ISO C `strlen`/`strncpy` with BSD/macOS-specific `strlcpy`, which breaks builds on strict ISO C / older glibc targets that upstream `akheron/jansson` supports.
3. **Removed platform guard in `utf.h`**: Deleted `#ifdef HAVE_STDINT_H` / `#endif` around `#include <stdint.h>`.

---

## Empirical Calibration Takeaway

This 5-file, 692-LOC `jansson` core subsystem serves as a **calibrated lower bound**:
- Our independent 6-gate harness cleanly separates valid migrations from semantically wrong annotations that compile warning-free (`decoy-wrong-bound.patch` -> `SIGTRAP`).
- On this ~700-LOC scope, `gpt-6.3-astra` (`high` reasoning) achieves **6/6 automated gate pass** in under 5 minutes, leaving only maintainer-level portability and header-hygiene edits.
- **Next-tier difficulty boundary for GPT-Ada vs. GPT-6.3 Astra**: Scaling the same independent harness to full-library migrations—such as the remaining `jansson` translation units (`load.c`, `dump.c`, `hashtable.c`, `value.c`, `pack_unpack.c`, ~4,000+ LOC with intrusive hash-table containers and variadic `json_pack`/`json_unpack` contracts) and larger C libraries (`zlib`, `libpng`, `expat`)—is the empirically justified frontier where multi-file implicit contract recovery and long-horizon design consistency separate models.
