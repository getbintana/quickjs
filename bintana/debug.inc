/*
 * Bintana patch 4: what a debugger needs, which the frames already held.
 *
 * Everything here reads structures QuickJS keeps for its own backtraces --
 * `JSStackFrame` has every frame's arguments and locals, `JSFunctionBytecode`
 * has their names and the pc2line table -- and hands the answers back as
 * ordinary JS values, so an embedder frees them with `JS_FreeValue` and needs
 * no view of a type declared in quickjs.c.
 *
 * `pc` is passed in rather than read off the frame: `sf->cur_pc` is only
 * written when a frame calls out, so the frame that is *running* has a stale
 * one.  The interpreter hands the debug handler the pc it is about to execute,
 * and that is the only place the top frame's position exists.
 *
 * See JS_SetDebugHandler in quickjs.h, and runtime/src/bta_debug.c.
 */

/* How many names a frame declares: the arguments, then the variables. */
static int bta_own_count(JSFunctionBytecode *b)
{
    return b->vardefs ? b->arg_count + b->var_count : 0;
}

/* Where the value of the frame's own name `i` is.  A captured variable lives
 * in a JSVarRef and not in the frame's slot, the indirection the interpreter
 * itself uses for it. */
static JSValue *bta_own_slot(JSStackFrame *sf, JSFunctionBytecode *b, int i)
{
    JSVarDef *vd = &b->vardefs[i];

    if (i < b->arg_count)
        return &sf->arg_buf[i];
    if (vd->is_captured && sf->var_refs && sf->var_refs[vd->var_ref_idx])
        return sf->var_refs[vd->var_ref_idx]->pvalue;
    return &sf->var_buf[i - b->arg_count];
}

/* The same for a name the function reaches from outside itself: what an
 * enclosing function declared, and in a module every top-level name the module
 * keeps to itself.  NULL for a slot the function has not got. */
static JSValue *bta_closure_slot(JSStackFrame *sf, JSFunctionBytecode *b, int k)
{
    JSVarRef **refs = JS_VALUE_GET_OBJ(sf->cur_func)->u.func.var_refs;

    return refs && refs[k] ? refs[k]->pvalue : NULL;
}

/*
 * Whether a name is one the program wrote, and so one a debugger shows and an
 * expression can take as a parameter.  `this` is not -- see bta_frame_this --
 * nor are the compiler's own (`new.target`, `this.active_func`, `<ret>`),
 * which are spelled so that no identifier can be.
 */
static bool bta_plain_name(JSContext *ctx, JSAtom atom)
{
    const char *s, *p;
    bool        ok;

    if (atom == JS_ATOM_NULL || atom == JS_ATOM_this)
        return false;
    s = JS_AtomToCString(ctx, atom);
    if (!s) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return false;
    }
    ok = s[0] != '\0' && !(s[0] >= '0' && s[0] <= '9');
    for (p = s; ok && *p; p++) {
        unsigned char c = (unsigned char)*p;
        ok = c >= 0x80 || c == '_' || c == '$' || (c >= '0' && c <= '9') ||
             (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    }
    JS_FreeCString(ctx, s);
    return ok;
}

/* What `this` is in a frame.  An arrow's is the one it captured, and a
 * function whose `this` something captured, or a derived class's, keeps it in
 * a local of that name -- which holds nothing before `super()`. */
static JSValueConst bta_frame_this(JSStackFrame *sf, JSFunctionBytecode *b)
{
    int i;

    for (i = 0; i < b->closure_var_count; i++) {
        JSValue *at;

        if (b->closure_var[i].var_name != JS_ATOM_this)
            continue;
        at = bta_closure_slot(sf, b, i);
        if (at && JS_VALUE_GET_TAG(*at) != JS_TAG_UNINITIALIZED)
            return *at;
    }
    for (i = 0; i < bta_own_count(b); i++) {
        JSValue *at;

        if (b->vardefs[i].var_name != JS_ATOM_this)
            continue;
        at = bta_own_slot(sf, b, i);
        if (JS_VALUE_GET_TAG(*at) != JS_TAG_UNINITIALIZED &&
            JS_VALUE_GET_TAG(*at) != JS_TAG_UNDEFINED)
            return *at;
    }
    return sf->bta.this_obj;
}

