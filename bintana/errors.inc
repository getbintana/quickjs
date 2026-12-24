/* Bintana patch 19: see JS_SetReferenceHintHandler in quickjs.h. */

void JS_SetReferenceHintHandler(JSRuntime *rt, JSReferenceHintHandler *cb,
                                void *opaque)
{
    rt->bta.hint        = cb;
    rt->bta.hint_opaque = opaque;
}

/* What goes after `<name> is not defined`.  The replacement sentence, when the
 * host has one, belongs in the message: a caught error is read by whoever
 * caught it and never reaches the host's reporting. */
static const char *bta_reference_hint(JSContext *ctx, const char *name,
                                      char *buf, size_t size)
{
    JSRuntime *rt = ctx->rt;

    if (rt->bta.hint && rt->bta.hint(ctx, name, buf, size, rt->bta.hint_opaque))
        return buf;
    return "";
}
