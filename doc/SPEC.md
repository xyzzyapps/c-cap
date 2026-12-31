# Ĉ Language Specification

**Version:** 1.0  
**Tests:** `python scripts/run_ported_tests.py` (`000`–`125`), `python scripts/run_omni_tests.py` (omni debugger), `python scripts/run_llvm_tests.py` (LLVM IR target)
**Kept alongside this spec:** [TUTORIAL.md](TUTORIAL.md), [c_cap_grammar.ebnf](c_cap_grammar.ebnf), [CodingStyle](CodingStyle)


This is the language spec and feature audit for Ĉ ("c cap"), an experimental extension to C that aims at supporting strong encapsulation in C along with refinement types and contracts. This encapsulation model is called **capsular programming**. Dialect syntax is gated on `.ccap`; `.c` stays C.

---

## 1. Source forms

| Input | Mode |
|-------|------|
| `*.ccap` | Dialect (`is_d_lang`) |
| `*.md`, `*.ccap.md` | Literate: fenced `ccap` / `cap` / `c_cap` / `betterc` / `d` (legacy `rc` / `dmm` accepted) |
| `*.c` | Strict C (dialect keywords are identifiers) |
| `*.d` | Not D source |

`#` preprocessor directives are a compile error in dialect files. Use `import pkg.name;` → `import/pkg/name.ccap` (idempotent); imports are also resolved relative to the importing file's directory.

Vs standard D: no `foreach` / templates; no `.d` activation; array init uses `{ }` not `[ ]`; pointer members use `->` not auto-deref `.`; `sizeof(x)` not `x.sizeof`; no `extern(C)` blocks (C ABI is default).

---

## 2. Feature matrix

### Lexical

| Feature | Status | Tests |
|---------|--------|-------|
| Nested comments `/+ +/` | **Works** | `001` |
| `#` preprocessor | **Banned** | |
| Raw strings `r"..."` | **Works** | `073` |
| Heredocs `q{...}` / `q"..."` / `q\|...\|` | **Works** | `074` |
| Kebab-case (`a-b` → `a_b`) | **Works** | `075` |
| Literate Markdown | **Works** | `077` |

### Modules & linkage

| Feature | Status | Tests |
|---------|--------|-------|
| `module name;` | **Works** | skipped |
| `import pkg.name;` | **Works** | |
| `export` | **Works** | `055` |
| `asmalias a = b;` | **Works** | `065` |
| Undeclared PE symbols | **Works** | IAT + trampoline; `056` |
| Missing-symbol stub | **Works** | runtime exit |
| `cast(T)undeclared_fn(...)` | **Works** | overrides default `int` return |

### Types

| Feature | Status | Tests |
|---------|--------|-------|
| `bool` / `true` / `false` | **Works** | `093` |
| `cast(T) expr` / `cast(T){...}` | **Works** | C casts banned; `053`, `054` |
| `T[N] name` arrays | **Works** | C `T name[N]` banned; `050` |
| Slices `T[]`, `a[i..j]` | **Works** | `{length, ptr}`; `062` |
| Bounds checking default-on | **Works** | |
| `pointer` → `void*` | **Works** | `093` |
| `string` → `const char*` | **Works** | `093` |
| `null` | **Works** | `080`, `093` |
| `auto x = e` | **Works** | `093` |
| `T?` nullable | **Works** | `.value`, `!`; `080` |
| `fnptr` | **Works** | `081` |
| `move T*` | **Works** | transfer; use-after-move warnings; `087`, `096` |
| `shared T*` | **Partial** | borrow-conflict warnings; `076` |
| `atomic` / `thread_local` / `alignas` / `alignof` | **Works** | C11 keyword aliases (`thread_local` requires a compiled build or `ccap-llvm`; native `ccap run` does not support TLS); `125` |
| `class` | **Works** | synonym for `struct`; `092` |
| `refined T Name where (pred)` | **Works** | `089`, `090` |
| `invariant (pred)` in `struct` | **Works** | checked on field store / assign / param / return; `100`, `101` |
| `let name: T = init;` / `let name = init;` | **Works** | `107`, `113` |
| `cast<T>(x)` | **Works** | in addition to `cast(T)x`; `107` |
| `fn(params) -> ret` function-pointer type | **Works** | `107`, `108` |
| VLAs `T[n]` with runtime `n` | **Banned** | use slices or `alloca` |

### Control flow & functions

| Feature | Status | Tests |
|---------|--------|-------|
| `assert(cond[, msg])` | **Works** | runtime panic; `122` |
| `static_assert(cond[, msg])` | **Works** | `072` |
| `defer` | **Works** | `061` |
| `=>` shorthand | **Works** | `076` |
| Nested functions + capture | **Works** | locals before def; `086` |
| Typed `lambda (T x) => …` | **Works** | `075_test_lambda` |
| Enum switch exhaustiveness | **Works** | `076` |
| Optional `;` after `struct`/`enum` `}` | **Works** | `060` |
| `version (X)` / `static if (expr)` | **Works** | no scope; struct members; else-if chains; ids `c_cap`, `C_CAP`, `ccap`, `CCAP`, legacy `dmm`/`DMM`; `094`, `095`, `114`, `121` |
| `in` / `out (result)` contracts | **Works** | `102`–`104`, `115`, `116`, `120` |
| Capsular programming (`fn` / sockets / layers) | **Works** | `107`–`113` (section 6) |

