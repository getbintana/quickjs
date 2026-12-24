/* Bintana patch 6: the declarations of a source, for an editor.  See
 * JS_SetSymbolHandler in quickjs.h for what is reported.
 *
 * The parser calls in at the few places a declaration goes through, and what
 * each needs to remember between two of them is a struct on its own stack. */

void JS_SetSymbolHandler(JSRuntime *rt, JSSymbolHandler *cb, void *opaque)
{
    rt->bta.symbol        = cb;
    rt->bta.symbol_opaque = opaque;
}

#ifndef QJS_DISABLE_PARSER

/* ------------------------------------------------------------- reporting --- */

/* One declaration.  Its name is `name`, or for a JS_SYMBOL_ASSIGNED the text of
 * `target` with `.name` after it when there is one. */
typedef struct BtaSymbol {
    JSSymbolKind kind;
    JSAtom name, parent, base;
    BtaSpan target, doc;
    const JSFunctionDef *fd;    /* whose parameters it has */
    int line, end_line;
} BtaSymbol;

/* An atom as a string the caller frees; NULL for no atom.  A conversion that
 * fails is this file's exception and not the parser's: it is consumed, the
 * field is left empty and the compile carries on. */
static const char *bta_symbol_text(JSContext *ctx, JSAtom atom)
{
    const char *text;

    if (atom == JS_ATOM_NULL)
        return NULL;
    text = JS_AtomToCString(ctx, atom);
    if (!text)
        JS_FreeValue(ctx, JS_GetException(ctx));
    return text;
}

static char *bta_span_text(JSContext *ctx, BtaSpan span, const char *member)
{
    size_t n = span.end - span.start;
    char  *text;

    if (!span.start)
        return NULL;
    text = js_malloc(ctx, n + (member ? strlen(member) + 1 : 0) + 1);
    if (!text) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return NULL;
    }
    memcpy(text, span.start, n);
    text[n] = '\0';
    if (member)
        strcat(strcat(text, "."), member);
    return text;
}

static void bta_report(JSParseState *s, const BtaSymbol *y)
{
    JSContext  *ctx = s->ctx;
    JSRuntime  *rt  = ctx->rt;
    const char *name, *parent, *base;
    char       *target, *doc, params[sizeof(y->fd->bta.params) + 4] = "";

    if (!rt->bta.symbol)
        return;

    name   = bta_symbol_text(ctx, y->name);
    target = bta_span_text(ctx, y->target, name);

    /* A scope may be anonymous -- an arrow, a function expression -- and is
     * still a scope; every other kind is a name or nothing. */
    if (name || target || y->kind == JS_SYMBOL_SCOPE) {
        parent = bta_symbol_text(ctx, y->parent);
        base   = bta_symbol_text(ctx, y->base);
        doc    = bta_span_text(ctx, y->doc, NULL);

        /* **The parentheses go on here**, so what the embedder receives is the
         * spelling a declaration uses, which is also what a class's own
         * `Signatures` says.  With no parameters it is `()` and not "": the
         * second reads as a property.  A top-level function alone says "". */
        if (y->fd && (y->fd->bta.params_len || y->kind != JS_SYMBOL_FUNCTION))
            snprintf(params, sizeof(params), "(%s)", y->fd->bta.params);

        rt->bta.symbol(rt->bta.symbol_opaque, y->kind,
                       target ? target : name ? name : "",
                       parent ? parent : "", base ? base : "", params,
                       y->line, y->end_line, doc ? doc : "");
        JS_FreeCString(ctx, parent);
        JS_FreeCString(ctx, base);
        js_free(ctx, doc);
    }
    JS_FreeCString(ctx, name);
    js_free(ctx, target);
}

/* Every declaration a name can come from -- a `let`, a `const`, a `var`, a
 * `catch` binding, each name a destructuring declares, the variable of a
 * `for...of` -- goes through js_define_var, which calls this with the name read:
 * the line is the previous token's. */
static void bta_variable(JSParseState *s, JSAtom name)
{
    bta_report(s, &(BtaSymbol){ .kind = JS_SYMBOL_VARIABLE, .name = name,
                                .line = s->last_line_num });
}

/* --------------------------------------------------------- documentation --- */

/* A comment that opens with two stars, and is not the empty one, is kept for
 * the declaration after it.  The lexer calls this at the comment's end, with
 * the token still at its start. */
static void bta_doc_comment(JSParseState *s, const uint8_t *end)
{
    const uint8_t *start = s->token.ptr;

    if (start[2] != '*' || start[3] == '/')
        return;
    s->bta.doc      = (BtaSpan){ start + 3, end };
    s->bta.doc_line = s->line_num;
}

