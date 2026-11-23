# bintana

A fork of [quickjs-ng](https://github.com/quickjs-ng/quickjs) carrying the twenty-one
patches the [Bintana](https://github.com/getbintana/bintana) runtime needs.
**Twenty-one patches, one commit each (the fourth has six more), plus this file, on top of `v0.18.0`.** Every patch is marked
in the source with `Bintana patch`, and Bintana's test suite asserts that each
one still works -- a patch an upstream change drops does not fail to build, so
those assertions are the only thing that would say so.

`v0.18.0` is also the release that contains the GCC 14+ performance fix
(`2f0aa72`) this branch used to carry as a cherry-pick; the rebase onto it
dropped the cherry-pick, as designed.

| # | Commit | What it adds |
|---|---|---|
| 1 | `Add an arithmetic hook for embedder classes` | `JS_SetArithHandler`, consulted by the four arithmetic slow paths before they reach `ToPrimitive` -- what gives Bintana's `Decimal` its operators. |
| 2 | `Parse JSON numbers with js_atod, not strtod` | `json_parse_number` reads the number itself rather than the C locale's decimal separator, which `setlocale` made a decimal comma. |
| 3 | `Name the property a non-extensible refusal was about` | `JS_ThrowTypeErrorNotExtensible`, so a refused assignment says which name. |
| 4 | `Add a per-opcode debugger hook and frame readers` | `JS_SetDebugHandler`, the `JS_Debug*` readers, and `this_obj`/`debug_line` on `JSStackFrame`. **A second commit** (`Show a module's lines and a frame's closure variables to the debugger`) teaches the readers modules: `JS_DebugLines` reads a module record as its body, and `JS_DebugLocals`/`JS_DebugEval` read a function's closure variables through `var_refs` after its own names -- which is what a module's private top-level names are to the function using them. **A third** (`Take the debugger's check out of the dispatch loop`) reaches the hook through a second dispatch table chosen once per call, so a run with no handler has no check before any opcode; **a fourth to a sixth** (`Decode pc2line once per entry under the debugger`, `Ask the debugger only where the pc leaves its pc2line entry`, `A frame's pc range is the whole line, not one pc2line entry`) keep on the frame the pcs of the line it is on, and the trampoline calls the handler only where the pc leaves them -- once per line rather than once per opcode; **a seventh** (`Keep a function's line table for the debugger, decoded once`) decodes pc2line into runs of one line on the `JSFunctionBytecode` (`bta_lines`, freed with it, NULL with no debugger) the first time it is asked, so a new line is a binary search and not a walk of the function. |
| 5 | `Refuse async where it is written` | Two parser guards: the runtime installs no `Promise`, and an async closure's object would never be released. |
| 6 | `Report a compile's declarations to the embedder` | `JS_SetSymbolHandler`: classes, methods and top-level functions with their line, for an editor's outline. |
| 7 | `Report a class's base class to the embedder` | A `supertype` on every reported class: the name in an `extends` clause. Without it a class declared in a file the host never runs cannot say what it inherits, and an inherited surface is most of what a control has. A bare identifier only -- an `extends` that is a call or a member expression reports none, checked against the opcode the heritage compiled to. |
| 8 | `Report a member's parameters and its kind to the embedder` | `JS_SYMBOL_STATIC` / `_GETTER` / `_SETTER` beside `JS_SYMBOL_METHOD`, and a `params` on every method: the list in the spelling a declaration uses. The three kinds all reach `js_parse_class` as a method of the same name, and the parameters are the one place they exist -- the function object keeps the count and discards the names. `Function.length` is a lower bound the moment a parameter has a default, so a host that never ran the file has a weaker answer and a host that did has no answer at all. **The list is kept on each `JSFunctionDef`, not on the parse state**: a method is reported after its body, and a shared buffer handed over the last nested function's parameters (`Ask(message, options)` with an arrow inside came out `(x,y,z)`), while a top-level function was reported before its own list was read. A `static` accessor is `JS_SYMBOL_STATIC_GETTER`/`_SETTER`. |
| 9 | `Report every scope and every declared variable to the embedder` | `JS_SYMBOL_VARIABLE` (each `let`/`const`/`var`, `catch` binding, destructured name and `for...of` variable, at its line -- reported in `js_define_var`, which all four declaration paths go through) and `JS_SYMBOL_SCOPE` (every function, anonymous ones included, with its parameters and the lines it spans: the handler gained an `end_line`). A function that fails to parse is a scope up to where it broke, which is where somebody is typing. It is what lets an editor offer the parameters and locals in scope at the cursor. |
| 10 | `Report each declaration's JSDoc comment to the embedder` | The lexer keeps the last comment that opens with two stars (and where it ended); a class, a member and a top-level function take it when it ends on the line before them or on their own, **with nothing but words, dots, `=` and space in between** -- the line alone let a comment at the end of one method's body document the next. Taken where the declaration's name is read, since a member is reported after its body. The handler gains a `doc`: the text between the delimiters, nothing else done to it. **And `JS_SYMBOL_ASSIGNED`**: a function assigned at the top level (`File.LoadJson = function (path) {}`, `Widget.prototype.Dump = ...`), named by its target as written, with its parameters and its doc -- which is how a runtime adds to a class it did not declare, and the shape most of `rad.js` and `forms.js` are written in. The doc is looked at where the target starts and not taken: a class on the right takes it itself, and by the time a function on the right is read the last comment is one inside its body. **An object literal on the right reports each function it holds** as assigned to `<target>.<name>` (`GLOBAL.Settings.Get`), through `literal_owner`, which the literal takes so a literal nested in it owns nothing; a getter is reported with no parameters and a setter not at all. |
| 11 | `Close a full rope leaf like a binary counter, not under a new root` | `js_rope_push`, called from `JS_ConcatString` when the open leaf of a rope is full: the closed leaf joins the subtree on its left while the two are the same depth, so repeated `s += x` keeps the rope near 2 log2(leaves) deep and never reaches the rebalance at `JS_STRING_ROPE_MAX_DEPTH`. Before, every closed leaf went under a new root and the rope was rebalanced -- every leaf walked -- every few dozen leaves, which made a long append quadratic: Gambas's `string2` (26 million appends, 104 MB) went 34.8 s -> 3.9 s. `tests/test_rope_append.js` holds both the text and the linearity. |
| 12 | `Search a narrow string with memchr and memcmp` | `string_cmp` compares two narrow strings with `memcmp`, `string_indexof_char` finds a byte with `memchr`, and `String.prototype.indexOf` (forwards) and `includes` go through `string_indexof` instead of comparing the needle at every position. A search that finds nothing over 4 MB went 1343 -> 16 ms; Gambas's `string1` 10.3 -> 5.5 s. Wide strings keep the loops. `tests/test_string_search.js` holds seven searches to a reference written in JavaScript over 4000 random cases. |
| 13 | `Refuse await and import() where they are written` | `js_refuse_await`, asked wherever the parser accepts an `await` (the expression, `for await`, and `await using` in a statement, a `for` head and a `for...of` head), and a guard that refuses `import(` at the word. Patch 5's other half: with every async function refused, a module's body is the only function still of kind `JS_FUNC_ASYNC`, so this meets a module's top-level `await` and nothing else -- `await` stays a name in a script. `import()` built a promise of an unregistered class and the process aborted at exit; with the async classes registered (a module is evaluated through a promise) it would hand the program one instead. `make test` stays 0/118, and the nine tests it now refuses all use top-level `await` or `import()`. |
| 14 | `Free a module that was compiled and never linked` | `JS_FreeUnevaluatedModule`: `js_free_module_def` for a record still `UNLINKED`, a no-op for one the context has linked or evaluated, and `JS_FreeValue` for anything that is not a module. `JS_FreeValue` never frees a module -- a record lives until the context goes -- so an editor compiling a module's text to check it kept every compile: measured, 923 KB per check of a 136 KB module, 0.3 KB with it. |
| 15 | `Report what a module exports and imports` | `JS_SYMBOL_EXPORT` and `JS_SYMBOL_IMPORT` for the symbol handler of patches 6-10, reported by `js_report_module_entries` after each `export` or `import` statement parses, from the three tables every spelling ends in (export entries, star exports, import entries), at the line of the keyword. An export is its exported name, the local name it stands for and, for a re-export, the specifier; an import is its local name, the name it imports and the specifier. The handler's shape does not move: the specifier rides in the field a class keeps its base in. `export default <expression>` reports no local name rather than the engine's `*default*`. |
| 16 | `Report the free names a compile uses` | `JS_EnumFreeNames`: every name a compiled script or module looks up in the global scope, with the line of each use -- read from the final bytecode (`get_var`, `get_var_undef`, `put_var`, `delete_var`, `make_var_ref`) of the function and of every function in its constant pool, since after the last pass a name nothing binds is exactly such an opcode. An imported name and a module's own top level are bound and never reported; a script's top-level declarations are not uses. It is what lets Bintana refuse at load a name two modules export that a file uses with no import. |
| 17 | `Say which module an export's binding belongs to` | `JS_GetExportOrigin`: for an exported name of a linked module, the module whose own binding it is and that binding's local name, through `export { x } from`, `export *` and `export * as ns` -- `js_resolve_export`'s answer, made public. Bintana tells one binding handed out by several files from two bindings by it; comparing values made two `export let count = 0` one. |
| 18 | `Report the names a module declares at its own top level` | `JS_EnumModuleDeclarations`: the closure variables a module body creates itself (`JS_CLOSURE_MODULE_DECL`) -- its top-level declarations, exported or not, imports and `*default*` left out. And `JS_EnumFreeNamesFlags`, patch 16's walk with `JS_FREE_NAMES_SKIP_TYPEOF`, which leaves a `typeof` out. Bintana refuses at load a file that uses a name another module keeps to itself, which is otherwise a ReferenceError on the day the line runs. |
| 19 | `A reference error carries the replacement hint` | `JS_SetReferenceHintHandler`: the host writes the sentence a taken-away name should carry (`": use Timer.After(delay, tick)"`, or `", and nothing here replaces it"`) and `JS_ThrowReferenceErrorNotDefined` puts it in the message. A caught error never reaches the host's reporting, so the hint that was only on the terminal is now in `e.message` too. |
| 20 | `Report a class field to the embedder` | `JS_SYMBOL_FIELD`: a public instance field (`total = 0;`) is reported with its class in `parent`, at its line and with its documentation. A private field is not reached as `this.name` and a static one belongs to the constructor, so neither is this kind. It is what lets an editor rename `this.total` and the field it means. |
| 21 | `A failed call says what it called` | `JS_ThrowTypeErrorNotCallable` from `JS_CallInternal`'s `not_a_function`: `Database has no function Open` for a missing member, `grid.rows.add is a number, not a function` for a value that cannot be called. The interpreter holds only the value, so on the way to the error the caller's bytecode is walked: `js_stack_levels` (`compute_stack_size`'s walk, handing back its level table) gives the stack depth before every instruction, the function sits at `level - argc - 1`, the last instruction before the call that wrote that slot is what put it there, and a property read recurses into its object's slot. `argv` must lie on the calling frame's stack, so a value a native function calls is not named after the call to that function. Anything unnamed keeps `not a function`. Nothing is added to an ordinary call. |

## Rebasing on a new upstream release

    git remote add upstream https://github.com/quickjs-ng/quickjs.git   # once
    git fetch upstream --tags
    git rebase v0.19.0 bintana

The series is small -- about 2,100 lines across `quickjs.c` and `quickjs.h` --
and between v0.16.1 and v0.17.0 it applied with offsets only. **v0.18.0 needed
two resolutions in `quickjs.c`**, and one of them is why the result has to be
read and not only built: upstream reverted the computed-property
evaluation-order block (`0db3949`, the spec changed), patch 10's hunk sits
beside it, and taking "both sides" resurrects the block. It compiles, and then
the prelude fails with `InternalError: stack underflow (op=17, pc=0)` and the
runtime comes up with no `rad.js` at all. Keep only the Bintana block. When a
conflict does happen, these are the places to read first:

- `JSRuntime`'s field block and `JSStackFrame`'s: several patches add members
  beside the same neighbors.
- `build_backtrace` and the reader block written under it -- the patch inserts
  before the function's original closing brace and that brace ends up closing
  the last new function.
- `JS_CallInternal`: the `this_obj` writes, the `SWITCH` / `BTA_DEBUG_STEP`
  dispatch macros, `debug_table` beside `dispatch_table`, and the
  `case_debug_step` trampoline just before `CASE(OP_invalid)`.
- the parser: `js_parse_function_decl2` (patches 5 and 6), `js_parse_class`,
  `js_parse_assign_expr2` (patch 10), `set_object_name`, `json_parse_number`
  (patch 2).

After a rebase, compile the two preludes with the vendored `qjs` before building
Bintana -- a broken bytecode emitter shows here first, and names the file:

    qjs -C runtime/js/rad.js
    qjs -C runtime/js/forms.js

then compile Bintana against the tip and run it rather than trusting the build:

    ./tests/run.sh widgets

Patches 2, 3, 11 and 12 are ordinary fixes and are candidates to send upstream; the
rest are Bintana's own and are not.
