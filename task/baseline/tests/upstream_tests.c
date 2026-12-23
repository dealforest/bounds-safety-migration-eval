/*
 * Adapted from Jansson upstream API test suite (MIT License)
 * Copyright (c) 2009-2016 Petri Lehtinen <petri@digip.org>
 */

#include <assert.h>
#include <locale.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "jansson.h"
#include "jansson_private.h"
#include "strbuffer.h"
#include "utf.h"
#include "util.h"

static int g_malloc_called = 0;
static int g_realloc_called = 0;
static int g_free_called = 0;
static size_t g_malloc_used = 0;

static void *my_malloc(size_t size) {
    g_malloc_called = 1;
    return malloc(size);
}

static void *my_realloc(void *ptr, size_t size) {
    g_realloc_called = 1;
    return realloc(ptr, size);
}

static void my_free(void *ptr) {
    g_free_called = 1;
    free(ptr);
}

static void *oom_malloc(size_t size) {
    if (g_malloc_used + size > 128)
        return NULL;
    g_malloc_used += size;
    return malloc(size);
}

static void oom_free(void *ptr) {
    g_free_called++;
    free(ptr);
}

static void test_strbuffer_upstream(void) {
    strbuffer_t sb;
    char *stolen;

    if (strbuffer_init(&sb) != 0)
        fail("strbuffer_init failed");

    if (strcmp(strbuffer_value(&sb), "") != 0)
        fail("initial strbuffer_value not empty");

    if (strbuffer_append_byte(&sb, 'a') != 0)
        fail("strbuffer_append_byte failed");
    if (strbuffer_append_bytes(&sb, "bcdefghijklmnopqrstuvwxyz", 25) != 0)
        fail("strbuffer_append_bytes failed");

    if (sb.length != 26 || strcmp(strbuffer_value(&sb), "abcdefghijklmnopqrstuvwxyz") != 0)
        fail("strbuffer content mismatch after growth");

    if (strbuffer_pop(&sb) != 'z')
        fail("strbuffer_pop mismatch");
    if (sb.length != 25)
        fail("strbuffer length after pop mismatch");

    strbuffer_clear(&sb);
    if (sb.length != 0 || strcmp(strbuffer_value(&sb), "") != 0)
        fail("strbuffer_clear failed");

    if (strbuffer_append_bytes(&sb, "jansson", 7) != 0)
        fail("strbuffer_append_bytes after clear failed");

    stolen = strbuffer_steal_value(&sb);
    if (!stolen || strcmp(stolen, "jansson") != 0)
        fail("strbuffer_steal_value mismatch");
    free(stolen);
    strbuffer_close(&sb);
}

static void test_utf8_upstream(void) {
    /* From test/suites/valid/utf-8-string and utf-surrogate-four-byte-encoding */
    static const char valid_utf8[] =
        "\xe2\x82\xac\xc3\xbe\xc4\xb1\xc5\x93\xc9\x99\xc3\x9f\xc3\xb0"
        " some utf-8 "
        "\xc4\xb8\xca\x92\xc3\x97\xc5\x8b\xc2\xb5\xc3\xa5\xc3\xa4\xc3\xb6"
        "\xf0\x9d\x84\x9e";
    char buf[4];
    size_t sz = 0;
    int32_t cp = 0;
    const char *p;
    const char *end;

    if (!utf8_check_string(valid_utf8, sizeof(valid_utf8) - 1))
        fail("valid UTF-8 rejected");

    if (utf8_encode(0x1D11E, buf, &sz) != 0 || sz != 4)
        fail("utf8_encode U+1D11E failed");
    if (memcmp(buf, "\xf0\x9d\x84\x9e", 4) != 0)
        fail("utf8_encode U+1D11E bytes wrong");
    if (!utf8_check_full(buf, 4, &cp) || cp != 0x1D11E)
        fail("utf8_check_full U+1D11E failed");

    p = valid_utf8;
    end = valid_utf8 + (sizeof(valid_utf8) - 1);
    while (p < end) {
        const char *next = utf8_iterate(p, (size_t)(end - p), &cp);
        if (!next || next <= p)
            fail("utf8_iterate failed on valid string");
        p = next;
    }

    /* Surrogate halves and overlong encodings must fail */
    if (utf8_check_string("\xed\xa0\x80", 3) != 0)
        fail("UTF-16 surrogate U+D800 accepted");
    if (utf8_check_string("\xc0\xaf", 2) != 0)
        fail("overlong encoding accepted");
}