/* That comment, when it belongs to a declaration on `line` that starts at the
 * current token: it ends on that line or the one before, and there is nothing
 * between the two but words, dots, `=` and space -- `static`, `get`,
 * `function`, `Ide.Name =`.  The line alone is not enough: a comment at the end
 * of one method's body sits on the line before the next method. */
static BtaSpan bta_look_doc(JSParseState *s, int line)
{
    const uint8_t *q;

    if (!s->bta.doc.start || !s->ctx->rt->bta.symbol ||
        s->bta.doc_line < line - 1 || s->bta.doc_line > line)
        return (BtaSpan){ 0 };
    for (q = s->bta.doc.end + 2; q < s->token.ptr; q++)
        if (!(lre_js_is_ident_next(*q) || *q == '.' || *q == '=' || *q == '*' ||
              *q == ' ' || *q == '\t' || *q == '\n' || *q == '\r'))
            return (BtaSpan){ 0 };
    return s->bta.doc;
}

/* ...and taken, so the next declaration does not take it too. */
static BtaSpan bta_take_doc(JSParseState *s, int line)
{
    BtaSpan doc = bta_look_doc(s, line);

    s->bta.doc.start = NULL;
    return doc;
}

/* ------------------------------------------------------------- functions --- */

/* A function declared at the top level of the file is a declaration an editor
 * lists; one inside another function is that body's business, and a method is
 * js_parse_class's, which knows its class. */
static void bta_function_begin(JSParseState *s, BtaFunction *f, int func_type,
                               int line)
{
    f->line = line;
    f->top  = func_type == JS_PARSE_FUNC_STATEMENT && !s->cur_func->parent;
    f->doc  = f->top ? bta_take_doc(s, line) : (BtaSpan){ 0 };
    /* Bintana patch 22: read and cleared, so a function inside a form's method does
     * not take the method's answer; bta_form_function has the rest. */
    f->form_method     = s->bta.form_member && s->bta.form;
    s->bta.form_member = false;
}

/* One parameter, while its name exists: the function object keeps the count and
 * discards the names.  `[name]` has a default *of its own* -- not every one
 * after the first that has, which is where `Function.length` stops: in
 * `(options = undefined, callback)` the callback cannot be left out.  `...name`
 * is a rest, and a destructuring one, which has no name, is `a`.
 *
 * A list too long for the buffer stops between two parameters. */
static void bta_param(JSParseState *s, JSFunctionDef *fd, JSAtom name,
                      bool optional, bool rest)
{
    char        one[72];
    const char *text = NULL;
    int         n;

    if (!s->ctx->rt->bta.symbol)
        return;
    text = bta_symbol_text(s->ctx, name);
    n = snprintf(one, sizeof(one), "%s%s%s%.60s%s", fd->bta.params_len ? ", " : "",
                 rest ? "..." : "", optional ? "[" : "", text ? text : "a",
                 optional ? "]" : "");
    JS_FreeCString(s->ctx, text);
    if (fd->bta.params_len + n < (int)sizeof(fd->bta.params)) {
        memcpy(fd->bta.params + fd->bta.params_len, one, n + 1);
        fd->bta.params_len += n;
    } else {
        fd->bta.params_len = sizeof(fd->bta.params);    /* and no more fit */
    }
}

/* The parameters are read and the body is not: the one moment the report of a
 * top-level function is both complete and early. */
static void bta_function_params(JSParseState *s, BtaFunction *f, JSFunctionDef *fd)
{
    if (f->top)
        bta_report(s, &(BtaSymbol){ .kind = JS_SYMBOL_FUNCTION, .name = fd->func_name,
                                    .fd = fd, .doc = f->doc, .line = f->line });
    f->top = false;
}

/* The function as a span, so an editor can tell which ones contain the cursor.
 * One that broke is a scope up to where it broke, which is where somebody is
 * typing -- and still a declaration, with what was read of its parameters. */
static void bta_function_end(JSParseState *s, BtaFunction *f, JSFunctionDef *fd,
                             int end_line)
{
    bta_function_params(s, f, fd);
    bta_report(s, &(BtaSymbol){ .kind = JS_SYMBOL_SCOPE, .name = fd->func_name,
                                .fd = fd, .line = f->line, .end_line = end_line });
}

/* --------------------------------------------------------------- classes --- */

static void bta_class_begin(JSParseState *s, BtaClass *c)
{
    memset(c, 0, sizeof(*c));
    c->line = s->token.line_num;
    c->doc  = bta_take_doc(s, c->line);
    s->bta.class_line = 0;
    c->outer = s->bta.form;             /* Bintana patch 22 */
}