/*
 * Where frame 0 is.
 *
 * The topmost frame that is running *code*, which is not always the topmost
 * frame: a throw is reported from inside `Error`'s own constructor, and a
 * native frame has no line, no locals and nothing a debugger can say about it.
 * Skipping them here rather than at each caller is what keeps one numbering --
 * `JS_DebugBacktrace` counts from the same place `JS_DebugLocals` and
 * `JS_DebugEval` index into, so `frame: 1` means the same frame in all three.
 *
 * Only at the top. A native frame *between* two JavaScript ones is a real part
 * of the stack -- a callback called from C -- and is reported as `(native)`.
 */
static JSStackFrame *bta_frame_first(JSRuntime *rt)
{
    JSStackFrame *sf = rt->current_stack_frame;

    while (sf && !bta_frame_bytecode(sf))
        sf = sf->prev_frame;

    return sf;
}

/* The frame `index` steps up from the first one running code, or NULL. */
static JSStackFrame *bta_frame_at(JSRuntime *rt, int index)
{
    JSStackFrame *sf = bta_frame_first(rt);

    while (sf && index > 0) {
        sf = sf->prev_frame;
        index--;
    }
    return sf;
}

/*
 * The running frame's file and line, and nothing else built.
 *
 * This is what runs per opcode while a debugger is installed, so it returns
 * the filename as an atom: comparing atoms is comparing integers, and the
 * caller only needs a string once it has decided to stop.
 *
 * The line comes from a table kept on the function: `find_line_num` reads
 * pc2line from the start of the function every time, which per opcode made a
 * loop under a debugger 30 times slower than without one, and per line still
 * cost a walk of the function. `bta_line_table` decodes it once into runs of
 * one line each -- QuickJS writes an entry per expression, for the column, so
 * a line is several -- and a lookup is a binary search answering the run's
 * pcs as well, which the frame keeps beside `debug_line`.
 */
typedef struct BtaLineRun {
    uint32_t pc;                    /* where the run starts */
    int      line;
} BtaLineRun;

static bool bta_line_table(JSRuntime *rt, JSFunctionBytecode *b)
{
    const uint8_t *p = b->pc2line_buf, *p_end;
    uint32_t       pc = 0, val;
    int            line_num = b->line_num, new_line_num, ret, n = 1, cap = 16;
    int32_t        v;
    unsigned int   op;
    BtaLineRun    *runs;

    if (b->bta.lines)
        return true;
    if (!p)
        return false;

    runs = js_malloc_rt(rt, cap * sizeof(*runs));
    if (!runs)
        return false;
    runs[0].pc   = 0;
    runs[0].line = line_num;

    p_end = p + b->pc2line_len;
    while (p < p_end) {
        op = *p++;
        if (op == 0) {
            ret = get_leb128(&val, p, p_end);
            if (ret < 0)
                goto fail;
            pc += val;
            p += ret;
            ret = get_sleb128(&v, p, p_end);
            if (ret < 0)
                goto fail;
            p += ret;
            new_line_num = line_num + v;
        } else {
            op -= PC2LINE_OP_FIRST;
            pc += (op / PC2LINE_RANGE);
            new_line_num = line_num + (op % PC2LINE_RANGE) + PC2LINE_BASE;
        }
        ret = get_sleb128(&v, p, p_end);    /* the column, not wanted here */
        if (ret < 0)
            goto fail;
        p += ret;

        if (new_line_num != line_num) {
            if (runs[n - 1].pc == pc) {     /* two entries at one pc: the last wins */
                runs[n - 1].line = new_line_num;
            } else {
                if (n == cap) {
                    BtaLineRun *more = js_realloc_rt(rt, runs, 2 * cap * sizeof(*runs));
                    if (!more)
                        goto fail;
                    runs = more;
                    cap *= 2;
                }
                runs[n].pc   = pc;
                runs[n].line = new_line_num;
                n++;
            }
        }
        line_num = new_line_num;
    }
    b->bta.lines      = runs;
    b->bta.line_count = n;
    return true;

 fail:
    js_free_rt(rt, runs);
    return false;
}