### Methods & operators

| Feature | Status | Tests |
|---------|--------|-------|
| Methods in `struct { }` | **Works** | `Struct_method(Struct *this, …)` |
| `obj.method(args)` / `ptr->method` | **Works** | `082`, `088` |
| `foo:method(args)` | **Works** | mangled method same as `.`; else fnptr UFCS `foo.method(foo, args)`; `091`, `092` |
| `Class::method` out-of-line | **Works** | `092` |
| `this->field` | **Required** | no auto-deref |
| `` a `+ b `` | **Works** | `operator_plus` etc.; `083`, `084` |

### Tooling

| Feature | Status | Tests |
|---------|--------|-------|
| `ccap build/run/compile` | **Works** | |
| `-json-errors` | **Works** | |
| `-trace` | **Works** | `078` |
| `-check-leaks` | **Works** | `079` |
| `-no-refine-check` | **Works** | disables refined-type runtime checks |
| `ccap omni file.ccap` / `omni-view dir` | **Works** | omniscient timeline viewer; bundle in `<stem>.omni/`; `-omni-out`, `-omni-no-open` |
| `ccap-llvm` LLVM IR target | **Works** | emits textual `.ll`; `llvm-as`/`llc`/`clang`; core subset + dialect lowering, C ABI interop, variadic definitions, `__atomic_*`, TLS, `-g` DI metadata |
| DLL search beyond CWD | **Works** | exe dir + `PATH` (PE) |
| CMake x86_64 / i386 / arm / arm64 | **Works** | WIN32 / ELF / MACHO |

### Not implemented

Full D/Phobos/GC, `foreach`, templates/CTFE, ARC, auto-deref `this`, labeled break/continue, string `switch`, `>>>`, `~` concat, `.sizeof` / `.offsetof` / `.max`, `extern(C)` blocks, ELF IAT-style undeclared `.so` (dlsym only).

---

## 3. Syntax (normative)

See [c_cap_grammar.ebnf](c_cap_grammar.ebnf) for EBNF. Tutorial: [TUTORIAL.md](TUTORIAL.md).

```
module dotted.name;
import dotted.name;
export T f(...);
asmalias new = old;

T[N] a = { ... };
T[] s = a[i..j];
cast(T) expr
T? x;  x.value;  x!

T f(params) { } | => expr;
auto f = lambda (T x) => expr;

struct S { T m(); };     // or class
T S::m() { return this->x; }
obj.m(args);  ptr->m(args);
foo:m(args);             // method or fnptr-field UFCS
c = a `+ b;

defer stmt;
assert(cond[, "msg"]);
move T* p;  q = move p;
refined int Pos where (this > 0);
version (Windows) { ... } else { ... }
version = my_feature;
static if (sizeof(int) == 4) { ... }
int f(int x) in { assert(x > 0); } out (result) { assert(result > 0); } { ... }
```

Colon-call vs labels / `?:` / `case 1:`: only when the receiver is a struct or pointer-to-struct. Statement-start `ident:` is a label unless `ident` is a live struct variable.

---

## 4. Vs standard D BetterC (highlights)

| Topic | Standard D | Ĉ |
|-------|------------|-----|
| Extension | `.d` | `.ccap` |
| Pointer members | `p.x` auto-deref | `p->x` |
| Array literals | `[1,2,3]` | `{1,2,3}` |
| Methods `this` | instance, `this.field` | `Struct*`, `this->field` |
| Nested fn | free capture | hoist + frame; capture before def |
| Constants | `enum int N = 4;` | `enum { N = 4 };` |
| Size | `int.sizeof` | `sizeof(int)` |
| Fnptr arrays | `int function()[n]` | `alias F = int (*)(); F[n] t;` |
| Export | attributes | `export` |
| Bounds | `-boundscheck` | default on |
| Slices | GC heap | stack `{length,ptr}` |
| `foreach` / `~` / Phobos | yes | no |

Windows streams: prefer `printf` / `fflush(null)` rather than assuming `stdout` is a simple global.

---

## 5. RefinedC

Erased ABI: `Name` has the same layout as `T`. Checks on init, assign, `cast(Name)`, and refined parameters. Failure: `__rfc_refine_check` then abort, reporting file, line and type name.

Struct invariants use the same runtime check machinery:

```rfc
struct Range {
    int lo;
    int hi;
    invariant (this.lo <= this.hi);
};
```

`this` is the struct value. The invariant is checked after a field store into the object, on whole-object assignment, when passed as a parameter, on return, and on casts. Predicates may call functions; `refined` predicates are evaluated parenthesized.

