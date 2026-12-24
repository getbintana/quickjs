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

#ifndef QJS_DISABLE_PARSER   /* js_stack_levels is the compiler's */

/* Bintana patch 21: the last instruction before `limit` that left a value in
   stack slot `slot` -- what a call's function, or a property read's object,
   came from. Argument evaluation between the two never reaches below the
   slot, so the last writer is the one. -1 when nothing did. */
static int bta_slot_writer(const uint8_t *bc, int limit,
                          const uint16_t *levels, int slot, int *pbase)
{
    int pos, found = -1, op, n_pop, base;
    const JSOpCode *oi;

    for (pos = 0; pos < limit; pos += oi->size) {
        op = bc[pos];
        oi = &short_opcode_info(op);
        if (levels[pos] == 0xffff)
            continue; /* never reached */
        n_pop = oi->n_pop;
        if (oi->fmt == OP_FMT_npop || oi->fmt == OP_FMT_npop_u16)
            n_pop += get_u16(bc + pos + 1);
        else if (oi->fmt == OP_FMT_npopx)
            n_pop += op - OP_call0;
        base = levels[pos] - n_pop;
        if (base <= slot && slot < base + oi->n_push) {
            found = pos;
            *pbase = base;
        }
    }
    return found;
}

/* Bintana patch 21: write the expression that left the value of `slot` before
   `limit` -- `Database.Open`, `this.grid.Refresh`, `handlers[...]` -- or
   answer false for anything else (a call's result, a literal). */
static bool bta_describe_slot(JSContext *ctx, JSFunctionBytecode *b,
                             const uint16_t *levels, int limit, int slot,
                             DynBuf *out, int depth)
{
    const uint8_t *bc = b->byte_code_buf;
    char tmp[ATOM_GET_STR_BUF_SIZE];
    JSAtom name = JS_ATOM_NULL;
    int pos, base, op, idx;

    if (depth > 8)
        return false;
    pos = bta_slot_writer(bc, limit, levels, slot, &base);
    if (pos < 0)
        return false;
    op = bc[pos];
    switch (op) {
    case OP_get_var:
    case OP_get_var_undef:
        name = get_u32(bc + pos + 1);
        break;
    case OP_get_loc:
    case OP_get_loc_check:
    case OP_get_loc8:
    case OP_get_loc0: case OP_get_loc1: case OP_get_loc2: case OP_get_loc3:
    case OP_get_loc0_loc1:
        if (op == OP_get_loc || op == OP_get_loc_check)
            idx = get_u16(bc + pos + 1);
        else if (op == OP_get_loc8)
            idx = bc[pos + 1];
        else if (op == OP_get_loc0_loc1)
            idx = slot - base;
        else
            idx = op - OP_get_loc0;
        if (!b->vardefs || idx >= b->var_count)
            return false;
        name = b->vardefs[b->arg_count + idx].var_name;
        break;
    case OP_get_arg:
    case OP_get_arg0: case OP_get_arg1: case OP_get_arg2: case OP_get_arg3:
        idx = op == OP_get_arg ? get_u16(bc + pos + 1) : op - OP_get_arg0;
        if (!b->vardefs || idx >= b->arg_count)
            return false;
        name = b->vardefs[idx].var_name;
        break;
    case OP_get_var_ref:
    case OP_get_var_ref_check:
    case OP_get_var_ref0: case OP_get_var_ref1:
    case OP_get_var_ref2: case OP_get_var_ref3:
        idx = (op == OP_get_var_ref || op == OP_get_var_ref_check)
            ? get_u16(bc + pos + 1) : op - OP_get_var_ref0;
        if (idx >= b->closure_var_count)
            return false;
        name = b->closure_var[idx].var_name;
        break;
    case OP_push_this:
        name = JS_ATOM_this;
        break;
    case OP_dup:
        /* the copy is of what the slot below held */
        return bta_describe_slot(ctx, b, levels, pos, base, out, depth + 1);
    case OP_get_field:
    case OP_get_field2:
    case OP_get_length:
    case OP_get_array_el:
    case OP_get_array_el2:
        /* the object is the slot the read started from; a `...2` read
           leaves it where it was and the value above it */
        if ((op == OP_get_field2 || op == OP_get_array_el2) && slot == base)
            return bta_describe_slot(ctx, b, levels, pos, base, out, depth + 1);
        if (!bta_describe_slot(ctx, b, levels, pos, base, out, depth + 1))
            return false;
        if (op == OP_get_length) {
            dbuf_putstr(out, ".length");
        } else if (op == OP_get_array_el || op == OP_get_array_el2) {
            dbuf_putstr(out, "[...]");
        } else {
            dbuf_putc(out, '.');
            dbuf_putstr(out, JS_AtomGetStr(ctx, tmp, sizeof(tmp),
                                           get_u32(bc + pos + 1)));
        }
        return true;
    default:
        return false;
    }
    if (name == JS_ATOM_NULL)
        return false;
    dbuf_putstr(out, JS_AtomGetStr(ctx, tmp, sizeof(tmp), name));
    return true;
}

