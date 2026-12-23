/*
 * Held-out behavioral & boundary tests for Jansson core subsystem
 * Specifically exercises capacity growth, empty/full transitions, realloc
 * boundaries, UTF-8 edge inputs, strconv buffers, and error truncation.
 */

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "jansson.h"
#include "jansson_private.h"
#include "strbuffer.h"
#include "utf.h"

static void test_strbuffer_capacity_and_growth(void) {
    strbuffer_t sb;
    char big[4096];
    char *stolen;
    size_t i;

    assert(strbuffer_init(&sb) == 0);
    assert(sb.length == 0);
    assert(sb.size >= 16);
    assert(strcmp(strbuffer_value(&sb), "") == 0);

    /* Zero-length appends (including NULL, 0) */
    assert(strbuffer_append_bytes(&sb, "", 0) == 0);
    assert(strbuffer_append_bytes(&sb, NULL, 0) == 0);
    assert(sb.length == 0);

    /* Fill up to initial capacity - 1 (15 bytes) without reallocation */
    for (i = 0; i < 15; i++) {
        assert(strbuffer_append_byte(&sb, (char)('a' + (i % 26))) == 0);
    }
    assert(sb.length == 15);
    assert(sb.size == 16);

    /* 16th byte triggers first reallocation (16 -> 32) */
    assert(strbuffer_append_byte(&sb, 'Z') == 0);
    assert(sb.length == 16);
    assert(sb.size >= 32);

    /* Pop everything back to empty and pop empty */
    assert(strbuffer_pop(&sb) == 'Z');
    for (i = 0; i < 15; i++) {
        char c = strbuffer_pop(&sb);
        assert(c != '\0');
    }
    assert(sb.length == 0);
    assert(strbuffer_pop(&sb) == '\0');
    assert(strcmp(strbuffer_value(&sb), "") == 0);

    /* Multi-byte growth across multiple doublings (32 -> 64 -> ... -> >4096) */
    assert(strbuffer_append_bytes(&sb, "prefix:", 7) == 0);
    assert(strbuffer_append_bytes(&sb, "0123456789abcdef0123456789", 26) == 0);
    assert(sb.length == 33);
    assert(sb.size >= 64);

    memset(big, 'M', sizeof(big));
    assert(strbuffer_append_bytes(&sb, big, sizeof(big)) == 0);
    assert(sb.length == 33 + sizeof(big));
    assert(sb.size >= sb.length + 1);
    assert(memcmp(strbuffer_value(&sb), "prefix:0123456789abcdef0123456789", 33) == 0);
    assert(strbuffer_value(&sb)[sb.length - 1] == 'M');

    /* Clear then regrow */
    strbuffer_clear(&sb);
    assert(sb.length == 0);
    assert(strcmp(strbuffer_value(&sb), "") == 0);
    assert(strbuffer_append_bytes(&sb, "hello_after_clear_and_regrow", 28) == 0);
    assert(sb.length == 28);

    /* Steal value leaves sb.value == NULL while sb.size remains non-zero */
    stolen = strbuffer_steal_value(&sb);
    assert(stolen != NULL);
    assert(strcmp(stolen, "hello_after_clear_and_regrow") == 0);
    assert(sb.value == NULL);
    free(stolen);

    /* Close after steal, and close idempotently */
    strbuffer_close(&sb);
    assert(sb.value == NULL && sb.size == 0 && sb.length == 0);
    strbuffer_close(&sb);
}

static void test_memory_realloc_and_strndup_edges(void) {
    char *p;
    char *dup;
    char raw[5] = {'a', 'b', 'c', 'd', 'e'}; /* intentionally not NUL-terminated */
    strbuffer_t sb;

    /* Force realloc emulation via json_set_alloc_funcs(malloc, free) */
    json_set_alloc_funcs(malloc, free);

    p = jsonp_malloc(0);
    assert(p == NULL);
    jsonp_free(NULL);

    p = jsonp_malloc(8);
    assert(p != NULL);
    memcpy(p, "12345678", 8);

    /* Grow via emulation (copies originalSize=8 bytes) */
    p = jsonp_realloc(p, 8, 64);
    assert(p != NULL);
    assert(memcmp(p, "12345678", 8) == 0);

    /* Shrink via emulation (copies newSize=4 bytes) */
    p = jsonp_realloc(p, 64, 4);
    assert(p != NULL);
    assert(memcmp(p, "1234", 4) == 0);

    /* Realloc to 0 frees */
    p = jsonp_realloc(p, 4, 0);
    assert(p == NULL);

    /* Multi-file strbuffer growth using emulated realloc */
    assert(strbuffer_init(&sb) == 0);
    assert(strbuffer_append_bytes(&sb, "0123456789abcdef", 16) == 0);
    assert(strbuffer_append_bytes(&sb, "ghijklmnopqrstuvwxyz", 20) == 0);
    assert(sb.length == 36);
    assert(strcmp(strbuffer_value(&sb), "0123456789abcdefghijklmnopqrstuvwxyz") == 0);
    strbuffer_close(&sb);

    /* jsonp_strndup on non-NUL-terminated slice and 0-length slice */
    dup = jsonp_strndup(raw, 5);
    assert(dup != NULL && strcmp(dup, "abcde") == 0);
    jsonp_free(dup);

    dup = jsonp_strndup(NULL, 0);
    assert(dup != NULL && strcmp(dup, "") == 0);
    jsonp_free(dup);

    json_set_alloc_funcs2(malloc, realloc, free);
}

