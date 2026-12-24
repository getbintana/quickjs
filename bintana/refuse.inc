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
