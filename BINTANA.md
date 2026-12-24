# bintana

A fork of [quickjs-ng](https://github.com/quickjs-ng/quickjs) carrying the sixteen
patches the [Bintana](https://github.com/getbintana/bintana) runtime needs.
**One commit per patch, plus this file, on top of `v0.19.0`.** Every line or
block a patch adds is marked in the source with `Bintana patch` and its number,
and Bintana's test suite asserts that each one still works -- a patch an
upstream change drops does not fail to build, so those assertions, and
`bintana-test.c` for what a program cannot reach, are the only thing that would
say so.

**The fork's code is in `bintana/`**, and what it adds to `quickjs.c` is a call
where the engine has to ask: some 300 lines, a third of them patches 2, 3 and
11, which are fixes to upstream's own functions and stay in them.

| File | Patches | What is in it |
|---|---|---|
| `bintana.h` | all | the state kept in the engine's structs, and every function the engine calls; included above `JSRuntime` |
| `common.inc` | 0 | what several patches share |
| `arith.inc` | 1 | operators on an embedder's class |
| `debug.inc` | 4, 22 | the `JS_Debug*` readers and the line table |
| `refuse.inc` | 5, 28 | the words that are refused, and what they say |
| `symbols.inc` | 6 | what a compile declares |
| `compile.inc` | 14, 16, 17 | what a compiled module answers |
| `errors.inc` | 19, 21 | the hint of a missing name, and the name of a failed call |
| `form.inc` | 22 | a form's controls as bare names |

The `.inc` files are included at the end of `quickjs.c`, where every static of
the engine is in sight. `JSRuntime`, `JSStackFrame`, `JSFunctionBytecode`,
`JSFunctionDef` and `JSParseState` have one field each, `bta`; **a patch that
needs to remember something adds it to the struct behind that field and never to
the engine's.** What is exported is still declared in `quickjs.h`.

**The numbers do not move, and so they have gaps.** Bintana's sources, notes
and tests cite a patch by its number. There were twenty-eight; the ones that
were steps of one feature are one patch now, under the lowest number:

| Now | Was |
|---|---|
| 5 | 5, 13 (`await` and `import()`) |
| 6 | 6, 7 (base class), 8 (parameters and kinds), 9 (scopes and variables), 10 (JSDoc), 15 (exports and imports), 20 (fields) |
| 16 | 16, 18 (a module's own top level, and `typeof` left out) |
| 22 | 22, 23 (the debugger), 24 (bare uses), 25 (reading the handler back), 26 (`for` heads), 27 (the file) |

A new patch takes 29. Each commit's message carries its number:
`git log --grep 'Bintana patch 14\b'`.

**A fix to a patch goes into its commit** (`git commit --fixup`, then
`git rebase -i --autosquash v0.19.0`), and what this file says about it goes
into the last one.

## The frame

| # | Commit | What it adds |
|---|---|---|
| 0 | `Give the fork a place of its own` | `bintana/`, its two includes and the five `bta` fields, empty; `amalgam.js` puts the files in. It has no behaviour of its own and is first so that no other patch touches a struct of the engine. |

## The language

| # | Commit | What it adds |
|---|---|---|
| 1 | `Add an arithmetic hook for embedder classes` | `JS_SetArithHandler`, consulted by the four arithmetic slow paths before they reach `ToPrimitive` -- what gives Bintana's `Decimal` its operators. |
| 3 | `Name the property a non-extensible refusal was about` | `JS_ThrowTypeErrorNotExtensible`, so a refused assignment says which name. |
| 5 | `Refuse async, await and import() where they are written` | **`async`**: `bta_refuse_async`, twice in `js_parse_function_decl2`. The language has no `Promise`, and where the async classes are not registered an async closure's object is never released. **`await`**: `bta_refuse_await`, asked wherever the parser accepts one (the expression, `for await`, and `await using` in a statement, a `for` head and a `for...of` head). With every async function refused a module's body is the only function still of kind `JS_FUNC_ASYNC`, so this meets a module's top-level `await` and nothing else -- `await` stays a name in a script. **`import()`**: refused at the word, since it answers a promise wherever it is written. **`JS_DetectModule`** tells a module refused this way from a script: a refused word stops a module's parse before its imports resolve, so the script parser is asked; a module fails on its `import`/`export` syntax, or parses as a script, or refuses the word again. `run-test262` and `qjs` then name the real word and line instead of `Unexpected token '{'` at 1:1. |
| 19 | `A reference error carries the replacement hint` | `JS_SetReferenceHintHandler`: the host writes the sentence a taken-away name should carry (`": use Timer.After(delay, tick)"`, or `", and nothing here replaces it"`) and `JS_ThrowReferenceErrorNotDefined` puts it in the message. A caught error never reaches the host's reporting, so the hint that was only on the terminal is now in `e.message` too. |
| 21 | `A failed call says what it called` | `JS_ThrowTypeErrorNotCallable` from `JS_CallInternal`'s `not_a_function`: `Database has no function Open` for a missing member, `grid.rows.add is a number, not a function` for a value that cannot be called. The interpreter holds only the value, so on the way to the error the caller's bytecode is walked: `js_stack_levels` (`compute_stack_size`'s walk, handing back its level table) gives the stack depth before every instruction, the function sits at `level - argc - 1`, the last instruction before the call that wrote that slot is what put it there, and a property read recurses into its object's slot. `argv` must lie on the calling frame's stack, so a value a native function calls is not named after the call to that function. Anything unnamed keeps `not a function`. Nothing is added to an ordinary call. |
| 28 | `Curate ==, __proto__, using and var on request` | `JS_SetCuratedSyntax(rt, true)` makes `==`/`!=` compile to `===`/`!==` in `js_parse_expr_binary` (they no longer convert their operands: `0 == ""` and `null == undefined` are false), and turns on three parser refusals, each a SyntaxError at the column of the word: `__proto__` as an object literal's non-computed key (`OP_set_proto` is `setPrototypeOf` by syntax, and survived the accessor's deletion; reported on the key by seeking back to it) and after `.` or `?.`; and a `using` declaration, in `is_using`, which every road to one asks (nothing Bintana hands out is disposable, and with `Symbol` gone a program cannot make anything that is). `var` is refused too, asked at the word where the parser still stands on it (a statement, a `for` head, `for (var x in/of`) and again in `js_parse_var` for `export var`. **Off by default, unlike 5 and 13**: upstream's tests rely on `==` converting, so unconditional it would end `make test` as a check on a rebase. On the runtime, so every compile on it -- a source check, a debugger expression, a worker -- is the same language. `tests/widgets`' `CuratedLanguage` asserts what `==` answers, and each refusal and its column. |

## Fixes to the engine

| # | Commit | What it adds |
|---|---|---|
| 2 | `Parse JSON numbers with js_atod, not strtod` | `json_parse_number` reads the number itself rather than the C locale's decimal separator, which `setlocale` made a decimal comma. |
| 11 | `Close a full rope leaf like a binary counter, not under a new root` | `js_rope_push`, called from `JS_ConcatString` when the open leaf of a rope is full: the closed leaf joins the subtree on its left while the two are the same depth, so repeated `s += x` keeps the rope near 2 log2(leaves) deep and never reaches the rebalance at `JS_STRING_ROPE_MAX_DEPTH`. Before, every closed leaf went under a new root and the rope was rebalanced -- every leaf walked -- every few dozen leaves, which made a long append quadratic: Gambas's `string2` (26 million appends, 104 MB) went 34.8 s -> 3.9 s. `tests/test_rope_append.js` holds both the text and the linearity. |
| 12 | `Test string searches against a reference` | **A test and no code since v0.19.0**: upstream took the same optimisation (`d4187c7`: `memcmp` in `string_cmp`, `memchr` in `string_indexof_char`, `indexOf` and `includes` through `string_indexof`). `tests/test_string_search.js` stays, since upstream has no equivalent: seven searches held to a reference written in JavaScript over 4000 random cases. The number stays too, so that the others keep theirs. |
| 14 | `Free a module that was compiled and never linked` | `JS_FreeUnevaluatedModule`: `js_free_module_def` for a record still `UNLINKED`, one the context has linked or evaluated stays with it, and `JS_FreeValue` for anything that is not a module. `JS_FreeValue` never frees a module -- a record lives until the context goes -- so an editor compiling a module's text to check it kept every compile: measured, 923 KB per check of a 136 KB module, 0.3 KB with it. **Since v0.19.0 a module value holds a reference of its own**, beside the module list's, so the function releases the value as well, linked or not; without that each compile left the 320-byte `JSModuleDef` behind, and no conflict or suite said so. **What it frees it first unresolves** (`js_unresolve_modules`): v0.19.0's resolution resets a failed cycle and leaves other loaded modules pointing at the one being freed unless the pointers are removed. `bintana-test.c` holds it. |

## The debugger

Patch 22 has the half about a form's names.

| # | Commit | What it adds |
|---|---|---|
| 4 | `Add a per-opcode debugger hook and frame readers` | `JS_SetDebugHandler`, the `JS_Debug*` readers, and in each frame its `this` and the line it was last reported at. **A run with no handler has no check before any opcode**: the hook is reached through a second dispatch table chosen once per call. With one, the frame keeps the pcs of the line it is on and the trampoline calls the handler only where the pc leaves them -- once per line, not per opcode. Lines come from `bta_line_table`, pc2line decoded into runs of one line and kept with the function the first time it is asked (freed with it, NULL with no debugger), so a new line is a binary search. **The readers know modules**: `JS_DebugLines` reads a module record as its body, and `JS_DebugLocals`/`JS_DebugEval` read a function's closure variables through `var_refs` after its own names -- which is what a module's private top-level names are to the function using them. What `JS_DebugEval` can name is what `JS_DebugLocals` shows, and `this` is one row and the call's `this`, wherever the frame keeps it: the call, a local when something captured it, the closure of an arrow. **A generator's frame is set up in `async_func_init` and not by a call**, so `bta_frame_init` is called there too; before, `this` was read uninitialised. |

## What a compile reports

| # | Commit | What it adds |
|---|---|---|
| 6 | `Report a compile's declarations to the embedder` | `JS_SetSymbolHandler`, installed around one compile, for an editor's outline, completion and rename; the kinds are listed below. |
| 16 | `Report a compile's free names and a module's declarations` | `JS_EnumFreeNames`: every name a compiled script or module looks up in the global scope, with the line of each use -- read from the final bytecode (`get_var`, `get_var_undef`, `put_var`, `delete_var`, `make_var_ref`) of the function and of every function in its constant pool, since after the last pass a name nothing binds is exactly such an opcode. An imported name and a module's own top level are bound; a script's top-level declarations are not uses. `JS_EnumFreeNamesFlags` with `JS_FREE_NAMES_SKIP_TYPEOF` leaves a `typeof` out. `JS_EnumModuleDeclarations`: the names a module body declares at its own top level, exported or not, imports and `*default*` left out. Bintana refuses at load a file that uses a name two modules export, or one another module keeps to itself. |
| 17 | `Say which module an export's binding belongs to` | `JS_GetExportOrigin`: for an exported name of a linked module, the module whose own binding it is and that binding's local name, through `export { x } from`, `export *` and `export * as ns` -- `js_resolve_export`'s answer, made public. Bintana tells one binding handed out by several files from two bindings by it; comparing values made two `export let count = 0` one. |

What patch 6 reports:

| Kind | What it is |
|---|---|
| `JS_SYMBOL_CLASS` | a class, with the name in its `extends` when that is a bare identifier (checked against the opcode the heritage compiled to) -- an inherited surface is most of what a control has |
| `JS_SYMBOL_METHOD`, `_STATIC`, `_GETTER`, `_SETTER`, `_STATIC_GETTER`, `_STATIC_SETTER` | a member of a class, in `parent`, with its parameters |
| `JS_SYMBOL_FIELD` | a public instance field, which an editor's rename moves with `this.name` |
| `JS_SYMBOL_FUNCTION` | a function declared at the top level |
| `JS_SYMBOL_ASSIGNED` | a function assigned at the top level (`File.LoadJson = function (path) {}`), named by its target as written, and each function in an object literal assigned there (`GLOBAL.Settings.Get`) -- the shape most of `rad.js` and `forms.js` are written in |
| `JS_SYMBOL_VARIABLE` | each `let`/`const`/`var`, `catch` binding, destructured name and `for...of` variable, from `js_define_var`, which every declaration goes through |
| `JS_SYMBOL_SCOPE` | every function, anonymous ones included, with its parameters and the lines it spans; one that fails to parse is a scope up to where it broke, which is where somebody is typing |
| `JS_SYMBOL_EXPORT`, `JS_SYMBOL_IMPORT` | what a module publishes and imports, read from the engine's three tables after each statement; the specifier rides in `supertype` |

**Parameters are in the spelling a declaration uses**: `[name]` for one with a
default of its own (and not every one after it, which is where
`Function.length` stops), `...name` for a rest, `a` for a destructuring one.
The parser is the last place the names exist. The list is kept on each
function and not on the parse state, since a method is reported after its body
and the functions in it have lists of their own.

**`doc` is the JSDoc comment above a declaration**: the last one the lexer
skipped, when it ends on the line before or on the same one with nothing but
words, dots, `=` and space in between -- the line alone let a comment at the end
of one method's body document the next. It is taken where the declaration
starts, since a member is reported after its body. Comments and assignment
targets are kept as spans of the source, which outlives the parse: nothing is
copied until it is reported, and no road out of the parser has anything to free.

## A form's names

| # | Commit | What it adds |
|---|---|---|
| 22 | `Put a form's names in scope in its methods` | `JS_SetFormScopeHandler`: the parser asks the embedder, once per class and before the body, for the names that class's `.form` declares; it is given the file being compiled, since a root `Stepper.form` and `Gadgets/Stepper.form` are both `class Stepper`. Every non-static instance method gets a hidden `<form>` local initialised from `this`, and a bare name from the list compiles to a property read on it (`Btn1.Text` is `this.Btn1.Text`). A function or arrow lexically inside the method inherits the scope and captures the local; in a method's **parameter expressions** the local is not bound yet, so a control there compiles to `this.Btn1` instead (`form_this`), and an arrow in them inherits that `this`; a plain function in them has neither and does not rewrite. A constructor, a static member, a field initializer, a nested class and a class with no `.form` do not. The local is added at the **body scope** and not at `add_var`'s scope 0, or a nested function cannot reach it; `form_member` is cleared by `bta_function_begin`, or every nested function becomes a method with a `<form>` of its own. The identifier after `new` is not rewritten (a control is not a constructor; in `new (Btn1)()` it is an expression like any other, and is). **A bare name is read-only**, which `bta_refuse_control` asks in `get_lvalue` -- every spelling of an assignment goes through it -- and in `js_parse_delete`; `delete Btn1.Tag` is a property. It used to be asked at the identifier, from the token after it, and missed `++Btn1`, `(Btn1) = x`, `[Btn1] = x` and `for ([Btn1] of x)`, each of which replaced the control in silence. `{ Btn1 }` as shorthand for `{ Btn1: Btn1 }` is not rewritten, and is a `ReferenceError`. A reserved name -- a top-level declaration of the project or a name of the runtime -- is refused at load rather than shadowed, and the tree's colliding controls were renamed. `tests/widgets`' `FormScope` is the end-to-end probe; `docs/notes/form-scope-poc.md` has the design and the measurements. **`JS_GetFormScopeHandler`** hands back what is installed, so a compile with a one-class scope of its own (`Source.Check` with a class and its names) can put the project's back. **`JS_SetFormUseHandler`** reports every bare name really rewritten, with its line and column: what a control's rename moves, since a pattern over the file cannot tell a control from a local. **The debugger reads the names too**: the bytecode keeps the form class, and `JS_DebugEval` reads each name off the `<form>` local, off the closure variable of a function that captured it, or off `this` when the method is stopped before the local is set. |

## Rebasing on a new upstream release

    git remote add upstream https://github.com/quickjs-ng/quickjs.git   # once
    git fetch upstream --tags
    git rebase --onto <new tag> v0.19.0 bintana

Nearly all of the series is in files upstream does not have, so what can conflict
is the calls. **A static that upstream renames or changes is a compile error in
`bintana/`, which is the good case. The result has to be read and not only
built**, and each of the last two releases is why:

- **v0.18.0** reverted the computed-property evaluation-order block (`0db3949`,
  the spec changed) beside patch 6's hunk, and taking "both sides" resurrects
  it. It compiles, and then the prelude fails with `InternalError: stack
  underflow (op=17, pc=0)` and the runtime comes up with no `rad.js` at all.
- **v0.19.0** broke patch 14, which had no conflict: module values became
  reference counted (`c40c431`) and the patch leaked. A change to who owns what
  is worth looking for in the log between two tags, since nothing else points
  at it.

When a conflict does happen, these are the places to read first:

- `JS_CallInternal`: the `SWITCH` / `BTA_DEBUG_STEP` dispatch macros,
  `debug_table` beside `dispatch_table`, the `case_debug_step` trampoline just
  before `CASE(OP_invalid)`, and `bta_frame_init`, which every place that sets
  up a frame has to call.
- `js_parse_function_decl2` and `js_parse_class` (patches 5, 6 and 22): each has
  a `begin`, an `end` on **both** roads out, and calls in between whose order is
  the order the source is read in.
- `compute_stack_size` (patch 21), split in two, and `json_parse_number` (patch 2).

After a rebase, run the engine's tests and the fork's own. `make test` has to say
`0/N errors`. It lists the tests that use what patch 5 refuses as SyntaxErrors
and exits with an error for them, so the exit code says nothing and the list has
to be read; `api-test` aborts on its first async call for the same reason, which
is why `bintana-test` is a program of its own:

    make test
    cmake --build build --target bintana-test && build/bintana-test

After a rebase, compile the two preludes with the vendored `qjs` before building
Bintana -- a broken bytecode emitter shows here first, and names the file:

    qjs -C runtime/js/rad.js
    qjs -C runtime/js/forms.js

then compile Bintana against the tip and run it rather than trusting the build:

    ./tests/run.sh widgets

Patches 2, 3 and 11, and patch 12's test, are ordinary fixes and are candidates
to send upstream; the rest are Bintana's own and are not.
