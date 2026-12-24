/* Bintana patch 5: `async`, `await` and `import()`, refused where they are
 * written.
 *
 * The language has no `Promise`, so nothing could wait on what an async
 * function answers.  And in a runtime that does not install
 * JS_AddIntrinsicPromise nothing registers JS_CLASS_ASYNC_FUNCTION: the object
 * js_closure builds then has no finalizer and no mark function, it never
 * releases its bytecode, and JS_FreeRuntime's assert on the GC list fires at
 * exit, after the program has done its work.  A name that parses and then makes
 * the process unable to close is worse than either having the feature or not.
 *
 * With every async function refused, the only function whose kind is still
 * JS_FUNC_ASYNC is a module's body -- a module is evaluated through a promise --
 * so what `await` meets here is a module's top level: an expression, `for await`
 * or `await using`.  `import()` answers a promise wherever it is written.
 *
 * In the parser and not at run time, so that a source checker sees it, with the
 * column of the word. */
#ifndef QJS_DISABLE_PARSER

static int bta_refuse_async(JSParseState *s)
{
    return js_parse_error(s, "async functions are not available: there is "
                             "no Promise here to run them");
}

static int bta_refuse_await(JSParseState *s)
{
    return js_parse_error(s, "await is not available: there is no Promise "
                             "here to wait on");
}

static int bta_refuse_import(JSParseState *s)
{
    return js_parse_error(s, "import() is not available: it answers a "
                             "Promise, and there is none here");
}

static bool bta_refusal_message(const char *msg)
{
    return msg &&
        (strstr(msg, "async functions are not available:") ||
         strstr(msg, "await is not available:") ||
         strstr(msg, "import() is not available:"));
}

#endif /* QJS_DISABLE_PARSER */

/* Bintana patch 28: see JS_SetCuratedSyntax in quickjs.h.  `==` and `!=` are in
 * js_parse_expr_binary, where the operator becomes an opcode. */
void JS_SetCuratedSyntax(JSRuntime *rt, bool on)
{
    rt->bta.curated = on;
}

#ifndef QJS_DISABLE_PARSER

/* Asked at the word where the caller still stands on it (a statement, a `for`
 * head), and by js_parse_var for the road that has read past it (`export
 * var`), where the error is on the name instead. */
static int bta_refuse_var(JSParseState *s, int tok)
{
    if (tok != TOK_VAR || !s->ctx->rt->bta.curated)
        return 0;
    return js_parse_error(s, "var is not available: use let, or const for "
                             "a name that does not change");
}

/* Asked by is_using, which every road to a declaration goes through; `using`
 * as a plain name is still a name. */
static int bta_refuse_using(JSParseState *s)
{
    if (!s->ctx->rt->bta.curated)
        return 0;
    return js_parse_error(s, "using is not available: nothing here is "
                             "disposable -- call Close() in a finally");
}

/* `{ __proto__: p }`, reported on the key; `{ __proto__ }` and
 * `{ __proto__() {} }` are keys like any other. */
static int bta_refuse_proto_key(JSParseState *s, JSAtom name, const BtaMark *key)
{
    if (name != JS_ATOM___proto__ || !s->ctx->rt->bta.curated)
        return 0;
    return bta_error_at(s, key, "a __proto__ key sets the object's prototype, "
                                "which nothing here chooses -- a class "
                                "declares it with extends");
}

/* `.__proto__` and `?.__proto__`, read or written; `o["__proto__"]` is an
 * ordinary key. */
static int bta_refuse_proto_member(JSParseState *s)
{
    if (s->token.u.ident.atom != JS_ATOM___proto__ || !s->ctx->rt->bta.curated)
        return 0;
    return js_parse_error(s, "__proto__ is not available: nothing here reads "
                             "or chooses an object's prototype");
}

#endif /* QJS_DISABLE_PARSER */