Refined values are checked as struct fields, array elements, slice elements, aggregate struct initializers, and through pointer stores, pointer parameters and heap arrays (`105`, `106`). Two limits: a field-store recheck is skipped when the predicate mentions `.` or `->` (whole-object init/assign/cast still checks), and `refined` whose base type is itself a pointer is not fully supported - the meta type shares the `ref` slot with the pointee; refine the pointee instead. Implicit conversion from an unrefined pointer to a refined pointer type warns; use an explicit `cast()`.

```rfc
refined int Pos where (this > 0);
refined Range ValidRange where (this.lo <= this.hi);

Pos n = 3;
ref(n);                    // fat assign-ref { ptr, on_assign }
__has_member(T, field)     // compile-time 0/1
__implements(T, Spec)      // field names + compatible types
```

Identity is a meta `Sym` on `type.ref` (no VT bit — `VT_STRUCT_MASK` occupies those bits). Field-store recheck applies to stack objects when the predicate does not mention `.` / `->`. Tests: `089`, `090`.

Non-goals: SMT, `forall`, refinement polymorphism, ABI changes.

Known limits: invariants are not re-checked for field writes through pointers or `this->` in methods (they are caught at the next boundary check: return, pass, copy, cast); file-scope refined/invariant initializers are not checked at compile time; `move` on struct values is not supported.

---

## 6. Capsular programming

Capsular programming features are available in `.ccap` dialect files:

- `fn` declarations: `[static] [inline] [extern] fn name[sockets](params) -> ret { ... }`,
  prototype `;`, shorthand `=> expr;`; omitted return type is `void`.
- Socket blocks: `[log: fn(int), calc: fn(int, int) -> int]` become leading
  function-pointer parameters. A function with a socket block is a capsule; a
  function without one is a leaf.
- `fn(params) -> ret` function-pointer type syntax (nestable).
- Socket-wired calls: `callee[sock1, sock2](args)` (also through function-pointer
  values). The socket count must match a known capsule's socket count (hard error).
- `let name: Type = init;` / `let name = init;` (defaults to `int`), also in
  `for` initialisers.
- `cast<T>(expr)` in addition to `cast(T)expr`.
- Decorators before a declaration: `@export` (export attribute; no arguments)
  and `@import("name")`, which inlines `lib/name.ccap` (searched in the source
  dir, cwd, `$CCAPROOT`, include paths; deduplicated). Unknown decorators are
  rejected.
- `module a.b.c;` sets the package to the first component (`a`).
- Layers: `layer ui;` or `layer ui: db, util;` declares the file's layer and the
  layers it may call (same package; direct dependencies only). A file without a
  layer declaration has no layer.

Capsular constraint:

- Any function may call any **leaf** function by name.
- Inside a capsule function, its socket parameters and function-pointer data
  parameters are callable; a capsule function is callable by name when the
  caller's layer is the same layer or lists the callee's layer in its `layer`
  dependencies (same package), or when it is passed via a socket/function-pointer
  parameter.
- Violations are hard errors: `Capsule Violation: Function 'X' called 'Y' which
  is not in its socket list. Available sockets: [...]` with the call site's
  file:line.
- Undeclared callees remain allowed (dynamic/extern symbols, CLI compatibility).
- Known capsule calls are checked immediately (before argument type errors);
  forward references are validated at end of translation unit.
- Calling a leaf function with `[...]` socket syntax is an error (`takes no sockets`).

Tests: `107`–`113`.

---

## 7. Architecture

Single-pass, no IR/AST dump:

```
.ccap → tccpp.c (next) → tccgen.c (decl/block/unary/postfix)
     → targets/*/ *-gen.c → tccpe.c / tccelf.c
```

| Area | Files |
|------|--------|
| Lexer / kebab / strings | `tccpp.c` |
| Keywords | `tcctok.h` |
| Dialect flag | `libtcc.c` |
| Parser | `tccgen.c` |
| PE undeclared | `tccelf.c`, `tccpe.c` |
| CLI | `tcc.c` |
| Imports | `import/core/stdc/*.ccap` |
| Omni metadata/instrumentation | `tccgen.c` (`OmniCtx`, `omni_emit_line`, `omni_run_begin/end`) |
| Omni runtime helper | `libtcc.c` (`omni_helper_code`, compiled into the JIT state) |
| Omni viewer bundle | `omni/` (`index.html`, `style.css`, `model.js`, `app.js`) |

`vtop` is the operand stack (`SValue`: type, register, constant/local). Backends: `targets/x86_64`, `i386`, `arm`, `arm64`, and `targets/llvm/llvm-gen.c` (textual LLVM IR target).

### LLVM IR target (`ccap-llvm`)

The LLVM target is an additional TinyCC backend selected at compile time with
`TCC_TARGET_LLVM`. It shares the entire lexer, parser, dialect lowering, and
`tccgen.c` virtual-register code generator with the native compiler; only the
target code generator and output writer change. `ccap` does not link LLVM
libraries.

```
.ccap source
  -> tccpp.c (no preprocessor in dialect) -> tccgen.c (SValue/vstack, dialect,
     contracts/refine/defer lowering, generic register allocator)
  -> targets/llvm/llvm-gen.c (backend hooks: load/store, gen_opi/gen_opf,
     jumps, calls, prolog/epilog, struct copy)
  -> per-function LLVM IR text accumulated in module state
  -> tcc_output_llvm() -> textual .ll
  -> llvm-as (validation) -> llc -filetype=obj -> clang (link)
```

