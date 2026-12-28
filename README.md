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

Tests: `python scripts/run_ported_tests.py`
