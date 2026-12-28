# TODO

## Completed (current batch)

- [x] Single dialect extension `.rc` (replaces `.dmm` and `.rfc`); literate `.md` kept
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
  (`@export`, `@capsule`, `@wasi`, `@import("lib")`)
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
- [x] Tests 107-120; runner passes `-I test-d`

## Known limitations (documented in doc/SPEC.md)

- File-scope refined/invariant initializers are not checked at compile time.
- Struct invariants are not rechecked on pointer / `this->` field writes until
  the next boundary check (return, pass, copy, cast).
- `move` on struct values is not supported.
- `@wasi` is parsed and accepted; no wasm attributes are emitted.
- Capsular programming exotic types (`_BitInt`, `_Decimal*`, `_Complex`, `_Imaginary`,
  `constexpr`) are not supported.
