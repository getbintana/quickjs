/* Bintana patch 0: what more than one patch needs. */

/* The bytecode of a frame's function, or NULL for a native one. */
static JSFunctionBytecode *bta_frame_bytecode(JSStackFrame *sf)
{
    JSObject *p;

    if (!sf || JS_VALUE_GET_TAG(sf->cur_func) != JS_TAG_OBJECT)
        return NULL;
    p = JS_VALUE_GET_OBJ(sf->cur_func);
    return js_class_has_bytecode(p->class_id) ? p->u.func.function_bytecode : NULL;
}

/* The bytecode of what a compile handed back -- a script's function, or a
 * module, which is its body -- and of a function in a constant pool.  NULL for
 * any other value. */
static JSFunctionBytecode *bta_compiled_bytecode(JSValueConst v)
{
    if (JS_VALUE_GET_TAG(v) == JS_TAG_MODULE)
        v = ((JSModuleDef *)JS_VALUE_GET_PTR(v))->func_obj;
    if (JS_VALUE_GET_TAG(v) == JS_TAG_FUNCTION_BYTECODE)
        return JS_VALUE_GET_PTR(v);
    if (JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT &&
        js_class_has_bytecode(JS_VALUE_GET_OBJ(v)->class_id))
        return JS_VALUE_GET_OBJ(v)->u.func.function_bytecode;
    return NULL;
}

#ifndef QJS_DISABLE_PARSER

/* Where the current token starts. */
static BtaMark bta_mark(JSParseState *s)
{
    return (BtaMark){ s->token.ptr, s->token.line_start, s->token.line_num };
}

/* js_parse_error, about a token the parser has read past. */
static int bta_error_at(JSParseState *s, const BtaMark *at, const char *fmt, ...)
{
    BtaMark now = bta_mark(s);
    char    text[256];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);

    s->token.ptr        = at->ptr;
    s->token.line_start = at->line_start;
    s->token.line_num   = at->line;
    js_parse_error(s, "%s", text);
    s->token.ptr        = now.ptr;
    s->token.line_start = now.line_start;
    s->token.line_num   = now.line;
    return -1;
}

#endif /* QJS_DISABLE_PARSER */