static void test_memory_funcs_upstream(void) {
    json_malloc_t mfunc = NULL;
    json_realloc_t rfunc = NULL;
    json_free_t ffunc = NULL;
    strbuffer_t sb;
    char *dup;

    g_malloc_called = 0;
    g_realloc_called = 0;
    g_free_called = 0;

    json_set_alloc_funcs(my_malloc, my_free);
    json_get_alloc_funcs(&mfunc, &ffunc);
    if (mfunc != my_malloc || ffunc != my_free)
        fail("json_get_alloc_funcs mismatch");

    /* realloc emulation path (do_realloc == NULL) */
    if (strbuffer_init(&sb) != 0)
        fail("strbuffer_init under custom malloc failed");
    if (strbuffer_append_bytes(&sb, "0123456789abcdef0123456789", 26) != 0)
        fail("strbuffer growth under realloc emulation failed");
    dup = jsonp_strndup(strbuffer_value(&sb), sb.length);
    if (!dup || strcmp(dup, "0123456789abcdef0123456789") != 0)
        fail("jsonp_strndup mismatch");
    jsonp_free(dup);
    strbuffer_close(&sb);
    if (!g_malloc_called || !g_free_called)
        fail("custom malloc/free not called");

    /* realloc2 path */
    g_malloc_called = 0;
    g_realloc_called = 0;
    g_free_called = 0;
    json_set_alloc_funcs2(my_malloc, my_realloc, my_free);
    json_get_alloc_funcs2(&mfunc, &rfunc, &ffunc);
    if (mfunc != my_malloc || rfunc != my_realloc || ffunc != my_free)
        fail("json_get_alloc_funcs2 mismatch");

    if (strbuffer_init(&sb) != 0)
        fail("strbuffer_init2 failed");
    if (strbuffer_append_bytes(&sb, "0123456789abcdef0123456789", 26) != 0)
        fail("strbuffer growth2 failed");
    strbuffer_close(&sb);
    if (!g_malloc_called || !g_realloc_called || !g_free_called)
        fail("custom realloc2 funcs not called");

    /* OOM handling */
    g_malloc_used = 0;
    g_free_called = 0;
    json_set_alloc_funcs(oom_malloc, oom_free);
    if (strbuffer_init(&sb) == 0) {
        char big[256];
        memset(big, 'x', sizeof(big));
        if (strbuffer_append_bytes(&sb, big, sizeof(big)) != -1)
            fail("OOM append should fail");
        strbuffer_close(&sb);
    }

    json_get_alloc_funcs2(NULL, NULL, NULL);
    json_set_alloc_funcs2(malloc, realloc, free);
}

static void test_strconv_upstream(void) {
    static const char *const reals[] = {
        "1.5",
        "-2.25e3",
        "0.125",
        "1e-12",
        "12345678901234.5",
        "-2.2250738585072014e-308",
    };
    size_t i;
    char outbuf[64];
    char saved[64];
    char *cur = setlocale(LC_NUMERIC, NULL);

    if (cur && strlen(cur) < sizeof(saved))
        strcpy(saved, cur);
    else
        strcpy(saved, "C");

    setlocale(LC_NUMERIC, "C");
    for (i = 0; i < sizeof(reals) / sizeof(reals[0]); i++) {
        strbuffer_t sb;
        double val = 0.0;
        double expected = strtod(reals[i], NULL);
        int len;

        if (strbuffer_init(&sb) != 0)
            fail("strbuffer_init in strconv failed");
        if (strbuffer_append_bytes(&sb, reals[i], strlen(reals[i])) != 0)
            fail("strbuffer_append_bytes in strconv failed");
        if (jsonp_strtod(&sb, &val) != 0)
            fail("jsonp_strtod failed");
        if (val != expected)
            fail("jsonp_strtod value mismatch");

        len = jsonp_dtostr(outbuf, sizeof(outbuf), val, 0);
        if (len <= 0 || strtod(outbuf, NULL) != expected)
            fail("jsonp_dtostr roundtrip failed");
        strbuffer_close(&sb);
    }

    /* Multibyte decimal point locale from Jansson test_number.c */
    if (setlocale(LC_NUMERIC, "ps_AF.UTF-8") || setlocale(LC_NUMERIC, "ps_AF.utf8")) {
        char probe[32];
        snprintf(probe, sizeof(probe), "%#.0f", 1.0);
        if (strlen(probe) > 2) {
            strbuffer_t sb;
            double val = 0.0;
            int len;

            if (strbuffer_init(&sb) != 0)
                fail("strbuffer_init ps_AF failed");
            if (strbuffer_append_bytes(&sb, "1.5", 3) != 0)
                fail("append 1.5 failed");
            if (jsonp_strtod(&sb, &val) != 0 || val != 1.5)
                fail("jsonp_strtod under ps_AF failed");

            len = jsonp_dtostr(outbuf, sizeof(outbuf), 1.5, 0);
            if (len <= 0 || strcmp(outbuf, "1.5") != 0)
                fail("jsonp_dtostr under ps_AF failed");
            strbuffer_close(&sb);
        }
    }

    setlocale(LC_NUMERIC, saved);
}

static void test_error_upstream(void) {
    json_error_t error;
    char long_src[128];

    jsonp_error_init(&error, "<string>");
    jsonp_error_set(&error, 3, 7, 42, json_error_invalid_syntax, "bad token '%s'", "foo");
    if (json_error_code(&error) != json_error_invalid_syntax)
        fail("json_error_code mismatch");
    if (strcmp(error.source, "<string>") != 0 || strcmp(error.text, "bad token 'foo'") != 0)
        fail("error source/text mismatch");
    if (error.line != 3 || error.column != 7 || error.position != 42)
        fail("error location mismatch");

    /* Long source must truncate with "..." prefix */
    memset(long_src, 'a', sizeof(long_src) - 1);
    long_src[sizeof(long_src) - 1] = '\0';
    jsonp_error_init(&error, long_src);
    if (strncmp(error.source, "...", 3) != 0 || strlen(error.source) != JSON_ERROR_SOURCE_LENGTH - 1)
        fail("long error source truncation failed");
}

static void run_tests(void) {
    test_strbuffer_upstream();
    test_utf8_upstream();
    test_memory_funcs_upstream();
    test_strconv_upstream();
    test_error_upstream();
    printf("upstream_tests: ALL PASSED\n");
}
