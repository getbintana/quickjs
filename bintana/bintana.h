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
} BtaRuntime;

/* In JSStackFrame.  See bta_frame_init. */
typedef struct BtaFrame {
} BtaFrame;

/* In JSFunctionBytecode.  See bta_free_bytecode. */
typedef struct BtaBytecode {
} BtaBytecode;

/* In JSFunctionDef, zeroed with it. */
typedef struct BtaFunctionDef {
} BtaFunctionDef;

/* In JSParseState, zeroed with it. */
typedef struct BtaParse {
} BtaParse;

/* Bintana patch 1 (arith.inc) */
static int bta_arith(JSContext *ctx, JSValue *sp, int op);

#ifndef QJS_DISABLE_PARSER
/* Shared by the parser's patches (common.inc) */
static BtaMark bta_mark(struct JSParseState *s);
static int JS_PRINTF_FORMAT_ATTR(3, 4) bta_error_at(struct JSParseState *s, const BtaMark *at,
                                                    JS_PRINTF_FORMAT const char *fmt, ...);
#endif /* QJS_DISABLE_PARSER */

#endif /* BINTANA_H */
