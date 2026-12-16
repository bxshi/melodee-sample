// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Runs JavaScript files in order in one QuickJS context (the engine Schwung's module pages run on, make's own build of
// it), as a page runs its scripts: for tests/test_web_server.py, the Modules page's script (static/modules.js) and then
// tests/modules_page.js, which checks its decisions with a stand-in for the few parts of a document it uses.
//
//   page_script FILE...    print(...) writes a line, read(path) gives a file's text (the page's own HTML, say); an
//                          exception not caught, or a promise job's, fails it (exit 1)
#include <quickjs.h>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

namespace {

bool read_file(const char* path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::stringstream text;
    text << in.rdbuf();
    out = text.str();
    return true;
}

JSValue read(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    const char* path = argc > 0 ? JS_ToCString(ctx, argv[0]) : nullptr;
    std::string text;
    const bool ok = path && read_file(path, text);
    JSValue out = ok ? JS_NewStringLen(ctx, text.data(), text.size()) : JS_ThrowReferenceError(ctx, "%s: cannot be read", path ? path : "?");
    JS_FreeCString(ctx, path);
    return out;
}

JSValue print(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    std::string line;
    for (int i = 0; i < argc; ++i) {
        const char* text = JS_ToCString(ctx, argv[i]);
        line += (i ? " " : "") + std::string(text ? text : "?");
        JS_FreeCString(ctx, text);
    }
    std::cout << line << '\n';
    return JS_UNDEFINED;
}

// The exception thrown, with its stack, on stderr.
void report(JSContext* ctx) {
    JSValue error = JS_GetException(ctx);
    const char* text = JS_ToCString(ctx, error);
    std::cerr << (text ? text : "exception") << '\n';
    JS_FreeCString(ctx, text);
    if (JS_IsObject(error)) {
        JSValue stack = JS_GetPropertyStr(ctx, error, "stack");
        const char* where = JS_ToCString(ctx, stack);
        if (where) std::cerr << where << '\n';
        JS_FreeCString(ctx, where);
        JS_FreeValue(ctx, stack);
    }
    JS_FreeValue(ctx, error);
}

} // namespace

int main(int argc, char** argv) {
    JSRuntime* runtime = JS_NewRuntime();
    JSContext* ctx = JS_NewContext(runtime);
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "print", JS_NewCFunction(ctx, print, "print", 1));
    JS_SetPropertyStr(ctx, global, "read", JS_NewCFunction(ctx, read, "read", 1));
    JS_FreeValue(ctx, global);
    int failed = 0;
    for (int i = 1; i < argc && !failed; ++i) {
        std::string code;
        if (!read_file(argv[i], code)) {
            std::cerr << argv[i] << ": cannot be read\n";
            failed = 1;
            break;
        }
        JSValue result = JS_Eval(ctx, code.c_str(), code.size(), argv[i], JS_EVAL_TYPE_GLOBAL);
        if (JS_IsException(result)) {
            report(ctx);
            failed = 1;
        }
        JS_FreeValue(ctx, result);
        for (JSContext* job; !failed;) { // the promises' jobs, as a page's event loop runs them
            const int ran = JS_ExecutePendingJob(runtime, &job);
            if (ran < 0) {
                report(job);
                failed = 1;
            }
            if (ran <= 0) break;
        }
    }
    JS_FreeContext(ctx);
    JS_FreeRuntime(runtime);
    return failed;
}