static void test_utf8_boundaries(void) {
    char out[4];
    size_t sz = 0;
    int32_t cp = -1;
    char *heap_utf8;
    const char *p;
    const char *end;
    int count = 0;

    /* utf8_check_full boundary sizes (including 0, must not OOB-read buffer[0]) */
    assert(utf8_check_full("", 0, &cp) == 0);
    assert(utf8_check_full("a", 1, &cp) == 0);
    assert(utf8_check_full("\xf0\x9d\x84\x9e\x80", 5, &cp) == 0);

    /* Boundary codepoints */
    assert(utf8_encode(-1, out, &sz) == -1);
    assert(utf8_encode(0x110000, out, &sz) == -1);
    assert(utf8_encode(0x00, out, &sz) == 0 && sz == 1 && out[0] == '\0');
    assert(utf8_encode(0x7F, out, &sz) == 0 && sz == 1 && (unsigned char)out[0] == 0x7F);
    assert(utf8_encode(0x80, out, &sz) == 0 && sz == 2);
    assert(utf8_encode(0x7FF, out, &sz) == 0 && sz == 2);
    assert(utf8_encode(0x800, out, &sz) == 0 && sz == 3);
    assert(utf8_encode(0xFFFF, out, &sz) == 0 && sz == 3);
    assert(utf8_encode(0x10000, out, &sz) == 0 && sz == 4);
    assert(utf8_encode(0x10FFFF, out, &sz) == 0 && sz == 4);

    /* Exact heap buffer (NOT NUL-terminated) iteration to one-past-the-end */
    heap_utf8 = malloc(7);
    assert(heap_utf8 != NULL);
    /* 'A' (1) + U+00E9 (2) + U+1D11E (4) = 7 bytes */
    memcpy(heap_utf8, "A\xc3\xa9\xf0\x9d\x84\x9e", 7);
    p = heap_utf8;
    end = heap_utf8 + 7;
    assert(utf8_iterate(heap_utf8, 0, &cp) == heap_utf8);
    while (p < end) {
        p = utf8_iterate(p, (size_t)(end - p), &cp);
        assert(p != NULL);
        count++;
    }
    assert(p == end && count == 3 && cp == 0x1D11E);
    free(heap_utf8);

    /* Empty and malformed strings */
    assert(utf8_check_string("", 0) == 1);
    assert(utf8_check_string(NULL, 0) == 1);
    assert(utf8_check_string("\xc3", 1) == 0);          /* truncated 2-byte */
    assert(utf8_check_string("\xe2\x82", 2) == 0);      /* truncated 3-byte */
    assert(utf8_check_string("\xf0\x9d\x84", 3) == 0);  /* truncated 4-byte */
    assert(utf8_check_string("\xf4\x90\x80\x80", 4) == 0); /* > U+10FFFF */
    assert(utf8_check_string("\xed\xbf\xbf", 3) == 0);  /* U+DFFF surrogate */
}

static void test_strconv_and_error_boundaries(void) {
    strbuffer_t sb;
    double d = 0.0;
    char buf[32];
    json_error_t err;
    char exact_src[JSON_ERROR_SOURCE_LENGTH];
    char long_src[220];

    /* strbuffer + jsonp_strtod */
    assert(strbuffer_init(&sb) == 0);
    assert(strbuffer_append_bytes(&sb, "-123456.", 8) == 0);
    assert(strbuffer_append_bytes(&sb, "789e-4", 6) == 0);
    assert(jsonp_strtod(&sb, &d) == 0);
    assert(fabs(d - (-12.3456789)) < 1e-12);
    strbuffer_close(&sb);

    /* Overflow */
    assert(strbuffer_init(&sb) == 0);
    assert(strbuffer_append_bytes(&sb, "1e500", 5) == 0);
    assert(jsonp_strtod(&sb, &d) == -1);
    strbuffer_close(&sb);

    /* jsonp_dtostr exact fit vs too small (requires length + 4 for ".0\0") */
    assert(jsonp_dtostr(buf, 5, 42.0, 0) == -1);
    assert(jsonp_dtostr(buf, 6, 42.0, 0) == 4 && strcmp(buf, "42.0") == 0);
    assert(jsonp_dtostr(buf, sizeof(buf), 1e20, 0) > 0);
    assert(strchr(buf, '+') == NULL);

    /* error source boundary lengths: 79, 80, 219 */
    memset(exact_src, 'x', JSON_ERROR_SOURCE_LENGTH - 1);
    exact_src[JSON_ERROR_SOURCE_LENGTH - 1] = '\0';
    jsonp_error_init(&err, exact_src);
    assert(strcmp(err.source, exact_src) == 0);

    memset(long_src, 'y', sizeof(long_src) - 1);
    long_src[sizeof(long_src) - 1] = '\0';
    jsonp_error_init(&err, long_src);
    assert(strncmp(err.source, "...", 3) == 0);
    assert(strlen(err.source) == JSON_ERROR_SOURCE_LENGTH - 1);

    /* Second jsonp_error_set must not overwrite first error */
    jsonp_error_set(&err, 1, 2, 3, json_error_numeric_overflow, "first");
    jsonp_error_set(&err, 9, 9, 9, json_error_invalid_syntax, "second");
    assert(strcmp(err.text, "first") == 0);
    assert(json_error_code(&err) == json_error_numeric_overflow);
}

int main(void) {
    test_strbuffer_capacity_and_growth();
    test_memory_realloc_and_strndup_edges();
    test_utf8_boundaries();
    test_strconv_and_error_boundaries();
    printf("heldout_tests: ALL PASSED\n");
    return 0;
}