/* Bintana patch 21: name what a failed call was calling, from the caller's
   bytecode -- the interpreter holds only the value, `undefined`, and
   `TypeError: not a function` sent a reader looking through every call on
   the line. Only for a call the interpreter made from that frame: `argv`
   must lie on its stack, or a native function (`map`, `forEach`) is the one
   calling, and the frame's own call is something else. Error path only. */
static bool bta_callee_name(JSContext *ctx, int argc, JSValueConst *argv,
                           char *buf, size_t size)
{
    JSStackFrame *sf = ctx->rt->current_stack_frame;
    JSFunctionBytecode *b = bta_frame_bytecode(sf);
    JSValue *stack_buf;
    uint16_t *levels = NULL;
    const uint8_t *bc;
    int pos, op, at, stack_size, call_argc;
    DynBuf out;
    bool ok = false;

    if (!b || !sf->cur_pc)
        return false;
    stack_buf = sf->var_buf + b->var_count;
    if ((const JSValue *)argv < stack_buf ||
        (const JSValue *)argv > stack_buf + b->stack_size)
        return false;
    bc = b->byte_code_buf;
    at = sf->cur_pc - bc;
    if (at <= 0 || at > b->byte_code_len)
        return false;
    /* the call is the instruction that ends where the frame stopped */
    for (pos = 0; pos < at; pos += short_opcode_info(bc[pos]).size) {
        if (pos + short_opcode_info(bc[pos]).size == at)
            break;
    }
    if (pos >= at)
        return false;
    op = bc[pos];
    switch (op) {
    case OP_call0: case OP_call1: case OP_call2: case OP_call3:
        call_argc = op - OP_call0;
        break;
    case OP_call: case OP_tail_call:
    case OP_call_method: case OP_tail_call_method:
        call_argc = get_u16(bc + pos + 1);
        break;
    default:
        return false;
    }
    if (call_argc != argc)
        return false;
    if (js_stack_levels(ctx, bc, b->byte_code_len, &stack_size, &levels)) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return false;
    }
    if (levels[pos] != 0xffff) {
        js_dbuf_init(ctx, &out);
        if (bta_describe_slot(ctx, b, levels, pos, levels[pos] - argc - 1,
                             &out, 0) &&
            !dbuf_putc(&out, '\0') && !out.error) {
            snprintf(buf, size, "%s", (const char *)out.buf);
            ok = true;
        }
        dbuf_free(&out);
    }
    js_free(ctx, levels);
    return ok;
}

#else

static bool bta_callee_name(JSContext *ctx, int argc, JSValueConst *argv,
                            char *buf, size_t size)
{
    return false;
}

#endif /* QJS_DISABLE_PARSER */

/* Bintana patch 21: say what was called and what was there instead, where the
   caller's bytecode says what was called; the old sentence where it does
   not. A member that is not there is the common case and the one worth its
   own sentence -- `Database has no function Open` -- since "Open is not a
   function" reads as if there were an Open of another kind. */
static JSValue bta_throw_not_callable(JSContext *ctx, JSValueConst func_obj,
                                      int argc, JSValueConst *argv)
{
    char name[128];
    const char *what, *dot;
    size_t len;

    if (!bta_callee_name(ctx, argc, argv, name, sizeof(name)))
        return JS_ThrowTypeErrorNotAFunction(ctx);
    len = strlen(name);
    dot = strrchr(name, '.');
    if (JS_IsUndefined(func_obj) && dot && name[len - 1] != ']')
        return JS_ThrowTypeError(ctx, "%.*s has no function %s",
                                 (int)(dot - name), name, dot + 1);
    switch (JS_VALUE_GET_NORM_TAG(func_obj)) {
    case JS_TAG_UNDEFINED: what = "undefined"; break;
    case JS_TAG_NULL:      what = "null"; break;
    case JS_TAG_BOOL:      what = "a boolean"; break;
    case JS_TAG_INT:
    case JS_TAG_FLOAT64:   what = "a number"; break;
    case JS_TAG_SHORT_BIG_INT:
    case JS_TAG_BIG_INT:   what = "a bigint"; break;
    case JS_TAG_STRING:
    case JS_TAG_STRING_ROPE: what = "a string"; break;
    case JS_TAG_SYMBOL:    what = "a symbol"; break;
    default:               what = "an object"; break;
    }
    return JS_ThrowTypeError(ctx, "%s is %s, not a function", name, what);
}
