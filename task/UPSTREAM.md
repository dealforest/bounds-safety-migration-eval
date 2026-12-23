# Upstream Provenance

- **Upstream Repository**: `https://github.com/akheron/jansson`
- **Pinned Commit SHA**: `f45949628af4dedf148f3d806407f44eb17d8872` (Jansson 2.15.1+)
- **License**: MIT License (preserved verbatim in `task/baseline/LICENSE` and file headers)

## Scoped Subsystem

The benchmark targets Jansson's core string-buffer, allocator, UTF-8, numeric conversion, and error-formatting multi-file C subsystem (`DTOA_ENABLED=0`, excluding `src/dtoa.c` which carries a separate Lucent Technologies license).

### Implementation Files in Scope (5 `.c` files, 692 LOC total)

| File | LOC | Responsibility |
|---|---:|---|
| `strbuffer.c` | 95 | Growable string buffer (`strbuffer_t`: `value`, `length` used vs. `size` allocated) |
| `memory.c` | 103 | Pluggable allocator wrappers (`jsonp_malloc`, `jsonp_realloc`, `jsonp_free`, `jsonp_strndup`, `json_set_alloc_funcs*`) |
| `utf.c` | 159 | UTF-8 codec & validation (`utf8_encode`, `utf8_check_first`, `utf8_check_full`, `utf8_iterate`, `utf8_check_string`) |
| `strconv.c` | 276 | Locale-aware `strtod`/`snprintf` conversions (`jsonp_strtod` operating on `strbuffer_t`, `jsonp_dtostr`) |
| `error.c` | 59 | `json_error_t` initialization and bounded source/message formatting (`jsonp_error_*`) |

### Headers in Scope

| File | LOC | Notes |
|---|---:|---|
| `strbuffer.h` | 35 | Public/subsystem header defining `strbuffer_t` and `strbuffer_*` |
| `utf.h` | 28 | Subsystem header declaring `utf8_*` |
| `jansson.h` | 425 | Public Jansson header (`json_error_t`, `json_malloc_t`, `json_realloc_t`, `json_free_t`, `json_set_alloc_funcs*`) |
| `jansson_private.h` | 117 | Internal cross-TU declarations (`jsonp_malloc`, `jsonp_realloc`, `jsonp_free`, `jsonp_strndup`, `jsonp_strtod`, `jsonp_dtostr`, `jsonp_error_*`) |
| `jansson_config.h` | 47 | Generated from upstream `src/jansson_config.h.in` for macOS arm64 Clang (`JSON_INLINE=inline`, `JSON_INTEGER_IS_LONG_LONG=1`, `JSON_HAVE_ATOMIC_BUILTINS=1`, `JSON_HAVE_SYNC_BUILTINS=1`) |
| `hashtable.h` | 185 | Included unmodified by `jansson_private.h` |
