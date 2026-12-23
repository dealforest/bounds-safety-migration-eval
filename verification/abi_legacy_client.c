/*
 * Legacy C ABI client compiled WITHOUT -fbounds-safety against unmodified
 * task/baseline/ headers, then linked against the migrated libjansson_sub.a.
 */

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "jansson.h"
#include "jansson_private.h"
#include "strbuffer.h"
#include "utf.h"

static int g_custom_calls = 0;

static void *legacy_malloc(size_t size) {
    g_custom_calls++;
    return malloc(size);
}

static void *legacy_realloc(void *ptr, size_t size) {
    g_custom_calls++;
    return realloc(ptr, size);
}

static void legacy_free(void *ptr) {
    g_custom_calls++;
    free(ptr);
}

int main(void) {
    strbuffer_t sb;
    char utfbuf[4];
    size_t utfsz = 0;
    int32_t cp = 0;
    const char *it;
    char dtbuf[32];
    json_error_t err;
    json_malloc_t mf = NULL;
    json_realloc_t rf = NULL;
    json_free_t ff = NULL;
    void *mem;
    char *dup;

    /* 1. strbuffer ABI surface (init / clear / value / close) */
    assert(strbuffer_init(&sb) == 0);
    assert(strcmp(strbuffer_value(&sb), "") == 0);
    strbuffer_clear(&sb);
    assert(strcmp(strbuffer_value(&sb), "") == 0);
    strbuffer_close(&sb);
    assert(sb.value == NULL && sb.size == 0 && sb.length == 0);

    /* 2. UTF-8 ABI surface including legacy utf8_iterate */
    assert(utf8_encode(0x20AC, utfbuf, &utfsz) == 0 && utfsz == 3);
    assert(utf8_check_first(utfbuf[0]) == 3);
    assert(utf8_check_full(utfbuf, utfsz, &cp) == 1 && cp == 0x20AC);
    it = utf8_iterate(utfbuf, utfsz, &cp);
    assert(it == utfbuf + 3 && cp == 0x20AC);
    assert(utf8_check_string(utfbuf, utfsz) == 1);

    /* 3. Memory allocator ABI surface */
    json_set_alloc_funcs2(legacy_malloc, legacy_realloc, legacy_free);
    json_get_alloc_funcs2(&mf, &rf, &ff);
    assert(mf == legacy_malloc && rf == legacy_realloc && ff == legacy_free);
    mem = jsonp_malloc(16);
    assert(mem != NULL);
    mem = jsonp_realloc(mem, 16, 32);
    assert(mem != NULL);
    jsonp_free(mem);
    dup = jsonp_strndup("abi", 3);
    assert(dup != NULL && strcmp(dup, "abi") == 0);
    jsonp_free(dup);
    assert(g_custom_calls >= 5);
    json_set_alloc_funcs2(malloc, realloc, free);

    /* 4. strconv & error ABI surface */
    assert(jsonp_dtostr(dtbuf, sizeof(dtbuf), 3.5, 0) > 0);
    assert(strcmp(dtbuf, "3.5") == 0);

    jsonp_error_init(&err, "legacy.json");
    jsonp_error_set(&err, 1, 2, 3, json_error_invalid_argument, "err %d", 7);
    assert(json_error_code(&err) == json_error_invalid_argument);
    assert(strcmp(err.text, "err 7") == 0);

    printf("abi_legacy_client: ALL PASSED\n");
    return 0;
}