static int bta_line_range(JSRuntime *rt, JSFunctionBytecode *b,
                          uint32_t pc_value, uint32_t *lo, uint32_t *hi)
{
    int first = 0, last;

    *lo = 0;
    *hi = 0;                        /* empty: the next opcode asks again */
    if (!bta_line_table(rt, b))
        return b->line_num;

    /* The last run that starts at or before the pc. */
    last = b->bta.line_count - 1;
    while (first < last) {
        int mid = (first + last + 1) / 2;

        if (b->bta.lines[mid].pc <= pc_value)
            first = mid;
        else
            last = mid - 1;
    }
    *lo = b->bta.lines[first].pc;
    *hi = first + 1 < b->bta.line_count ? b->bta.lines[first + 1].pc : UINT32_MAX;
    return b->bta.lines[first].line;
}

bool JS_DebugPosition(JSContext *ctx, const uint8_t *pc, JSAtom *file, int *line)
{
    JSStackFrame       *sf = ctx->rt->current_stack_frame;
    JSFunctionBytecode *b  = bta_frame_bytecode(sf);
    uint32_t            off;
    int                 at;

    if (!b || !pc)
        return false;

    off = (uint32_t)(pc - b->byte_code_buf);
    if (off >= sf->bta.pc_lo && off < sf->bta.pc_hi)
        return false;               /* inside the line already found */

    at = bta_line_range(ctx->rt, b, off, &sf->bta.pc_lo, &sf->bta.pc_hi);
    if (at == -1 || at == sf->bta.line)
        return false;               /* the same line as the opcode before it */

    sf->bta.line = at;
    *file = b->filename;
    *line = at;
    return true;
}

/*
 * Every line of a compiled function that has an opcode of its own, and of every
 * function nested inside it -- which is what a debugger has to know before it
 * can honour "put a breakpoint on line 9".
 *
 * It exists because the answer is not "every line with code on it": QuickJS
 * emits a pc2line entry where the line *changes*, so two statements the
 * compiler runs together share one, and `let total = 0;` under
 * `function Main() {` never gets a line of its own. A breakpoint there would
 * arm and never fire, silently, which is the failure a debugger cannot have.
 * With this the caller moves it to the next line that exists, the way every
 * editor does.
 *
 * It reads the table JS_DebugPosition stops by, so the two cannot disagree,
 * and recurses over `cpool`, where a function's nested functions live.
 */
static void bta_lines_of(JSContext *ctx, JSValueConst func, JSValueConst out,
                         uint32_t *n)
{
    JSFunctionBytecode *b = bta_compiled_bytecode(func);
    int                 i;

    if (!b)
        return;

    /* The function's own first line, which is where its prologue runs. */
    JS_SetPropertyUint32(ctx, out, (*n)++, JS_NewInt32(ctx, b->line_num));
    if (bta_line_table(ctx->rt, b))
        for (i = 0; i < b->bta.line_count; i++)
            JS_SetPropertyUint32(ctx, out, (*n)++,
                                 JS_NewInt32(ctx, b->bta.lines[i].line));

    for (i = 0; i < b->cpool_count; i++)
        bta_lines_of(ctx, b->cpool[i], out, n);
}

JSValue JS_DebugLines(JSContext *ctx, JSValueConst compiled)
{
    JSValue  out = JS_NewArray(ctx);
    uint32_t n = 0;

    if (!JS_IsException(out))
        bta_lines_of(ctx, compiled, out, &n);
    return out;
}

int JS_DebugDepth(JSRuntime *rt)
{
    JSStackFrame *sf;
    int           n = 0;

    for (sf = rt->current_stack_frame; sf != NULL; sf = sf->prev_frame)
        n++;

    return n;
}

/*
 * The stack as `[{ Name, File, Line, Column }]`, innermost first.
 *
 * A native frame keeps its name and has no place, which is the same thing a
 * traceback prints as `(native)` -- reporting it rather than skipping it is
 * what makes the frame numbering here the same one `JS_DebugLocals` counts.
 */