CMake builds `libccap-llvm` (shared library, `libtcc.c` with
`TCC_TARGET_LLVM`) and `ccap-llvm` (CLI from `tcc.c`). The target is built with
`CONFIG_TCC_BCHECK=0` and `CONFIG_TCC_BACKTRACE=0`; on Windows it reuses the
`TCC_TARGET_PE` headers/ABI while `llvm-gen.c` supplies the x86-64-style
pointer/size model and relocation constants needed by generic code.

#### Backend model

- Virtual registers: TinyCC's `NB_REGS = 12` virtual registers (6 integer, 6
  floating) are LLVM `alloca`s in the entry block (`%vr0`..`%vr5` i64,
  `%vr6`..`%vr11` double). `load`/`store` transfer between these allocas and
  memory/constants; 32-bit integer values are canonicalized as zero-extended
  i64 (matching x86-64 register semantics), with `gen_cvt_sxtw` performing
  explicit sign extension when widening signed 32-bit values.
- Frame model: `loc` offsets (negative locals/parameters) are addressed
  relative to `%frame_base`, a GEP into one function-wide `%frame` alloca sized
  at epilog time from the final `loc`. Parameters are spilled in the prolog;
  small struct parameters are received as integer scalars and stored into the
  frame, large struct parameters are received as `ptr` values stored as frame
  slots, and large struct returns use a hidden pointer parameter stored at
  `func_vc`.
- Control flow: TinyCC `ind` offsets are monotonic token positions mapped to
  `(basic block, instruction index)` positions. `gjmp`/`gjmp_cond` create
  placeholder branch records with patch chains (`gjmp_append`/`gsym_addr`
  resolve chains to labels). Conditional branches test `%cmp_slot` (an i1
  alloca written by integer `icmp` and floating `fcmp` operations);
  `VT_CMP` values are materialized from `%cmp_slot`, and `VT_JMP`/`VT_JMPI`
  values use `%vjmp_slot` with explicit taken/fallthrough blocks. The x86
  `CODE_OFF` suppression behavior is mirrored for `VT_JMP` materialization.
- Functions and calls: `gfunc_prolog` emits LLVM function headers/signatures
  from the TinyCC function type (dso_local for exported functions, internal for
  STB_LOCAL/static functions), stores incoming parameters into frame slots,
  and sets up the hidden struct-return pointer when required. `gfunc_call`
  evaluates arguments right-to-left through `gv()`, applies default promotions
  for variadic/old-style calls, handles indirect calls through `inttoptr`, emits
  an explicit function type on calls, and stores scalar results into the
  return virtual register. External calls produce LLVM `declare`s (merged by
  name); unknown-prototype/helper calls derive their call type from actual
  arguments.
- C ABI interop (clang-linked C, Windows x64): on PE builds
  `ll_small_struct_abi_size()` classifies structs of size 1, 2, 4, or 8 bytes
  as scalar integer values (`i8`/`i16`/`i32`/`i64`) for both parameters and
  returns; `ll_param_llvm_type()`/`gfunc_sret()` apply this consistently to
  definitions, direct calls, and function-pointer calls. Larger structs are
  passed as `ptr` and returned through the hidden sret pointer. On non-PE
  builds all structs use pointer parameters and hidden sret returns. Defined
  data symbols are exported as LLVM aliases to their internal section global
  (`@name = alias ... @__ccap_s<N>`), `static` data/functions are `internal`,
  unresolved extern data becomes `external global i8`, and external TLS data
  becomes `external thread_local global i8`. Callbacks passed to C use the same
  entry-point signatures (`dso_local`, system ABI types).
- Variadic function definitions (`TCC_TARGET_LLVM` + PE): TCC's Windows x64
  `va_list` (`char *`) and `__builtin_va_arg` macro are used. The frontend adds
  `TOK_builtin_va_start` for the LLVM target; `parse_builtin_params(0, "ee")`
  plus `gen_va_start()` drops the `last` expression and lowers the call to
  `llvm.va_start.p0(ptr %ap.local)`. The declaration is emitted once per module
  as `declare void @llvm.va_start.p0(ptr)`. Non-PE variadic definitions fail
  with an explicit "LLVM IR target: defining variadic functions is only
  supported on Windows x64" error.
- Atomic builtins: `tccgen.c`'s `parse_atomic()` lowers `__atomic_*` calls to
  helper names `__atomic_<op>_<size>`; `gfunc_call()` detects those direct
  calls and hands the argument values/types to `ll_try_emit_atomic()`.
  Supported operations: `store`, `load`, `exchange`, `compare_exchange`,
  `fetch_{add,sub,or,xor,and,nand}`, and `{add,sub,or,xor,and,nand}_fetch`
  for sizes 1/2/4/8. They lower inline to LLVM `store atomic`, `load atomic`,
  `atomicrmw` (`xchg`/`add`/`sub`/`or`/`xor`/`and`/`nand`), and `cmpxchg` with
  `seq_cst` ordering and natural alignment (memory-order arguments are ignored;
  `compare_exchange` loads the expected value, performs `cmpxchg`, writes the
  old value back to the expected pointer, returns the i1 success flag as i64,
  and ignores the weak flag). Unrecognized `__atomic_*` helpers report an
  explicit error. Other builtins are emitted as normal external calls.
