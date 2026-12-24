/* Bintana patch 22: a form's controls as bare names in its methods.
 *
 * `Btn1` in an instance method of a class whose `.form` declares it compiles to
 * `<form>.Btn1`, and `<form>` is a local of the method that takes `this` before
 * its first statement.  A function inside the method captures it like any other
 * local -- it is not that function's own `this`, which is the point -- and
 * everything downstream already knows how to compile `a.b`.
 *
 * `<form>` is no identifier the lexer can produce, so nothing collides with it.
 * See JS_SetFormScopeHandler in quickjs.h. */

void JS_SetFormScopeHandler(JSRuntime *rt, JSFormScopeHandler *cb, void *opaque)
{
    rt->bta.form_scope        = cb;
    rt->bta.form_scope_opaque = opaque;
}

void JS_GetFormScopeHandler(JSRuntime *rt, JSFormScopeHandler **cb, void **opaque)
{
    *cb     = rt->bta.form_scope;
    *opaque = rt->bta.form_scope_opaque;
}

void JS_SetFormUseHandler(JSRuntime *rt, JSFormUseHandler *cb, void *opaque)
{
    rt->bta.form_use        = cb;
    rt->bta.form_use_opaque = opaque;
}

#ifndef QJS_DISABLE_PARSER

/* From here to the class's `}` the names of its `.form` are in scope for its
 * methods.  They are asked for once, and copied into atoms so that the
 * identifier path is a comparison per name.  The heritage is behind: it belongs
 * to whatever encloses the class. */
static void bta_form_open(JSParseState *s, BtaClass *c, JSAtom name)
{
    JSContext         *ctx = s->ctx;
    JSRuntime         *rt  = ctx->rt;
    const char *const *names = NULL;
    int                i, count = 0;

    s->bta.form = NULL;
    if (name != JS_ATOM_NULL && rt->bta.form_scope)
        names = rt->bta.form_scope(ctx, name, s->filename, &count,
                                   rt->bta.form_scope_opaque);
    if (!names || count <= 0)
        return;
    c->names = js_malloc(ctx, count * sizeof(*c->names));
    if (!c->names)
        return;
    for (i = 0; i < count; i++)
        c->names[i] = JS_NewAtom(ctx, names[i]);
    c->count    = count;
    c->name     = name;
    s->bta.form = c;
}

static void bta_form_close(JSParseState *s, BtaClass *c)
{
    int i;

    for (i = 0; i < c->count; i++)
        JS_FreeAtom(s->ctx, c->names[i]);
    js_free(s->ctx, c->names);
    s->bta.form = c->outer;
}

/* Which functions see the names: an instance member of the class -- not its
 * constructor, which runs before the controls exist, nor a static one, whose
 * `this` is the class -- and whatever is inside one that does. */
static void bta_form_function(JSParseState *s, BtaFunction *f, JSFunctionDef *fd)
{
    if (f->form_method) {
        fd->bta.form_class = JS_DupAtom(s->ctx, s->bta.form->name);
        fd->bta.form_this  = true;
    } else if (s->bta.form && fd->parent &&
               fd->parent->bta.form_class != JS_ATOM_NULL) {
        if (fd->func_type == JS_PARSE_FUNC_ARROW) {
            /* an arrow inherits the form's `this` and whatever `<form>` its
             * parent can reach */
            fd->bta.form_class = JS_DupAtom(s->ctx, fd->parent->bta.form_class);
            fd->bta.form_this  = fd->parent->bta.form_this;
            fd->bta.form_local = fd->parent->bta.form_local;
        } else if (fd->parent->bta.form_local) {
            /* a plain function captures `<form>`, never the form's `this` */
            fd->bta.form_class = JS_DupAtom(s->ctx, fd->parent->bta.form_class);
            fd->bta.form_local = true;
        }
    }
}

/* The method's `<form>`, after the directives and before the first statement.
 * In the scope of the body and not add_var's scope 0: a nested function looks
 * for an enclosing local from the body scope up, and would not find it.
 * A method's parameter expressions are parsed before it is bound and reach
 * the form through `this` instead. */
