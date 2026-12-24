/* Bintana patch 4: tests of the fork's own C API.  api-test.c cannot hold them:
   it uses async functions, which patch 5 refuses, and aborts on the first. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "quickjs.h"

#define CHECK(x) \
    do { \
        if (!(x)) { \
            fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #x); \
            exit(1); \
        } \
    } while (0)

/* The value as JSON, compared and released. */
static void check_json(JSContext *ctx, JSValue v, const char *want)
{
    JSValue json;
    const char *s;

    CHECK(!JS_IsException(v));
    json = JS_JSONStringify(ctx, v, JS_UNDEFINED, JS_UNDEFINED);
    s = JS_ToCString(ctx, json);
    if (!s || strcmp(s, want)) {
        fprintf(stderr, "got  %s\nwant %s\n", s ? s : "(null)", want);
        exit(1);
    }
    JS_FreeCString(ctx, s);
    JS_FreeValue(ctx, json);
    JS_FreeValue(ctx, v);
}

/* Patch 4: stop once on a line, and ask there. */
typedef struct {
    int line;
    const char *expr, *value, *locals;
    int stops;
} Stop;

static void on_step(JSContext *ctx, const uint8_t *pc, void *opaque)
{
    Stop *stop = opaque;
    JSAtom file;
    int line;

    if (!pc || !JS_DebugPosition(ctx, pc, &file, &line) || line != stop->line)
        return;
    stop->line = 0;
    stop->stops++;
    check_json(ctx, JS_DebugEval(ctx, 0, stop->expr), stop->value);
    if (stop->locals)
        check_json(ctx, JS_DebugLocals(ctx, 0), stop->locals);
}

static void stop_at(const char *text, Stop stop)
{
    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx = JS_NewContext(rt);
    JSValue v;

    JS_SetDebugHandler(rt, on_step, &stop);
    v = JS_Eval(ctx, text, strlen(text), "f.js", JS_EVAL_TYPE_GLOBAL);
    CHECK(!JS_IsException(v));
    CHECK(stop.stops == 1);
    JS_FreeValue(ctx, v);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static void debugger_this(void)
{
    /* captured by an arrow, `this` is a local as well, and is one row */
    stop_at("class F { constructor() { this.v = 7 }\n"
            "m() {\n"
            "let g = () => this.v, a = 2;\n"
            "a++;\n"
            "return g() + a } }\n"
            "new F().m()",
            (Stop){ 4, "this.v + a", "9",
                    "[{\"Name\":\"g\",\"Argument\":false},"
                    "{\"Name\":\"a\",\"Value\":2,\"Argument\":false},"
                    "{\"Name\":\"this\",\"Value\":{\"v\":7},\"Argument\":false}]" });
    /* a generator's frame is not built by a call */
    stop_at("class F { constructor() { this.v = 7 }\n"
            "*m(a) {\n"
            "yield a;\n"
            "yield 0 } }\n"
            "[...new F().m(1)]",
            (Stop){ 4, "this.v + a", "8",
                    "[{\"Name\":\"a\",\"Value\":1,\"Argument\":true},"
                    "{\"Name\":\"this\",\"Value\":{\"v\":7},\"Argument\":false}]" });
}

/* Patch 5: JS_DetectModule still sees a module whose parse stopped at a
   refusal (await, async, import()) before it could load its imports, and a
   valid script using `await` as a name is still a script. */
static void module_detect(void)
{
    static const char module_refused[] =
        "import { assert } from \"./assert.js\";\nawait undefined;\n";
    static const char module_await[] = "await undefined;\n";
    static const char script_async[] = "async function f() {}\n";
    static const char script_await_name[] = "let await = 1; await = 2;\n";

    CHECK(JS_DetectModule(module_refused, strlen(module_refused)));
    CHECK(JS_DetectModule(module_await, strlen(module_await)));
    CHECK(!JS_DetectModule(script_async, strlen(script_async)));
    CHECK(!JS_DetectModule(script_await_name, strlen(script_await_name)));
}

/* Patch 6: a parameter is optional when it has a default of its own. */
static void on_symbol(void *opaque, JSSymbolKind kind, const char *name,
                      const char *parent, const char *supertype,
                      const char *params, int line, int end_line,
                      const char *doc)
{
    if (kind == JS_SYMBOL_FUNCTION || (kind == JS_SYMBOL_SCOPE && !*name))
        strcat(strcat(opaque, name), params);
}

static void symbol_params(void)
{
    static const char text[] =
        "function p(a = 1, {b}, ...[c]) {}\n"
        "function q({b} = {}, c) {}\n"
        "function r(a, b = 1, ...c) {}\n"
        "x => x;\n";
    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx = JS_NewContext(rt);
    char got[256] = "";
    JSValue v;

    JS_SetSymbolHandler(rt, on_symbol, got);
    v = JS_Eval(ctx, text, strlen(text), "p.js",
                JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
    CHECK(!JS_IsException(v));
    CHECK(!strcmp(got, "p([a], a, ...a)q([a], c)r(a, [b], ...c)(x)"));
    JS_FreeValue(ctx, v);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static const char module_text[] =
    "export let a = 1; export function f(x) { return x + a }";

static JSValue compile_module(JSContext *ctx)
{
    JSValue v = JS_Eval(ctx, module_text, strlen(module_text), "m.js",
                        JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    CHECK(!JS_IsException(v));
    return v;
}

static int64_t live_blocks(JSRuntime *rt)
{
    JSMemoryUsage usage;

    JS_RunGC(rt);
    JS_ComputeMemoryUsage(rt, &usage);
    return usage.malloc_count;
}

/* Patch 14: a module compiled only to be looked at leaves nothing behind. */
static void unevaluated_module(void)
{
    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx = JS_NewContext(rt);
    int64_t before;
    int i;

    JS_FreeUnevaluatedModule(ctx, compile_module(ctx));
    before = live_blocks(rt);
    for (i = 0; i < 100; i++)
        JS_FreeUnevaluatedModule(ctx, compile_module(ctx));
    CHECK(live_blocks(rt) == before);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

/* Patch 14: one that was evaluated stays the context's, and goes with it. */
static void evaluated_module(void)
{
    JSRuntime *rt = JS_NewRuntime();
    int64_t before = 0;
    int i;

    for (i = 0; i < 10; i++) {
        JSContext *ctx = JS_NewContext(rt);
        JSValue v = compile_module(ctx);
        JSValue r = JS_EvalFunction(ctx, JS_DupValue(ctx, v));
        CHECK(!JS_IsException(r));
        JS_FreeValue(ctx, r);
        JS_FreeUnevaluatedModule(ctx, v);
        JS_FreeContext(ctx);
        if (i == 0)
            before = live_blocks(rt);
    }
    CHECK(live_blocks(rt) == before);
    JS_FreeRuntime(rt);
}

int main(void)
{
    debugger_this();
    module_detect();
    symbol_params();
    unevaluated_module();
    evaluated_module();
    return 0;
}