JSValue JS_DebugBacktrace(JSContext *ctx, const uint8_t *pc)
{
    JSRuntime    *rt = ctx->rt;
    JSStackFrame *sf;
    JSValue       out = JS_NewArray(ctx);
    uint32_t      i = 0;

    if (JS_IsException(out))
        return out;

    for (sf = bta_frame_first(rt); sf != NULL; sf = sf->prev_frame, i++) {
        JSFunctionBytecode *b = bta_frame_bytecode(sf);
        JSValue             frame = JS_NewObject(ctx);
        const char         *name = get_func_name(ctx, sf->cur_func);

        JS_SetPropertyStr(ctx, frame, "Name",
                          JS_NewString(ctx, name && *name ? name : "<anonymous>"));
        JS_FreeCString(ctx, name);

        /* The running frame's position is the pc handed in; every frame above
           it was interrupted at a call and wrote `cur_pc` on the way out.
           With no pc at all -- which is what a throw hands in -- even the
           running frame has to fall back on `cur_pc`, and that one points past
           the instruction rather than at it. */
        bool           own = (i == 0 && pc != NULL);
        const uint8_t *at  = own ? pc : sf->cur_pc;

        if (b && at) {
            int      line, column;
            uint32_t off = (uint32_t)(at - b->byte_code_buf) - (own ? 0 : 1);
            const char *file;

            line = find_line_num(ctx, b, off, &column);
            file = b->filename ? JS_AtomToCString(ctx, b->filename) : NULL;

            JS_SetPropertyStr(ctx, frame, "File",
                              JS_NewString(ctx, file ? file : ""));
            JS_FreeCString(ctx, file);
            JS_SetPropertyStr(ctx, frame, "Line", JS_NewInt32(ctx, line));
            JS_SetPropertyStr(ctx, frame, "Column", JS_NewInt32(ctx, column));
        } else {
            JS_SetPropertyStr(ctx, frame, "File", JS_NewString(ctx, ""));
            JS_SetPropertyStr(ctx, frame, "Line", JS_NewInt32(ctx, 0));
            JS_SetPropertyStr(ctx, frame, "Column", JS_NewInt32(ctx, 0));
        }
        JS_SetPropertyUint32(ctx, out, i, frame);
    }
    return out;
}

/* One row of JS_DebugLocals. */
static void bta_local_row(JSContext *ctx, JSValueConst out, uint32_t *n,
                          JSAtom name, JSValueConst value, bool argument,
                          bool closure)
{
    JSValue row = JS_NewObject(ctx);

    JS_SetPropertyStr(ctx, row, "Name", JS_AtomToString(ctx, name));
    JS_SetPropertyStr(ctx, row, "Value", js_dup(value));
    JS_SetPropertyStr(ctx, row, "Argument", JS_NewBool(ctx, argument));
    if (closure)
        JS_SetPropertyStr(ctx, row, "Closure", JS_TRUE);
    JS_SetPropertyUint32(ctx, out, (*n)++, row);
}

/*
 * One frame's arguments and locals, as `[{ Name, Value, Argument }]`, in the
 * order the function declares them; then what it reaches from outside itself,
 * marked `Closure` -- a module's private names are all of this kind -- less
 * what a name of its own hides, as it does in the code; and `this` last.
 *
 * A `let` before its declaration is reached holds the hole, and showing it as
 * anything but absent would be a lie about the program.
 */
JSValue JS_DebugLocals(JSContext *ctx, int index)
{
    JSStackFrame       *sf = bta_frame_at(ctx->rt, index);
    JSFunctionBytecode *b  = bta_frame_bytecode(sf);
    JSValue             out = JS_NewArray(ctx);
    uint32_t            n = 0;
    int                 i, k;

    if (JS_IsException(out) || !b || !b->vardefs)
        return out;

    for (i = 0; i < bta_own_count(b); i++) {
        JSAtom   atom = b->vardefs[i].var_name;
        JSValue *at   = bta_own_slot(sf, b, i);

        if (JS_VALUE_GET_TAG(*at) != JS_TAG_UNINITIALIZED &&
            bta_plain_name(ctx, atom))
            bta_local_row(ctx, out, &n, atom, *at, i < b->arg_count, false);
    }

    for (i = 0; i < b->closure_var_count; i++) {
        JSAtom   atom = b->closure_var[i].var_name;
        JSValue *at   = bta_closure_slot(sf, b, i);

        if (!at || JS_VALUE_GET_TAG(*at) == JS_TAG_UNINITIALIZED ||
            !bta_plain_name(ctx, atom))
            continue;
        for (k = 0; k < bta_own_count(b); k++)
            if (b->vardefs[k].var_name == atom)
                break;
        if (k == bta_own_count(b))
            bta_local_row(ctx, out, &n, atom, *at, false, true);
    }

    bta_local_row(ctx, out, &n, JS_ATOM_this, bta_frame_this(sf, b), false, false);
    return out;
}

/* The names an expression can use and their values, as the parameters and the
 * arguments of the function it is wrapped in. */
