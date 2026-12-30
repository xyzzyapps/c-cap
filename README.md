<p align="center">
  <img src="doc/logo.svg" width="160" alt="Ĉ — c cap logo">
</p>

# Ĉ — c cap

**Ĉ** is an experimental extension to C that aims at supporting strong encapsulation in C along with refinement types, contracts, move-linearity, and `defer` cleanup. Dialect files have no preprocessor (`#` directives are rejected); modules are imported with `import pkg.name;`. This encapsulation model is called **capsular programming**. Ĉ is implemented as a TinyCC fork that compiles the `.ccap` dialect (`.c` stays C).

**Start here:** [doc/TUTORIAL.md](doc/TUTORIAL.md)

Language spec: [doc/SPEC.md](doc/SPEC.md) · Grammar: [doc/c_cap_grammar.ebnf](doc/c_cap_grammar.ebnf)

## Features

- Nested comments `/+ +/`, raw strings `r"..."`, heredocs `q{...}`
- `import pkg.name;` (no C preprocessor in dialect files)
- D-style `cast(T)`, `T[N]` arrays, slices `T[]` / `a[i..j]`, bounds checks on by default
- `class` / `struct` methods; call with `r:scale(2)` (also `.` / `->`)
- Out-of-line `Class::method`, colon UFCS on function-pointer fields
- `defer`, `assert`, nested functions, typed `lambda`, `=>` shorthand
- `pointer`, `string`, `null`, `auto`, `T?`, `move T*`, refined types, struct invariants
- `export`, undeclared dynamic symbols, `-trace`, `-check-leaks`
- `version (X)` / `static if (expr)`, `-version=Name`, move-linearity warnings, `-no-refine-check`
- function contracts (`in` / `out (result)`) and runtime `assert`
- Capsular programming: `fn name[sockets](params) -> ret`, `fn(...) -> ret` types,
  `callee[sock1, sock2](args)`, `let`, `cast<T>(x)`, decorators (`@export`,
  `@import("lib")`; unknown decorators are rejected), capsular constraint
  validation and package layers (`layer ui: db, util;`)
- Omniscient debugger: `ccap omni file.ccap` records an execution timeline
  (line events, call frames, typed local values and value history, stdout/stderr)
  and opens a local browser viewer with forward and backward timeline stepping

## Build and run

```powershell
cmake -B build
cmake --build build --config Release
build/Release/ccap.exe run examples/064_ex1.ccap
```

```powershell
ccap build file.ccap
ccap run file.ccap
```

## Omniscient debugger

Record a program run and inspect its full history:

```powershell
ccap omni program.ccap
ccap omni -omni-out trace-dir program.ccap
ccap omni -omni-no-open -omni-out trace-dir program.ccap
ccap omni-view trace-dir
```

`ccap omni` compiles and runs the program with compiler instrumentation, writes a
self-contained viewer bundle (`index.html`, `style.css`, `model.js`, `app.js`,
`meta.js`, `events.js`) to `<program>.omni/` by default or `-omni-out dir`, and
opens the viewer in the browser. `-omni-no-open` (or `CCAP_OMNI_NO_OPEN=1`)
suppresses opening; `ccap omni-view dir` reopens a saved bundle.

The viewer lets you step forward and backward through line and output events,
inspect the call stack and each frame's locals/parameters, see typed values
(integers, enums, chars, bools, floats, pointers, arrays, structs), click a
variable to browse its full value history, and view stdout/stderr up to the
current timeline position. The program runs once; stepping backward reads
recorded history lists instead of re-executing it.

Post-hoc value editing is supported: at a line event, click `Edit` on an active
variable in the currently executing frame, enter a new value (number, char,
bool, enum name, float, pointer, or `hex:<bytes>`), and click `Stage override`.
The viewer generates a rerun command containing
`-omni-override site:occurrence:var=hex`. Run it from the same directory, then
use `Reload` in the viewer (or the newly opened tab) to explore the new
timeline; the override is applied before that line event executes, so later
output and control flow reflect the change. Overrides can be chained across
runs and are recorded in `meta.js`.

Scope in this version: run-mode `.ccap` (and literate `.md`) sources; locals and
parameters; single-threaded programs; common stdio output (`printf`, `fprintf`,
`puts`, `putchar`, `fputs`, `fputc`). See [doc/SPEC.md](doc/SPEC.md) for the
trace format and detailed limitations.

Tests: `python scripts/run_ported_tests.py` (compiler suite) and
`python scripts/run_omni_tests.py` (omni debugger bundle + viewer model checks;
requires Node).
