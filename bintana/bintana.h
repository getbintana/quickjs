/* Bintana patch 0: what the fork keeps in the engine's own structs, and what the
 * engine calls.
 *
 * quickjs.c includes this once, above JSRuntime, and the `.inc` files beside it
 * once, at its end, where every static of the engine is in sight.  So what the
 * fork adds to quickjs.c itself is one field called `bta` in five structs and
 * calls of a line, and a rebase has those to place and nothing else.  What is
 * exported is declared in quickjs.h, with what each handler is for.
 *
 * Each section belongs to the patch in its heading; BINTANA.md lists them. */
#ifndef BINTANA_H
#define BINTANA_H

struct JSStackFrame;
struct JSFunctionBytecode;
struct JSFunctionDef;
struct JSParseState;

/* Bintana patch 6: a piece of the source, which outlives the parse: nothing is copied until
 * it is reported, and there is nothing to free.  No `start` is no piece. */
typedef struct BtaSpan {
    const uint8_t *start, *end;
} BtaSpan;

/* Where a token starts, for an error about it once the parser is past it. */
typedef struct BtaMark {
    const uint8_t *ptr, *line_start;
    int line;
} BtaMark;

/* In JSRuntime: what the embedder installed, NULL or false until it does. */
typedef struct BtaRuntime {
    JSArithHandler *arith;                      /* Bintana patch 1 */
    JSDebugHandler *debug;                      /* Bintana patch 4 */
    void *debug_opaque;
    bool debug_on_throw;
    JSSymbolHandler *symbol;                    /* Bintana patch 6: for one compile */
    void *symbol_opaque;
    JSReferenceHintHandler *hint;               /* Bintana patch 19 */
    void *hint_opaque;
    JSFormScopeHandler *form_scope;             /* Bintana patch 22 */
    void *form_scope_opaque;
    JSFormUseHandler *form_use;                 /* ...this one, for one compile */
    void *form_use_opaque;
    bool curated;                               /* Bintana patch 28 */
} BtaRuntime;

/* In JSStackFrame.  See bta_frame_init. */
typedef struct BtaFrame {
    /* Bintana patch 4: `this` is a parameter of the call and had no slot on the
     * frame, so a debugger could read every local of a method and not the one
     * name its body uses most.  Borrowed like `cur_func`: whoever built the
     * frame holds it.  Set for a frame that runs bytecode, and for no other. */
    JSValueConst this_obj;
    /* The last line a debugger was told about **in this frame**.  One line is
     * many opcodes, so something has to say when the program left it -- and a
     * single global "last line" cannot: returning from a call lands back on
     * the line that made it, which would stop twice.  Zero until asked. */
    int line;
    /* The pcs `line` was read for, [lo, hi), so the next opcode inside them
     * does not look it up again.  Empty (hi 0) until asked. */
    uint32_t pc_lo, pc_hi;
} BtaFrame;

/* In JSFunctionBytecode.  See bta_free_bytecode. */
typedef struct BtaBytecode {
    /* Bintana patch 4: the debugger's line table, one run per line in pc order,
     * decoded from pc2line the first time a debugger asks and kept until the
     * function goes.  NULL in a run with no debugger. */
    struct BtaLineRun *lines;
    int line_count;
    JSAtom form_class;                          /* Bintana patch 22: as in BtaFunctionDef */
} BtaBytecode;

/* In JSFunctionDef, zeroed with it. */
typedef struct BtaFunctionDef {
    /* Bintana patch 6: the function's own parameter list, in the spelling a
     * declaration uses.  **It lives on the function and not on the parse
     * state**, because a list is read before the body and reported after it,
     * and everything in between -- an arrow in the body, a function in a
     * default value -- is a function with a list of its own. */
    char params[256];
    int params_len;
    /* Bintana patch 22: the class whose `.form` names this function may use, or
     * JS_ATOM_NULL.  The bytecode keeps it for JS_DebugEval. */
    JSAtom form_class;
    /* Bintana patch 22: whether this function's `this` is the form's receiver,
     * and whether the hidden `<form>` local is in reach.  A method's parameter
     * expressions have no `<form>` yet -- it is bound in the body -- but a
     * method and an arrow inside them still have the form's `this`; a plain
     * function inside them has neither. */
    bool form_this, form_local;
    /* The last bare name compiled as a control: where its OP_get_field is, 0
     * for none, and where it was written.  See bta_refuse_control. */
    int control_pos;
    BtaMark control;
} BtaFunctionDef;

/* In JSParseState, zeroed with it. */
typedef struct BtaParse {
    /* Bintana patch 6: the last JSDoc comment the lexer skipped, and the line it
     * ended on, until a declaration takes it. */
    BtaSpan doc;
    int doc_line;
    /* An anonymous class waiting for the assignment that names it: its line, 0
     * for none, and its documentation. */
    int class_line;
    BtaSpan class_doc;
    /* The target of the top-level assignment whose right side is the object
     * literal about to be parsed (`GLOBAL.Settings = { ... }`).  Taken by the
     * literal it is meant for, so one nested in it owns nothing. */
    BtaSpan owner;
    /* Bintana patch 22: the form of the class body being parsed, or NULL -- also in
     * a class without one inside a class that has it, whose methods have a
     * `this` of their own. */
    struct BtaClass *form;
    /* True for the one call that parses an instance member of a class, which
     * tells the method, whose `this` is the form, from a function inside it. */
    bool form_member;
} BtaParse;

