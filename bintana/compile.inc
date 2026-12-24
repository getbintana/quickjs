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