- TLS: `SHF_TLS` sections are skipped by the generic section/alias emitters.
  `ll_emit_tls_globals()` scans TLS section symbols and emits named
  `thread_local` globals with either byte-string or packed-relocation
  initializers (matching the normal section emitter's relocation strategy);
  local/non-exportable TLS symbols get deterministic internal names
  (`__ccap_tls_<symidx>`). Symbol addresses go through
  `llvm.threadlocal.address.p0(ptr @sym)` before GEP/load/store, and external
  TLS references emit `@name = external thread_local global i8`. Both
  `__thread` and the `thread_local` alias work; native `ccap run` still rejects
  TLS at runtime, while compiled native and `ccap-llvm` executables work.
- Globals and data: at output time each allocated non-executable non-TLS
  section is emitted as one internal LLVM global (`@__ccap_s<N>`). Sections
  without relocations become `[N x i8]` constants/zeroinitializer; sections with
  relocations become packed structs `<{ [gap x i8], ptr, ... }>` with
  `getelementptr` constant expressions for target symbols (including section
  offsets/addends). `SHN_COMMON` symbols become named zero-initialized globals.
  Exported data symbols become LLVM aliases into the section global; unresolved
  data symbols become `external global i8`; unreferenced/static symbols stay
  internal.
- Types: `char`/`_Bool` -> i8, `short` -> i16, `int`/`enum` -> i32,
  `long long` -> i64, pointers/function pointers -> `ptr`, `float` -> float,
  `double` -> double. Structs/unions/bitfields/arrays are lowered through
  address/offset operations (`gen_struct_copy` uses
  `llvm.memmove.p0.p0.i64`). On Windows/TCC PE builds `long double` is handled
  by the frontend's double-for-long-double mapping; on non-PE builds long
  double operations report an explicit error.
- Debug info (`-g`): `tccdbg.c`'s `tcc_debug_line()` calls the target hook
  `llvm_debug_line(s1, filename, line)` when `TCC_TARGET_LLVM` is defined.
  `targets/llvm/llvm-gen.c` records files/lines and, when `-g`/`do_debug` is
  active, emits `!DICompileUnit`, `!DIFile`, `!DISubprogram` (per function),
  `!DISubroutineType`, and `!DILocation` nodes plus `!llvm.dbg.cu` and
  `!llvm.module.flags` (`Debug Info Version` 3, `wchar_size` 2). Every emitted
  instruction in a function gets a `!dbg !N` location tag. This is file/line/
  function-level metadata only (no local variable, type, or scope DI nodes).
- Error handling: native `run` and `omni` are rejected at CLI parse time with
  an LLVM-target message; inline asm, non-PE long double, non-PE variadic
  definitions, unsupported atomic helpers, and unsupported constructs fail
  with explicit "LLVM IR target: ..." diagnostics. VLAs remain rejected by the
  dialect parser. The native `ccap` target is unaffected.

#### Testing

`scripts/run_llvm_tests.py` compiles every `test-llvm/*.ccap` fixture with
`ccap-llvm`, validates the result with `llvm-as`, emits an object with `llc`,
links it with `clang` (`-lmsvcrt-os` on Windows MSYS2 UCRT), runs it, and
compares normalized stdout and exit status against native `ccap run` on the
same source (fixtures with a `.expect` file, such as TLS, compare against that
file instead when native `run` cannot execute them). It also checks explicit
error fixtures in `test-llvm/errors/`, CLI rejections (`run`, `omni`),
mixed-link fixtures in `test-llvm/interop/` (the `.ccap` side is compiled by
`ccap-llvm`; the `.c` helper is compiled by `clang` and both objects are linked
together), and `-g` debug checks (compile to `.ll`, require `!llvm.dbg.cu`/
`!DICompileUnit`/`!DISubprogram`/`!DILocation`/`!dbg !`, validate with
`llvm-as`, link, run, and compare against native).

### Adding a keyword

1. `DEF(TOK_FOO, "foo")` in `tcctok.h`.
2. Handle in `block()`, `parse_btype()`, or `unary()` in `tccgen.c`.
3. Gate on `is_d_lang_current(tcc_state)`. Demote in C mode if needed (`tccpp.c`).

Slice lexer: `parse_num` must not swallow `..` (`0..3`). Anonymous slice structs use `(anon_sym++) | SYM_STRUCT`, never token 0.

---

## 8. Omniscient debugger

`ccap omni` implements an ODB-style history-logging omniscient debugger for
run-mode `.ccap` programs. The program runs once; line events, call frames,
typed local snapshots (stored as per-variable history lists) and stdout/stderr
output are recorded into a viewer bundle. A static HTML/CSS/JS viewer then
navigates the recorded timeline forward and backward without re-execution.

### CLI

```
ccap [options...] omni infile [program args...]
ccap omni-view dir
```

| Option | Meaning |
|--------|---------|
| `-omni-out dir` | write the viewer bundle to `dir` (default `<stem>.omni` in cwd) |
| `-omni-no-open` | record without opening the browser (`CCAP_OMNI_NO_OPEN=1` also suppresses opening) |
| `-omni-override site:occurrence:var=hex` | overwrite a variable's bytes at a line event (repeatable; 1-based occurrence of that `site`) |
| `omni-view dir` | open an existing bundle's `index.html` in the browser |

Options may appear before or after the `omni` word but before the input file
(the usual TinyCC `run`-style parsing; tokens after the file are program args).
`ccap omni` forces `TCC_OUTPUT_MEMORY` (JIT run mode). Tests: `test-omni/`
fixtures and selected `test-d/` programs run by `python scripts/run_omni_tests.py`.

### Pipeline

```
.ccap source
  → tccgen.c: omni_emit_line / enter / leave metadata + generated __omni_* calls
  → libtcc.c: omni_helper_code compiled into the same TCC JIT state (do_omni off
              while compiling the helper so it is never instrumented)
  → tccrun.c: tcc_run() calls omni_run_begin() before entering main, then
              omni_run_end(exit_code) after main returns or __rt_exit longjmps
  → bundle directory: index.html + style.css + model.js + app.js (copied from
              omni/), meta.js (compiler metadata + embedded source text),
              events.js (runtime event log + exit code)
  → viewer: model.js builds timeline/frame/value histories; app.js renders UI
```

`omni_run_begin()` writes `meta.js` (including the original argv/cwd and any
applied override specs), copies assets, resolves the helper symbols
`__omni_set_path` and `__omni_add_override`, and passes the events path plus
parsed override records to the helper. Invalid `-omni-override` specs are
reported before the program runs. `omni_run_end()` resolves `__omni_finish`,
calls it with the exit status reported by `tcc_run` (covering normal return,
`return N`, `exit()` and runtime `assert` failures), then prints the bundle
location and optionally opens the browser. If the viewer assets are missing,
`ccap` reports an error before running the program.

### Instrumentation semantics

For each instrumented `.ccap` / literate source function (`gen_function`):

- `__omni_enter(fn_id)` is emitted after the prolog/parameter setup, before
  in-contracts and the body. `__omni_leave(fn_id)` is emitted before epilog /
  return-value register setup (and at the void epilog), so it never clobbers
  return registers. Every normal return/fallthrough path balances
  enter/leave; abnormal termination (panic/`exit`/hard crash) ends the recorded
  trace without unwinding the active frames.
- Line events use **pre-execution state** for expression statements, `if` /
  `while` / `for` / `do` / `switch` header evaluations, `return`, `assert`,
  `break`, `continue`, `goto`, `defer` and `asm`: the event is generated before
  the statement's expression/condition, so output or calls in that statement
  appear *after* its line event in the timeline. Loop-header events are emitted
  at the loop back-edge label, so each condition check (including the final
  failed check) emits an event.
- Declaration events are emitted after the declaration's initializer (and after
  the symbol is on the local stack), so the newly declared variable and its
  initialized value are visible on that line. Consecutive declarations each
  emit their own event using the line captured before their declarator.
  An uninitialized local shows its current (indeterminate) bytes on its
  declaration event.