typedef struct BtaEvalScope {
    DynBuf   src;
    JSAtom  *names;
    JSValue *values;
    int      count;
} BtaEvalScope;

/* One more, unless it is no name or one already there hides it: a function
 * cannot take the same parameter twice under strict mode. */
static void bta_eval_name(JSContext *ctx, BtaEvalScope *e, JSAtom atom,
                          JSValueConst value)
{
    const char *name;
    int         i;

    for (i = 0; i < e->count; i++)
        if (e->names[i] == atom)
            return;
    if (!bta_plain_name(ctx, atom))
        return;
    name = JS_AtomToCString(ctx, atom);
    if (!name) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return;
    }
    if (e->count)
        dbuf_putc(&e->src, ',');
    dbuf_putstr(&e->src, name);
    JS_FreeCString(ctx, name);

    /* A `let` before its declaration holds the hole, which cannot be passed
     * anywhere: undefined is what naming it should answer. */
    e->names[e->count]    = JS_DupAtom(ctx, atom);
    e->values[e->count++] = JS_VALUE_GET_TAG(value) == JS_TAG_UNINITIALIZED
                            ? JS_UNDEFINED : js_dup(value);
}

/*
 * Bintana patch 22: the names of a form's `.form`, so `Btn1.Text` in the immediate
 * window means what it means in the method.
 *
 * The bytecode keeps the form class, the form-scope handler answers its names,
 * and the hidden `<form>` local -- the method's own, or the one a nested
 * function captured -- holds the object they are read from.  Stopped at the
 * method's first statement the local is not set yet, and the form is `this`.
 * NULL for a frame with no form (a static member, a constructor, an ordinary
 * function).
 */
static const char *const *bta_eval_form(JSContext *ctx, JSStackFrame *sf,
                                        JSFunctionBytecode *b, int *count,
                                        JSValue *form)
{
    JSRuntime         *rt = ctx->rt;
    const char *const *names;
    const char        *file;
    JSValueConst       held = JS_UNDEFINED;
    int                i;

    if (b->bta.form_class == JS_ATOM_NULL || !rt->bta.form_scope)
        return NULL;
    for (i = 0; i < b->closure_var_count; i++) {
        JSValue *at = bta_closure_slot(sf, b, i);

        if (at && b->closure_var[i].var_name == JS_ATOM_bta_form)
            held = *at;
    }
    for (i = 0; i < bta_own_count(b); i++) {
        if (b->vardefs[i].var_name != JS_ATOM_bta_form)
            continue;
        held = *bta_own_slot(sf, b, i);
        if (!JS_IsObject(held))
            held = bta_frame_this(sf, b);
    }
    if (!JS_IsObject(held))
        return NULL;

    file  = JS_AtomToCString(ctx, b->filename);
    names = rt->bta.form_scope(ctx, b->bta.form_class, file, count,
                                   rt->bta.form_scope_opaque);
    JS_FreeCString(ctx, file);
    if (!names || *count <= 0) {
        *count = 0;
        return NULL;
    }
    *form = js_dup(held);
    return names;
}

/*
 * An expression, evaluated where the program is standing.
 *
 * It is wrapped in a function of the frame's own names and called with the
 * frame's own values.  What it can name is then **exactly what
 * `JS_DebugLocals` shows**, which is the property worth having: the panel and
 * the box agree by construction.  `this` is the call's `this` and not a
 * parameter, so `this.Ok.Text` reads as it does in the code.
 *
 * A *direct* eval, the one that sees an enclosing scope, is not enough: it is
 * compiled against a lexical scope index the compiler writes into each
 * `OP_eval`, there is no such number for an arbitrary pc, and without one a
 * `let` or a `const` is not in scope -- which is almost every name there is.
 *
 * The limit is that names are the function's and not a block's: of two `let i`
 * in nested blocks the first declared is the one read.
 *
 * The result is the expression's value, or an exception -- which is the
 * caller's to catch and report, since a debugger asking a question must never
 * leave one behind for the program to find.
 */
