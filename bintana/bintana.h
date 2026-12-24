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
} BtaBytecode;

/* In JSFunctionDef, zeroed with it. */
typedef struct BtaFunctionDef {
} BtaFunctionDef;

/* In JSParseState, zeroed with it. */
typedef struct BtaParse {
} BtaParse;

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
#endif /* QJS_DISABLE_PARSER */

#endif /* BINTANA_H */