/* Once, and nothing for a class with no name: see bta_class_unnamed. */
static void bta_class_declare(JSParseState *s, BtaClass *c, JSAtom name)
{
    if (!c->reported)
        bta_report(s, &(BtaSymbol){ .kind = JS_SYMBOL_CLASS, .name = name,
                                    .base = c->base, .doc = c->doc, .line = c->line });
    c->reported = true;
}

/* The class is a declaration the moment its name is read, so a file that breaks
 * further down still lists what it declared.  One with an `extends` waits for
 * it, a few tokens. */
static void bta_class_named(JSParseState *s, BtaClass *c, JSAtom name)
{
    if (s->token.val != TOK_EXTENDS)
        bta_class_declare(s, c, name);
}

/* At the first token of the heritage, which the expression parser reads: an
 * identifier is the base class by name... */
static void bta_class_extends(JSParseState *s, BtaClass *c)
{
    if (s->token.val == TOK_IDENT)
        c->base = JS_DupAtom(s->ctx, s->token.u.ident.atom);
}

/* ...if that is all there was.  `extends mixin(Base)` and `extends Base.field`
 * begin with one too, and compile to something that is not a variable read;
 * for an expression the honest answer is no answer. */
static void bta_class_body(JSParseState *s, BtaClass *c, JSAtom name)
{
    if (c->base != JS_ATOM_NULL &&
        get_prev_opcode(s->cur_func) != OP_scope_get_var) {
        JS_FreeAtom(s->ctx, c->base);
        c->base = JS_ATOM_NULL;
    }
    bta_class_declare(s, c, name);
    bta_form_open(s, c, name);          /* Bintana patch 22 */
}

/* At a member's own first token -- its name, or `get` -- since by the time the
 * member is reported its body has been read, and the last comment is whatever
 * was inside it. */
static void bta_class_member(JSParseState *s, BtaClass *c)
{
    c->member_line = s->token.line_num;
    c->member_doc  = bta_take_doc(s, c->member_line);
}

/* `fd` is NULL for a field.  A computed name is no name, and is not reported. */
static void bta_class_report(JSParseState *s, BtaClass *c, JSSymbolKind kind,
                             JSAtom name, JSAtom class_name, JSFunctionDef *fd)
{
    bta_report(s, &(BtaSymbol){ .kind = kind, .name = name, .parent = class_name,
                                .fd = fd, .doc = c->member_doc,
                                .line = c->member_line });
}

/* `Foo = class {}` and `Ide.Events = class {}` are named by the assignment a
 * moment from now, which calls bta_name_class. */
static void bta_class_unnamed(JSParseState *s, BtaClass *c)
{
    s->bta.class_line = c->line;
    s->bta.class_doc  = c->doc;
}

static void bta_name_class(JSParseState *s, JSAtom name)
{
    if (s->bta.class_line)
        bta_report(s, &(BtaSymbol){ .kind = JS_SYMBOL_CLASS, .name = name,
                                    .doc = s->bta.class_doc,
                                    .line = s->bta.class_line });
    s->bta.class_line = 0;
}

/* On both roads out.  A class that broke before it was reported -- in its
 * heritage -- is still a declaration, of no base class it can name. */
static void bta_class_end(JSParseState *s, BtaClass *c, JSAtom name)
{
    JS_FreeAtom(s->ctx, c->base);
    c->base = JS_ATOM_NULL;
    bta_class_declare(s, c, name);
    bta_form_close(s, c);               /* Bintana patch 22 */
}

/* ----------------------------------------------------------- assignments --- */

/* A function assigned at the top level -- `File.LoadJson = function (path) {}`
 * -- declares its target, as written.  The documentation is looked at here and
 * not taken: a class on the right takes it itself, and by the time a function
 * there is read the last comment is one inside its body. */
static void bta_assign_begin(JSParseState *s, BtaAssign *a)
{
    memset(a, 0, sizeof(*a));
    a->top = s->ctx->rt->bta.symbol && !s->cur_func->parent;
    if (!a->top)
        return;
    a->line         = s->token.line_num;
    a->target.start = s->token.ptr;
    a->doc          = bta_look_doc(s, a->line);
}

