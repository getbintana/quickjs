/* Bintana patch 14: see quickjs.h.  A compile-only module is resolved (its
   requests are loaded) and unlinked; nothing has made var_refs or a namespace
   for it yet, so js_free_module_def is the whole of undoing it. */
void JS_FreeUnevaluatedModule(JSContext *ctx, JSValue val)
{
    JSModuleDef *m;

    if (JS_VALUE_GET_TAG(val) != JS_TAG_MODULE) {
        JS_FreeValue(ctx, val);
        return;
    }
    m = JS_VALUE_GET_PTR(val);
    if (m->status == JS_MODULE_STATUS_UNLINKED) {
        /* v0.19.0: a failed resolution can leave other loaded modules
           pointing at m, and resolving a cycle may have touched them */
        js_unresolve_modules(ctx, m);
        js_free_module_def(ctx, m);
    }
    /* js_free_module_def() only drops the module list's reference */
    JS_FreeValue(ctx, val);
}

/* Bintana patch 16: see quickjs.h.  After the last pass every name the scope
   analysis could not bind to a local, an argument or a closure variable is an
   opcode carrying its atom -- the global lookups -- so the free names of a
   compile are those opcodes, read from the final bytecode of the function and
   of every function in its constant pool.  A declaration of a script's top
   level (define_var, define_func, put_var_init) is not a use and is skipped;
   the `with_*` forms resolve at run time against an object and are not a
   global's either. */
static void bta_free_names_of(JSContext *ctx, JSValueConst func,
                              JSFreeNameHandler *cb, void *opaque,
                              int flags)
{
    JSFunctionBytecode *b = bta_compiled_bytecode(func);
    int                 pos, op, col, i;

    if (!b)
        return;

    for (pos = 0; pos < b->byte_code_len; pos += short_opcode_info(op).size) {
        op = b->byte_code_buf[pos];
        if (op == OP_get_var_undef && (flags & JS_FREE_NAMES_SKIP_TYPEOF))
            continue;
        switch (op) {
        case OP_get_var_undef:
        case OP_get_var:
        case OP_put_var:
        case OP_delete_var:
        case OP_make_var_ref:
            cb(ctx, get_u32(b->byte_code_buf + pos + 1),
               find_line_num(ctx, b, pos, &col), opaque);
            break;
        default:
            break;
        }
    }

    for (i = 0; i < b->cpool_count; i++)
        bta_free_names_of(ctx, b->cpool[i], cb, opaque, flags);
}

void JS_EnumFreeNames(JSContext *ctx, JSValueConst compiled,
                      JSFreeNameHandler *cb, void *opaque)
{
    bta_free_names_of(ctx, compiled, cb, opaque, 0);
}

/* Bintana patch 16: see quickjs.h. */
void JS_EnumFreeNamesFlags(JSContext *ctx, JSValueConst compiled, int flags,
                           JSFreeNameHandler *cb, void *opaque)
{
    bta_free_names_of(ctx, compiled, cb, opaque, flags);
}

/* Bintana patch 16: see quickjs.h.  A module's top-level declarations are the
   closure variables of its body that the module itself creates
   (JS_CLOSURE_MODULE_DECL); an import is a closure variable of another kind,
   and the engine's own bindings (`*default*`) are spelled so that no
   identifier can be. */
void JS_EnumModuleDeclarations(JSContext *ctx, JSValueConst compiled,
                               JSFreeNameHandler *cb, void *opaque)
{
    JSFunctionBytecode *b;
    int                 i;

    if (JS_VALUE_GET_TAG(compiled) != JS_TAG_MODULE)
        return;
    b = bta_compiled_bytecode(compiled);
    for (i = 0; b && i < b->closure_var_count; i++) {
        JSClosureVar *cv = &b->closure_var[i];
        if (cv->closure_type == JS_CLOSURE_MODULE_DECL &&
            cv->var_name != JS_ATOM__default_)
            cb(ctx, cv->var_name, 0, opaque);
    }
}