JSValue JS_DebugEval(JSContext *ctx, int index, const char *expr)
{
    JSStackFrame       *sf = bta_frame_at(ctx->rt, index);
    JSFunctionBytecode *b  = bta_frame_bytecode(sf);
    BtaEvalScope        e  = { 0 };
    JSValue             fn, out = JS_EXCEPTION;
    int                 i, room;

    if (!b)
        return JS_ThrowTypeError(ctx, "no frame %d to evaluate in", index);

    room = bta_own_count(b) + b->closure_var_count + 1;
    /* Bintana patch 22: and the controls of the method's form. */
    JSValue            form = JS_UNDEFINED;
    int                form_count = 0;
    const char *const *form_names = bta_eval_form(ctx, sf, b, &form_count, &form);

    room += form_count;
    js_dbuf_init(ctx, &e.src);
    e.names  = js_malloc(ctx, sizeof(*e.names) * room);
    e.values = js_malloc(ctx, sizeof(*e.values) * room);
    if (!e.names || !e.values)
        goto done;

    /* The nearest first, since the first of a spelling is the one kept. */
    dbuf_putstr(&e.src, "(function(");
    for (i = 0; i < bta_own_count(b); i++)
        bta_eval_name(ctx, &e, b->vardefs[i].var_name, *bta_own_slot(sf, b, i));
    for (i = 0; i < b->closure_var_count; i++) {
        JSValue *at = bta_closure_slot(sf, b, i);

        if (at)
            bta_eval_name(ctx, &e, b->closure_var[i].var_name, *at);
    }
    for (i = 0; form_names && i < form_count; i++) {
        JSAtom  atom = JS_NewAtom(ctx, form_names[i]);
        JSValue v    = atom != JS_ATOM_NULL ? JS_GetProperty(ctx, form, atom)
                                            : JS_EXCEPTION;

        if (JS_IsException(v)) {
            JS_FreeValue(ctx, JS_GetException(ctx));
            v = JS_UNDEFINED;
        }
        bta_eval_name(ctx, &e, atom, v);
        JS_FreeValue(ctx, v);
        JS_FreeAtom(ctx, atom);
    }
    dbuf_putstr(&e.src, "){return (");
    dbuf_putstr(&e.src, expr);
    dbuf_putstr(&e.src, ");})");
    dbuf_putc(&e.src, '\0');
    if (dbuf_error(&e.src)) {
        JS_ThrowOutOfMemory(ctx);
        goto done;
    }

    fn = JS_Eval(ctx, (char *)e.src.buf, e.src.size - 1, "<debug>",
                 JS_EVAL_TYPE_GLOBAL);
    if (!JS_IsException(fn)) {
        out = JS_Call(ctx, fn, bta_frame_this(sf, b), e.count, vc(e.values));
        JS_FreeValue(ctx, fn);
    }

 done:
    for (i = 0; i < e.count; i++) {
        JS_FreeAtom(ctx, e.names[i]);
        JS_FreeValue(ctx, e.values[i]);
    }
    js_free(ctx, e.names);
    js_free(ctx, e.values);
    dbuf_free(&e.src);
    JS_FreeValue(ctx, form);
    return out;
}

/*
 * Writing a local back, by name.  A name that is not there answers false
 * rather than throwing: which names exist is a question the caller has already
 * asked.  `value` is the callee's on every road.
 */
bool JS_DebugSetLocal(JSContext *ctx, int index, const char *name, JSValue value)
{
    JSStackFrame       *sf = bta_frame_at(ctx->rt, index);
    JSFunctionBytecode *b  = bta_frame_bytecode(sf);
    JSAtom              want;
    int                 i;
    bool                done = false;

    want = b ? JS_NewAtom(ctx, name) : JS_ATOM_NULL;
    if (want != JS_ATOM_NULL) {
        for (i = 0; !done && i < bta_own_count(b); i++) {
            if (b->vardefs[i].var_name != want)
                continue;
            set_value(ctx, bta_own_slot(sf, b, i), value);
            done = true;
        }
        JS_FreeAtom(ctx, want);
    }
    if (!done)
        JS_FreeValue(ctx, value);
    return done;
}

void JS_SetDebugHandler(JSRuntime *rt, JSDebugHandler *cb, void *opaque)
{
    rt->bta.debug = cb;
    rt->bta.debug_opaque  = opaque;
}

void JS_DebugStopOnThrow(JSRuntime *rt, bool on)
{
    rt->bta.debug_on_throw = on;
}

static void bta_free_bytecode(JSRuntime *rt, JSFunctionBytecode *b)
{
    js_free_rt(rt, b->bta.lines);
    JS_FreeAtomRT(rt, b->bta.form_class);       /* Bintana patch 22 */
}