- `__omni_line(site_id)` opens a line event; the compiler then emits
  `__omni_val(var_id, &var, capture_size)` for every active local/parameter
  (declaration order) and `__omni_end_line()`. Active variables are collected
  from the current function's `local_stack` (stopping at `cur_base`), excluding
  static/extern/typedef/VLA/function/void symbols and other non-variables.
- Refined types are resolved to their base storage type for snapshots. Arrays,
  structs and pointers are captured as raw target bytes; capture length is
  capped at 512 bytes per variable (runtime also caps at 1024).
- Function identifiers are contiguous metadata indices; variable IDs are
  globally unique; each static instrumentation point gets one `site` with the
  active variable IDs at that point. Loop sites are reused across iterations.

### Runtime helper and trace format

`omni_helper_code` (compiled as C into the JIT state) provides:

- Frame stack (`__omni_enter` / `__omni_leave` with monotonic frame IDs),
  line event writer, per-`(frame, var)` byte cache that emits only changed
  variable values, JSON string escaping, and `__omni_finish(code)`.
- Post-hoc override support: `__omni_line(site)` increments a per-site
  occurrence counter; `__omni_add_override(site, occurrence, var, bytes, len)`
  stores override bytes before the run; when `__omni_val(var, ptr, size)` is
  called at the matching `(site, occurrence, var)`, it overwrites `ptr` with
  the override bytes before snapshotting and before the statement executes.
  The most recently added matching override wins.
