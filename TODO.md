# TODO

## LLVM IR target (Phase 1 complete)

- [x] Target plumbing: `TCC_TARGET_LLVM`, `targets/llvm/llvm-gen.c`, separate CMake
  `ccap-llvm` / `libccap-llvm` target, `.ll` output CLI, reject `run`/`omni`
- [x] Phase 1 LLVM IR backend: virtual-register/alloca model, functions,
  params/locals, scalars, pointers/arrays/structs basics, globals/strings,
  control flow, calls/varargs, external libc declarations; explicit errors for
  TLS, atomics, inline asm, variadic definitions, debug info, non-PE long double
- [x] LLVM IR test runner (`scripts/run_llvm_tests.py`): `llvm-as` validation,
  `clang`/`llc` executable build, stdout/exit comparison with native `ccap`;
  16 tests passing on gcc/Ninja and MSVC (9 positive fixtures + 4 error
  fixtures + 3 CLI rejections)
- [x] Phase 2 dialect/aggregate coverage verified through frontend lowering:
  structs/unions/bitfields, fn pointers, nested functions/captures, slices,
  defer/contracts/assert/refinement helpers, methods/classes, let/capsules
  (existing `test-d` suite passes through `ccap-llvm` except tests requiring
  native `-trace`/`-check-leaks` options, inline asm, and Windows UCRT
  `realloc` in-place assumptions in 071; `052`, `070`, and `125` verified
  through `ccap-llvm`)
- [x] Docs: README, doc/SPEC.md, doc/TUTORIAL.md, site updates for LLVM IR target

## LLVM IR target next phase (approved)

- [x] C ABI interop with clang-compiled C libraries: exact Windows x64 ABI for
  small struct params/returns, exported global aliases and static visibility,
  shared extern globals/functions/callbacks
- [x] Variadic function definitions in `ccap-llvm`: Windows x64 `__builtin_va_start`/`va_list` lowering to `llvm.va_start.p0`
- [x] Atomic builtins (`__atomic_*`) in `ccap-llvm`: lowered inline to LLVM atomic load/store/atomicrmw/cmpxchg with `seq_cst`
- [x] TLS (`__thread`/`thread_local`) in `ccap-llvm`: `thread_local` globals plus `llvm.threadlocal.address.p0`
- [x] LLVM debug info (`-g`): LLVM DI metadata (compile unit, file, subprogram, line locations)
- [x] Expand `test-llvm` fixtures for nested functions/captures, slices, methods/classes, let/capsules (`advanced.ccap`)
- [x] Add C/ccap mixed-link interop tests to `test-llvm` (`interop/{abi,atomics,globals,tls,variadic}`)
- [x] Refresh `gh-pages` site branch after LLVM docs/site updates
- [x] LLVM test runner extended for `.expect` output, clang C mixed-link, and `-g` metadata; 23 tests pass on gcc/Ninja and MSVC

## Omniscient debugger (completed)

- [x] Compiler metadata + instrumentation (`ccap omni`): line events, function
  enter/leave, locals/params snapshots, type descriptors, source embedding
- [x] Runtime recorder helper: event trace writer, variable change history,
  stdout/stderr capture via stdio wrappers, exit finalization
- [x] Viewer bundle + CLI integration: `-omni-out`, `-omni-no-open`,
  `ccap omni-view`, viewer asset copy/open in CMake
- [x] Static HTML/CSS/JS timeline viewer: source pane, trace timeline,
  call stack, variables + value history, stdout/stderr console, backward stepping
- [x] Automated omni tests (line order, values/history, output streams,
  recursion/call stack, exit/failure finalization) on gcc and MSVC
- [x] Post-hoc value editing + rerun: `-omni-override site:occurrence:var=hex`,
  runtime override application, viewer Edit UI/value encoding and rerun command
  generation
- [x] Docs: README, doc/SPEC.md, doc/TUTORIAL.md, site updates for omni debugger

## Completed (current batch)

- [x] Single dialect extension `.ccap` (previously `.rc`; replaces `.dmm` and `.rfc`); literate `.md` kept
- [x] Audit: removed no-op `@capsule` / `@wasi` decorators (unknown decorators
  now rejected), fixed `-trace` enum / string struct-field output, verified
  warning assertions (076), split runtime `assert` vs `static_assert` coverage,
  added `atomic` / `alignas` / `alignof` test, decorator rejection tests
  (tests 122-125; 123 total)
- [x] Audit fixes 1-8:
  - version / static if inside struct bodies
  - else static if / else version chains
  - return inside a contract block -> compile error
  - out contract on void function falling off the end
  - contract on inline function -> error
  - -no-refine-check disables struct invariants
  - assert message must be a string
  - top-level assert in dialect -> error
- [x] Capsular programming syntax: `fn` decls (`[static|inline|extern] fn name[sockets](...) -> ret`,
  prototypes, `=>`), socket blocks, `fn(...) -> ret` types, socket calls
  `callee[sock1, sock2](args)`, `let`, `cast<T>(x)`, decorators
  (`@export`, `@import("lib")`)
- [x] Capsular constraint validation with `Capsule Violation` errors; socket-count
  hard errors; immediate check for known capsules; deferred check for forward refs
- [x] Layers: `layer ui;` / `layer ui: db, util;`; package from `module` first segment
- [x] Source-relative import fallback
- [x] Rebrand to Ĉ / c cap: executable `ccap.exe` + `libccap.dll`, targets
  `ccap` / `libccap`, env `CCAP` / `CCAPROOT` / `CCAP_ARCH` / `CCAP_OS`,
  `version()` ids `c_cap` / `C_CAP` / `ccap` / `CCAP` (legacy `dmm` / `DMM` kept),
  leak wrappers `ccap_malloc`/`ccap_calloc`/`ccap_realloc`/`ccap_free`,
  `import core.cap.arena`, literate fence tags `cap` / `ccap` / `c_cap`
  (legacy `dmm` kept), grammar `doc/c_cap_grammar.ebnf`, Ĉ banners, docs
- [x] Tests 107-125; runner passes `-I test-d` (123 tests total)

## Known limitations (documented in doc/SPEC.md)

- File-scope refined/invariant initializers are not checked at compile time.
- Struct invariants are not rechecked on pointer / `this->` field writes until
  the next boundary check (return, pass, copy, cast).
- `move` on struct values is not supported.
- Capsular programming exotic types (`_BitInt`, `_Decimal*`, `_Complex`, `_Imaginary`,
  `constexpr`) are not supported.