/* Bintana patch 6: one class, one function and one assignment being parsed. */
typedef struct BtaClass {
    int line, member_line;
    BtaSpan doc, member_doc;
    JSAtom base;                /* the name in its `extends` */
    bool reported;
    /* Bintana patch 22: the names its `.form` declares, 0 for no form; the class's name;
     * and what JSParseState had, put back when the class ends. */
    JSAtom *names;
    int count;
    JSAtom name;
    struct BtaClass *outer;
} BtaClass;

typedef struct BtaFunction {
    int line;
    BtaSpan doc;
    bool top;                   /* declared at the top level, not reported yet */
    bool form_method;           /* Bintana patch 22: its `this` is the form */
} BtaFunction;

typedef struct BtaAssign {
    bool top;
    int line;
    BtaSpan target, doc;
} BtaAssign;

typedef struct BtaModuleMark {
    int exports, stars, imports, line;
} BtaModuleMark;

/* Bintana patch 1 (arith.inc) */
static int bta_arith(JSContext *ctx, JSValue *sp, int op);

/* Bintana patch 4 (debug.inc) */
static inline void bta_frame_init(BtaFrame *f, JSValueConst this_obj)
{
    f->this_obj = this_obj;
    f->line = 0;
    f->pc_lo = f->pc_hi = 0;
}
static void bta_free_bytecode(JSRuntime *rt, struct JSFunctionBytecode *b);

/* Bintana patch 19 (errors.inc) */
static const char *bta_reference_hint(JSContext *ctx, const char *name,
                                      char *buf, size_t size);

/* Bintana patch 21 (errors.inc) */
static JSValue bta_throw_not_callable(JSContext *ctx, JSValueConst func_obj,
                                      int argc, JSValueConst *argv);

#ifndef QJS_DISABLE_PARSER
/* Shared by the parser's patches (common.inc) */
static BtaMark bta_mark(struct JSParseState *s);
static int JS_PRINTF_FORMAT_ATTR(3, 4) bta_error_at(struct JSParseState *s, const BtaMark *at,
                                                    JS_PRINTF_FORMAT const char *fmt, ...);

/* Bintana patch 5 (refuse.inc): each raises the SyntaxError and answers -1;
 * the refusal message tells JS_DetectModule a parse stopped before its
 * imports could be loaded. */
static int bta_refuse_async(struct JSParseState *s);
static int bta_refuse_await(struct JSParseState *s);
static int bta_refuse_import(struct JSParseState *s);
static bool bta_refusal_message(const char *msg);

/* Bintana patch 28 (refuse.inc): -1 when the switch is on and the word is refused */
static int bta_refuse_var(struct JSParseState *s, int tok);
static int bta_refuse_using(struct JSParseState *s);
static int bta_refuse_proto_key(struct JSParseState *s, JSAtom name, const BtaMark *key);
static int bta_refuse_proto_member(struct JSParseState *s);

/* Bintana patch 6 (symbols.inc).  All of it is nothing without a handler. */
static void bta_doc_comment(struct JSParseState *s, const uint8_t *end);
static void bta_variable(struct JSParseState *s, JSAtom name);
static void bta_name_class(struct JSParseState *s, JSAtom name);

static BtaSpan bta_literal_owner(struct JSParseState *s);
static BtaSpan bta_literal_doc(struct JSParseState *s, BtaSpan owner, int line);
static void bta_literal_member(struct JSParseState *s, BtaSpan owner, BtaSpan doc,
                               JSAtom name, int prop_type, int line);

static void bta_assign_begin(struct JSParseState *s, BtaAssign *a);
static void bta_assign_target(struct JSParseState *s, BtaAssign *a);
static void bta_assign_value(struct JSParseState *s, BtaAssign *a, int op);
static void bta_assign_end(struct JSParseState *s, BtaAssign *a, JSAtom name);

static void bta_class_begin(struct JSParseState *s, BtaClass *c);
static void bta_class_named(struct JSParseState *s, BtaClass *c, JSAtom name);
static void bta_class_extends(struct JSParseState *s, BtaClass *c);
static void bta_class_body(struct JSParseState *s, BtaClass *c, JSAtom name);
static void bta_class_member(struct JSParseState *s, BtaClass *c);
static void bta_class_report(struct JSParseState *s, BtaClass *c, JSSymbolKind kind,
                             JSAtom name, JSAtom class_name, struct JSFunctionDef *fd);
static void bta_class_unnamed(struct JSParseState *s, BtaClass *c);
static void bta_class_end(struct JSParseState *s, BtaClass *c, JSAtom name);

static void bta_function_begin(struct JSParseState *s, BtaFunction *f,
                               int func_type, int line);
static void bta_param(struct JSParseState *s, struct JSFunctionDef *fd, JSAtom name,
                      bool optional, bool rest);
static void bta_function_params(struct JSParseState *s, BtaFunction *f,
                                struct JSFunctionDef *fd);
static void bta_function_end(struct JSParseState *s, BtaFunction *f,
                             struct JSFunctionDef *fd, int end_line);

static BtaModuleMark bta_module_mark(struct JSParseState *s);
static void bta_module_report(struct JSParseState *s, const BtaModuleMark *before);

/* Bintana patch 22 (form.inc) */
static void bta_form_open(struct JSParseState *s, BtaClass *c, JSAtom name);
static void bta_form_close(struct JSParseState *s, BtaClass *c);
static void bta_form_function(struct JSParseState *s, BtaFunction *f,
                              struct JSFunctionDef *fd);
static int bta_form_bind(struct JSParseState *s, BtaFunction *f);
static bool bta_control(struct JSParseState *s, JSAtom name, const BtaMark *at);
static int bta_refuse_control(struct JSParseState *s, int tok);
#endif /* QJS_DISABLE_PARSER */

#endif /* BINTANA_H */
