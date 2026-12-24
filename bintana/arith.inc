/* Bintana patch 1: see JS_SetArithHandler in quickjs.h. */

void JS_SetArithHandler(JSRuntime *rt, JSArithHandler *handler)
{
    rt->bta.arith = handler;
}

/* The one place that knows both numberings, so the four slow paths are a call
 * each and the enum an embedder sees never depends on quickjs's opcode order. */
static int bta_arith(JSContext *ctx, JSValue *sp, int op)
{
    static const struct { OPCodeEnum from; JSArithOp to; } map[] = {
        { OP_add, JS_ARITH_ADD }, { OP_sub,  JS_ARITH_SUB },
        { OP_mul, JS_ARITH_MUL }, { OP_div,  JS_ARITH_DIV },
        { OP_mod, JS_ARITH_MOD }, { OP_pow,  JS_ARITH_POW },
        { OP_neg, JS_ARITH_NEG }, { OP_plus, JS_ARITH_POS },
        { OP_inc, JS_ARITH_INC }, { OP_dec,  JS_ARITH_DEC },
        { OP_lt,  JS_ARITH_LT },  { OP_lte,  JS_ARITH_LTE },
        { OP_gt,  JS_ARITH_GT },  { OP_gte,  JS_ARITH_GTE },
    };

    if (!ctx->rt->bta.arith)
        return JS_ARITH_OTHER;

    for (size_t i = 0; i < countof(map); i++)
        if (map[i].from == op)
            return ctx->rt->bta.arith(ctx, sp, map[i].to);

    return JS_ARITH_OTHER;
}