static int bta_form_bind(JSParseState *s, BtaFunction *f)
{
    int idx;

    if (!f->form_method)
        return 0;
    idx = add_scope_var(s->ctx, s->cur_func, JS_ATOM_bta_form, JS_VAR_NORMAL);
    if (idx < 0)
        return -1;
    s->cur_func->bta.form_local = true;
    emit_op(s, OP_push_this);
    emit_op(s, OP_put_loc);
    emit_u16(s, idx);
    return 0;
}

/* Whether the bare name at `at` is a control, and then compiled as one: the
 * form declares it and nothing in this function does -- a parameter, a `var`,
 * or a `let`/`const` of a scope that is open.  **A declaration further down the
 * same block is not seen**, because the parser has not read it yet.
 *
 * The OP_get_field takes the reference `name` holds. */
static bool bta_control(JSParseState *s, JSAtom name, const BtaMark *at)
{
    JSContext     *ctx = s->ctx;
    JSFunctionDef *fd  = s->cur_func;
    BtaClass      *form = s->bta.form;
    int            i;

    if (!form || fd->bta.form_class == JS_ATOM_NULL ||
        (!fd->bta.form_local && !fd->bta.form_this))
        return false;
    for (i = 0; i < form->count && form->names[i] != name; i++)
        ;
    if (i == form->count || find_arg(ctx, fd, name) >= 0 ||
        find_var(ctx, fd, name) >= 0 ||
        find_lexical_decl(ctx, fd, name, fd->scope_first, true) >= 0)
        return false;

    if (ctx->rt->bta.form_use)
        ctx->rt->bta.form_use(ctx, ctx->rt->bta.form_use_opaque, name, at->line,
                              (int)(at->ptr - at->line_start) + 1);

    if (fd->bta.form_local) {
        emit_op(s, OP_scope_get_var);
        emit_atom(s, JS_ATOM_bta_form);
        emit_u16(s, fd->scope_level);
    } else {
        /* a method's parameter expression: `<form>` is bound only in the body,
           and `this` is the form there */
        emit_op(s, OP_scope_get_var);
        emit_atom(s, JS_ATOM_this);
        emit_u16(s, 0);
    }
    emit_op(s, OP_get_field);
    emit_u32(s, name);
    fd->bta.control_pos = fd->last_opcode_pos;
    fd->bta.control     = *at;
    return true;
}

/* **A bare control is read and nothing else.**  `Btn1.Text = ...` is a property
 * of the control; `Btn1 = ...`, `++Btn1`, `[Btn1] = ...`, `for (Btn1 of ...)`
 * and `delete Btn1` would replace or remove the one the `.form` bound, and
 * `this.Btn1 = ...` is how to say that.
 *
 * Asked where the parser turns what it just compiled into a target, which is
 * get_lvalue for every spelling of an assignment and js_parse_delete for the
 * other: the target is a bare control when its last opcode is the one
 * bta_control emitted. */
static int bta_refuse_control(JSParseState *s, int tok)
{
    JSFunctionDef *fd = s->cur_func;
    char           buf[ATOM_GET_STR_BUF_SIZE];
    const char    *name;

    if (!fd->bta.control_pos || fd->last_opcode_pos != fd->bta.control_pos ||
        get_prev_opcode(fd) != OP_get_field)
        return 0;
    name = JS_AtomGetStr(s->ctx, buf, sizeof(buf),
                         get_u32(fd->byte_code.buf + fd->last_opcode_pos + 1));
    if (tok == TOK_DELETE)
        return bta_error_at(s, &fd->bta.control, "cannot delete the form's '%s': "
                            "write this.%s if you mean the control's property",
                            name, name);
    if (tok == TOK_FOR)
        return bta_error_at(s, &fd->bta.control, "the form's '%s' is read-only: a "
                            "for loop cannot assign it; write this.%s if you "
                            "mean it", name, name);
    return bta_error_at(s, &fd->bta.control, "the form's '%s' is read-only: write "
                        "this.%s = ... to replace it", name, name);
}

#endif /* QJS_DISABLE_PARSER */