- stdout/stderr wrappers for `printf`, `fprintf`, `puts`, `putchar`, `fputs`
  and `fputc`. Each call formats the output, records an output event tagged
  with stream id 1 (stdout) or 2 (stderr), then forwards it to the real stream
  via `fwrite`. Calls to streams other than stdout/stderr are forwarded without
  recording; `fwrite` and raw OS writes are not intercepted.
- The helper writes `events.js` incrementally using `fwrite` (no `printf`),
  starting with `window.__CCAP_OMNI_EVENTS__ = [`; `__omni_finish(code)` closes
  the array and writes `window.__CCAP_OMNI_EXIT__ = code;`.

`meta.js` defines `window.__CCAP_OMNI_META__`:

```json
{
  "format": "ccap-omni-v1",
  "program": "stem",
  "cwd": "C:/work/project",
  "argv": ["ccap.exe", "-omni-out", "trace", "omni", "program.ccap"],
  "overrides": ["1:1:3=05000000"],
  "files": [{"path": "...", "text": "original source text"}],
  "functions": [{"name": "main", "file": 0, "line": 15}],
  "vars": [
    {"name": "p", "fn": 0, "size": 8, "capture": 8,
     "type": {"kind": "struct", "name": "Point", "size": 8,
              "fields": [{"name": "x", "offset": 0, "type": {"kind": "int", "size": 4, "signed": 1}}]}}
  ],
  "sites": [{"fn": 0, "file": 0, "line": 17, "vars": [3, 4]}]
}
```

Type kinds emitted: `int` (with `size`, `signed`), `char`, `bool`, `float`,
`double`, `enum` (with `values`), `ptr`, `array` (`len`, `elem`), `struct` /
`union` (field `offset`, optional `bit_offset`/`bit_size`, nested `type`) and
`opaque` fallback. `files[].text` is the original source (for literate `.md`,
the Markdown with fences; line numbers map to original Markdown lines).
`events.js` defines `window.__CCAP_OMNI_EVENTS__` as an array of:

```json
{"k":"enter","fn":0,"fr":1}
{"k":"line","fr":1,"site":2,"vars":[[3,"00000000"]]}
{"k":"out","s":1,"x":"i=0 total=0\n"}
{"k":"leave","fn":0,"fr":1}
```

`vars` is the delta list of changed variables for that frame at that line
(hex little-endian raw bytes; omitted values are unchanged from earlier history).
`k:"line"` and `k:"out"` are visible timeline steps; `enter`/`leave` are hidden
and only reconstruct the call stack. Runtime frame IDs monotonically increase,
so recursive calls have distinct histories.

### Viewer model and UI

`omni/model.js` is a pure JS layer (also exported for Node tests):

- Builds `steps` containing only line and output events; each line step stores
  a stack snapshot of `{frameId, fn, siteId}` (top last), the current site, and
  `siteOccurrence` (1-based occurrence count of that site in this run).
- Maintains `varHistory["frame:varId"]` arrays of `{step, hex}` entries from
  line-event deltas; `getValueHex` / `getFrameVars` use binary search for the
  latest entry with `step <= requestedStep`, giving O(log n) state-at-time
  reconstruction and instant backward stepping.
- Maps active variables per frame from the frame's last executed site `vars`
  list, formats values with the type descriptors (integer, unsigned, char,
  bool, float/double, enum name, pointer `null`/`0x...`, array, struct/union,
  bitfields, opacity/truncation fallback), exposes value histories,
  `collectOutput(step, filter)` for stdout/stderr console reconstruction, and
  line-index lookup for jumping from source lines.
- Value editing helpers: `encodeValue(vmeta, text)` parses and encodes scalar
  values (int/char/bool/enum/float/double/ptr, with `hex:<bytes>` for any type)
  into little-endian hex bytes with range checks; `editableValue(vmeta, hex)`
  formats a current value for editing;
  `buildRerunArgv(meta, stagedOverrides)` inserts `-omni-override` flags into
  the original `meta.argv`; `quoteCommandArg(arg)` quotes command-line args.
- `omni/app.js` renders the header/exit badge, toolbar (first/prev/next/last,
  prev/next line, prev/next output, Reload, slider, keyboard shortcuts), trace
  list with line/output filters, source tabs and line highlighting/executed
  shading, clickable call stack and variable inspector with value-history jumps,
  an Edit & rerun panel (Edit button per editable variable, value input, staged
  override list, generated rerun command with Copy button), and a console pane
  with All/stdout/stderr filters. `omni/style.css` is the light retro theme.
  Assets are copied into the build output by CMake; `ccap` locates them via
  `CCAPROOT/omni`, the compiler lib path, or `./omni`.

### Post-hoc value edits and rerun

The viewer supports non-live, post-hoc edits:

1. At a line event, click `Edit` on an active variable. Editing is enabled only
   for variables of the frame executing that line event (the current/top frame)
   with a captured value; arrays/structs can be edited via `hex:<bytes>` when
   their full size was captured.
2. Enter a new value. `encodeValue` validates type/range and produces
   little-endian bytes. Clicking `Stage override` records
   `(site, occurrence, varId, hex)`. Multiple edits can be staged; staging the
   same target again replaces it.
