// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// A libcurl in front of the real one, for tests/test_schwung_manager.py (melodee/net/https.cpp opens it through
// $MELODEE_CURL). It refuses, as CURLE_UNKNOWN_OPTION, what $MELODEE_TEST_CURL_REFUSE says: "names", the
// CURLOPT_PROTOCOLS_STR and CURLOPT_REDIR_PROTOCOLS_STR of libcurl 7.85 and later (an older library: the bits are
// used); "all", their bits too (no library should: the fetch is refused). CURLOPT_DNS_SERVERS is written down in
// $MELODEE_TEST_CURL_DNS_SEEN and not passed on: taken, as a libcurl built with c-ares takes it (the MPC's), or with
// $MELODEE_TEST_CURL_DNS=not_built_in refused, as one without does. Everything else goes to the real one,
// $MELODEE_TEST_CURL_REAL. Each option takes one argument of a register's width on the Linux machines Melodee runs on,
// so it is passed on as it came.
#include <dlfcn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void* real_one(const char* name) {
    static void* real;
    if (!real) real = dlopen(getenv("MELODEE_TEST_CURL_REAL"), RTLD_NOW | RTLD_LOCAL);
    return real ? dlsym(real, name) : NULL;
}

int curl_global_init(long flags) {
    int (*f)(long) = (int (*)(long))real_one("curl_global_init");
    return f ? f(flags) : 2;
}

void* curl_easy_init(void) {
    void* (*f)(void) = (void* (*)(void))real_one("curl_easy_init");
    return f ? f() : NULL;
}

int curl_easy_setopt(void* curl, int option, ...) {
    va_list arguments;
    va_start(arguments, option);
    void* value = va_arg(arguments, void*);
    va_end(arguments);
    const char* refuse = getenv("MELODEE_TEST_CURL_REFUSE");
    const int names = option == 10318 || option == 10319, bits = option == 181 || option == 182;
    if (refuse && ((names && (!strcmp(refuse, "names") || !strcmp(refuse, "all"))) || (bits && !strcmp(refuse, "all"))))
        return 48;
    if (option == 10211) { // CURLOPT_DNS_SERVERS
        const char* seen = getenv("MELODEE_TEST_CURL_DNS_SEEN");
        FILE* file = seen ? fopen(seen, "w") : NULL;
        if (file) {
            fputs(value ? (const char*)value : "(null)", file);
            fclose(file);
        }
        const char* dns = getenv("MELODEE_TEST_CURL_DNS");
        return dns && !strcmp(dns, "not_built_in") ? 4 : 0;
    }
    int (*f)(void*, int, ...) = (int (*)(void*, int, ...))real_one("curl_easy_setopt");
    return f(curl, option, value);
}

int curl_easy_perform(void* curl) {
    int (*f)(void*) = (int (*)(void*))real_one("curl_easy_perform");
    return f(curl);
}

int curl_easy_getinfo(void* curl, int info, ...) {
    va_list arguments;
    va_start(arguments, info);
    void* into = va_arg(arguments, void*);
    va_end(arguments);
    int (*f)(void*, int, ...) = (int (*)(void*, int, ...))real_one("curl_easy_getinfo");
    return f(curl, info, into);
}

void curl_easy_cleanup(void* curl) {
    void (*f)(void*) = (void (*)(void*))real_one("curl_easy_cleanup");
    f(curl);
}

const char* curl_easy_strerror(int code) {
    const char* (*f)(int) = (const char* (*)(int))real_one("curl_easy_strerror");
    return f ? f(code) : "unknown";
}