/* At the operator: the target ends before the space in front of it. */
static void bta_assign_target(JSParseState *s, BtaAssign *a)
{
    const uint8_t *end = s->token.ptr;

    while (a->top && end > a->target.start &&
           (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\n' || end[-1] == '\r'))
        end--;
    a->target.end = end;
}

/* At the value: an object literal reports the functions it holds. */
static void bta_assign_value(JSParseState *s, BtaAssign *a, int op)
{
    if (a->top && op == '=' && s->token.val == '{')
        s->bta.owner = a->target;
}

/* Whether what was just parsed is a function: the last opcode made a closure,
 * or named an anonymous one. */
static JSFunctionDef *bta_last_function(JSParseState *s)
{
    int op = get_prev_opcode(s->cur_func);

    if ((op != OP_fclosure && op != OP_set_name) || list_empty(&s->cur_func->child_list))
        return NULL;
    return list_entry(s->cur_func->child_list.prev, JSFunctionDef, link);
}

/* After the value of an `=`, with `name` the last name of the target.  A class
 * takes it for an editor even in `Ide.Events = class {}`, which the engine
 * leaves anonymous. */
static void bta_assign_end(JSParseState *s, BtaAssign *a, JSAtom name)
{
    JSFunctionDef *fd = a->top ? bta_last_function(s) : NULL;

    if (fd)
        bta_report(s, &(BtaSymbol){ .kind = JS_SYMBOL_ASSIGNED, .target = a->target,
                                    .fd = fd, .doc = a->doc, .line = a->line });
    if (get_prev_opcode(s->cur_func) == OP_set_class_name)
        bta_name_class(s, name);
}

/* A function held by such a literal is `<target>.<name>`: these three are the
 * literal's start, each key, and each value or method once parsed. */
static BtaSpan bta_literal_owner(JSParseState *s)
{
    BtaSpan owner = s->bta.owner;

    s->bta.owner.start = NULL;
    return owner;
}

static BtaSpan bta_literal_doc(JSParseState *s, BtaSpan owner, int line)
{
    return owner.start ? bta_take_doc(s, line) : (BtaSpan){ 0 };
}

/* A getter has no parameter list, which is what says it is read and not called;
 * a setter is the same name again. */
static void bta_literal_member(JSParseState *s, BtaSpan owner, BtaSpan doc,
                               JSAtom name, int prop_type, int line)
{
    JSFunctionDef *fd;

    if (!owner.start || name == JS_ATOM_NULL || prop_type == PROP_TYPE_SET)
        return;
    fd = bta_last_function(s);
    if (fd)
        bta_report(s, &(BtaSymbol){ .kind = JS_SYMBOL_ASSIGNED, .target = owner,
                                    .name = name, .doc = doc, .line = line,
                                    .fd = prop_type == PROP_TYPE_GET ? NULL : fd });
}

/* --------------------------------------------------------------- modules --- */

/* What one `export` or `import` statement added to the module, reported once it
 * parsed: every spelling of either ends in these three tables, and a statement
 * that broke reports nothing, since its entries are half filled. */
static BtaModuleMark bta_module_mark(JSParseState *s)
{
    JSModuleDef *m = s->cur_func->module;

    if (!m)
        return (BtaModuleMark){ 0 };
    return (BtaModuleMark){ m->export_entries_count, m->star_export_entries_count,
                            m->import_entries_count, s->token.line_num };
}

static void bta_module_report(JSParseState *s, const BtaModuleMark *before)
{
    JSFunctionDef *fd = s->cur_func;
    JSModuleDef   *m  = fd->module;
    int            i;

    if (!m || !s->ctx->rt->bta.symbol)
        return;
    for (i = before->exports; i < m->export_entries_count; i++) {
        JSExportEntry *me = &m->export_entries[i];

        /* `export default <expression>` stands for the engine's own `*default*`
         * binding, which is no name a file wrote. */
        bta_report(s, &(BtaSymbol){
            .kind = JS_SYMBOL_EXPORT, .name = me->export_name,
            .parent = me->local_name == JS_ATOM__default_ ? JS_ATOM_NULL : me->local_name,
            .base = me->export_type == JS_EXPORT_TYPE_INDIRECT
                    ? m->req_module_entries[me->u.req_module_idx].module_name : JS_ATOM_NULL,
            .line = before->line });
    }
    for (i = before->stars; i < m->star_export_entries_count; i++)
        bta_report(s, &(BtaSymbol){
            .kind = JS_SYMBOL_EXPORT, .name = JS_ATOM__star_, .parent = JS_ATOM__star_,
            .base = m->req_module_entries[m->star_export_entries[i].req_module_idx].module_name,
            .line = before->line });
    for (i = before->imports; i < m->import_entries_count; i++) {
        JSImportEntry *mi = &m->import_entries[i];

        /* The local name is on the closure variable add_import made. */
        bta_report(s, &(BtaSymbol){
            .kind = JS_SYMBOL_IMPORT, .parent = mi->import_name,
            .name = mi->var_idx < fd->closure_var_count
                    ? fd->closure_var[mi->var_idx].var_name : JS_ATOM_NULL,
            .base = m->req_module_entries[mi->req_module_idx].module_name,
            .line = before->line });
    }
}

#endif /* QJS_DISABLE_PARSER */