3. The viewer builds a rerun command from `meta.argv` with
   `-omni-override site:occurrence:var=hex` flags inserted, plus the original
   working directory (`meta.cwd`). Copy the command, run it (same directory),
   then click `Reload` or use the newly opened viewer tab.
4. On rerun, `__omni_line` counts occurrences per site; at the matching
   occurrence, `__omni_val` copies the override bytes into the local variable
   before snapshotting. The new trace shows the edited value at that line event,
   and later statements/output/control flow reflect the change. Applied specs
   are recorded in `meta.js` (`overrides` plus the original `argv`), so chained
   edits retain earlier flags and the viewer lists applied overrides.

Targeting is deterministic for single-threaded programs: identical prefix
execution yields the same site IDs and occurrence numbers. An edit that changes
control flow can shift later occurrences; subsequent edits target occurrences
in the new trace. Raw `-omni-override` options can also be passed on the CLI
without the viewer. This is not live memory mutation: the program has already
exited, and each edit requires a rerun.

### Known limitations (omni v1)

- Run-mode JIT programs only; no standalone `-o` executable recording.
- Only `.ccap` and literate `.md` user code is instrumented; `.c` sources and
  system/library internals are not.
- Line/statement granularity; subexpressions and intra-line changes are not
  separate events. Case/default label lines without statements do not emit a
  separate line event. Declarations emit after initialization (so a call in an
  initializer runs before the declaration's line event).
- Locals and parameters only: no globals, heap object fields, pointer-target
  dereference, or thread IDs; single-threaded recording assumption.
- Output capture covers common stdio calls listed above; direct `fwrite`, raw
  OS writes (`write`/`WriteFile`) and library-internal output are not captured.
- Variable snapshots are capped at 512 bytes (runtime 1024); VLA/unbounded
  arrays are skipped. Uninitialized locals show indeterminate bytes at their
  declaration event.
- Trace runtime performs allocations and file I/O, which can perturb native
  heap layout/addresses (e.g. allocators relying on in-place `realloc`);
  program behavior under instrumentation can differ from an uninstrumented run.
- A hard crash or `_exit` before `__omni_finish` can leave `events.js` without
  its closing `];`/exit code. There is no event-count/trace-size cap yet; viewer
  trace list rendering is not virtualized.
- Browser auto-open uses the platform shell (`cmd /c start`, `open`,
  `xdg-open`); `-omni-no-open`/`CCAP_OMNI_NO_OPEN` disables it.
- Value editing is post-hoc via rerun, not live mutation. Only active
  locals/parameters of the currently executing frame at line events can be
  edited; arrays/structs require captured full bytes and `hex:<bytes>`. Staged
  edits require copying/running the generated command manually from the static
  viewer; there is no in-browser process spawn or live memory write. Reruns
  overwrite the bundle directory; reload the viewer (or use the new tab). An
  edit changing control flow can shift later occurrence targets; overrides that
  never match a line event have no effect.

---

## 9. Tests

```
python scripts/run_ported_tests.py
# 123 passed (000–125; skip 059/064/066/067 examples)

python scripts/run_omni_tests.py
# 10 passed: omni/basic, recursion, exit_code, assert_fail, defer_contracts,
#            literate, recursion_and_nested, override_value, override_loop,
#            override_invalid (requires Node for model checks)

python scripts/run_llvm_tests.py
# 23 passed on gcc/Ninja and MSVC: 13 positive fixtures (advanced, aggregates,
#            atomics, basic, calls, control, dialect, floating, globals,
#            pointers, spill, tls, variadic); errors/asm; cli/run, cli/omni;
#            interop/{abi,atomics,globals,tls,variadic} with clang C helpers;
#            debug/{basic,advanced} with -g
```

| Tests | Area |
|-------|------|
| `000`–`048` | Core C-like |
| `049`–`057` | alias, array, asm, atomics, cast, export, undeclared, matrix |
| `058`, `060`–`063` | fnptr, semicolons, defer, slices, inline |
| `065`, `068`–`075` | asmalias, float, anon struct, variadic, arena, assert, strings, kebab, lambda |
| `076`–`080` | `=>` / enum switch / shared, literate, trace, leaks, nullable |
| `081`–`088` | fnptr interface, methods, operators, nested, move |
| `089`–`090` | refined, assign-ref |
| `091`–`093` | colon UFCS, class/`::`, builtins |
| `094`–`099` | `version`, `static if`, move warnings, refine failure/array, no-check switch |
| `100`–`101` | struct invariants (pass/fail) |
| `102`–`104` | function contracts (pass/fail in/out) |
| `105`–`106` | refined types in structs, arrays, slices, pointers |
| `107`–`113` | Capsular programming: syntax, sockets, layers, violations, decorators |
| `114`–`120` | conditionals in structs, contract/assert errors, void out, no-refine invariants |
| `121` | literate `cap` fence, rebrand `version()` identifiers |
| `122` | runtime `assert` failure message |
| `123`–`124` | removed `@wasi` / `@capsule` decorators rejected |
| `125` | `atomic`, `alignas`, `alignof` C11 aliases |
