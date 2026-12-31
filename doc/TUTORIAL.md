# Learn Ĉ (c cap) in Y Minutes

Ĉ ("c cap") is an experimental extension to C that aims at supporting strong encapsulation in C along with refinement types, contracts, move-linearity, and `defer`. This encapsulation model is called **capsular programming**. It is implemented as a TinyCC fork that compiles **`.ccap`** dialect files (`.c` stays C); dialect files have no preprocessor.

Every example below is a complete program; copy it and run `ccap run file.ccap`.

See [SPEC.md](SPEC.md) for the language spec.

---

## Table of Contents

1. [Lexical syntax & comments](#1-lexical-syntax--comments)
2. [Modules and imports](#2-modules-and-imports)
3. [Types](#3-types)
4. [Casts](#4-casts)
5. [Arrays and slices](#5-arrays-and-slices)
6. [Assert and enum switch](#6-assert-and-enum-switch)
7. [Raw strings and heredocs](#7-raw-strings-and-heredocs)
8. [`asmalias`, `export`, `=>`](#8-asmalias-export-)
9. [Undeclared dynamic symbols](#9-undeclared-dynamic-symbols)
10. [Methods, `class`, and colon calls](#10-methods-class-and-colon-calls)
11. [`defer`](#11-defer)
12. [Nullable types](#12-nullable-types)
13. [Nested functions](#13-nested-functions)
14. [Linear `move`](#14-linear-move)
15. [Lambdas](#15-lambdas)
16. [Refined types](#16-refined-types)
17. [Conditionals](#17-conditionals)
18. [Contracts and invariants](#18-contracts-and-invariants)
19. [Capsular programming](#19-capsular-programming)
20. [Showcase](#20-showcase)
21. [CLI](#21-cli)
22. [Omniscient debugger](#22-omniscient-debugger)
23. [LLVM IR target](#23-llvm-ir-target)

---

## 1. Lexical syntax & comments

`//`, `/* */`, and nested `/+ +/` comments.

```ccap
import core.stdc.stdio;

int main() {
    // Single-line comment
    /*
       C-style block comment.
    */
    /+
       Nested block comment.
       /+ inner +/
    +/
    printf("ok\n");
    return 0;
}
```

---

## 2. Modules and imports

No `#` preprocessor in `.ccap` files. `import pkg.name;` loads `import/pkg/name.ccap` once (also searched relative to the importing file). `module a.b.c;` sets the package to `a` for layer checks.

```ccap
module my.custom.app;

import core.stdc.stdio;
import core.stdc.string;
import core.stdc.math;

int main() {
    printf("hello\n");
    return 0;
}
```

---

## 3. Types

- Arrays: `T[N] name;` (not `T name[N];`).
- `pointer` is `void*`. `string` is `const char*`. `null` is the null pointer.
- `auto x = e` infers the type from the initializer.
- Kebab-case: `a-b` is `a_b`; `-foo` is `_foo`. Subtraction still needs spaces: `a - b`.

```ccap
import core.stdc.stdio;

int main() {
    bool ok = true;
    bool no = false;
    string s = "hello";
    int n = 7;
    auto m = n;
    pointer z = null;
    int[5] arr;
    arr[0] = 10;
    int a-b = 10;
    int -foo = 20;
    printf("bool=%d %d\n", ok, no);
    printf("string=%s auto=%d isnull=%d kebab=%d\n", s, m, z == null, a-b + -foo);
    return 0;
}
```

Trailing `;` after `struct` / `class` / `enum` is optional.

```ccap
import core.stdc.stdio;

struct Point {
    int x;
    int y;
}

int main() {
    Point p;
    p.x = 1;
    p.y = 2;
    printf("%d %d\n", p.x, p.y);
    return 0;
}
```

---

## 4. Casts

Use `cast(T) expr`. C-style `(T) expr` is an error. The generic form `cast<T>(expr)` is also accepted. Compound literals: `cast(struct Point){10, 20}`.

```ccap
import core.stdc.stdio;

struct Point {
    int x;
    int y;
};

int main() {
    bool active = true;
    int rounded = cast(int)3.14159;
    struct Point p = cast(struct Point){10, 20};
    printf("active=%d rounded=%d x=%d y=%d\n", active, rounded, p.x, p.y);
    return 0;
}
```

---

## 5. Arrays and slices

A slice `T[]` is `{ length, ptr }`. Slice with `arr[start..end]`. Bounds checks are on by default.

`shared T*` is a mutable borrow; `T*` is read-only. Two `shared` pointers to the same local warn.

```ccap
import core.stdc.stdio;

int main() {
    int[5] arr;
    int i;
    for (i = 0; i < 5; i++) {
        arr[i] = i * 10;
    }
    int[] slice = arr[0..3];
    printf("slice.length = %d\n", slice.length);
    printf("slice[0] = %d\n", slice[0]);

    int val = 42;
    int* p1 = &val;
    int* p2 = &val;
    printf("p1: %d, p2: %d\n", *p1, *p2);
    return 0;
}
```

---

## 6. Assert and enum switch

`assert(cond)` and `assert(cond, "msg")`. Switch on an enum without every `case` (and without `default`) warns.

```ccap
import core.stdc.stdio;

enum Color {
    Red,
    Green,
    Blue
}

int square(int x) => x * x;

void test_enum_exhaustiveness(enum Color c) {
    switch(c) {
        case Red:
            printf("Red\n");
            break;
        case Green:
            printf("Green\n");
            break;
        // Blue missing: exhaustiveness warning
    }
}

int main() {
    assert(1 == 1);
    printf("Square of 5: %d\n", square(5));
    test_enum_exhaustiveness(Red);
    return 0;
}
```

---

## 7. Raw strings and heredocs

`r"..."` keeps backslashes. `q{...}`, `q"..."`, `q|...|` are heredocs.

```ccap
import core.stdc.stdio;

int main() {
    string path = r"path\to\file";
    string doc = q{
        Line 1
        Line 2
    };
    printf("path=%s\n", path);
    printf("doc=%s\n", doc);
    return 0;
}
```

---

## 8. `asmalias`, `export`, `=>`

```ccap
import core.stdc.stdio;

int add(int a, int b) {
    return a + b;
}

asmalias sum = add;

int square(int x) => x * x;

export void process_data() {
    printf("exported\n");
}

int main() {
    printf("sum=%d square=%d\n", sum(10, 20), square(5));
    process_data();
    return 0;
}
```

---

## 9. Undeclared dynamic symbols

On Windows, undeclared calls resolve from system DLLs. Default return type is `int`; use `cast(T)` to coerce.

```ccap
import core.stdc.stdio;

int main() {
    uint t = GetTickCount();
    printf(cast(const char*)"tick non-zero: %d\n", t > 0);
    return 0;
}
```

---

## 10. Methods, `class`, and colon calls

Methods mangle to `Struct_name(Struct *this, ...)`. Inside the body use `this->field`.

- `obj.method(args)` / `ptr->method(args)` inject `this`.
- `obj:method(args)` does the same for mangled methods.
- Function-pointer fields: `s:push(10)` is `s.push(&s, 10)` when the first parameter is a pointer.
- `class` is `struct`. Out-of-line: `Ret Class::name(Args) { ... }`.
- Operators: `operator_plus` and `` a `+ b ``.

```ccap
import core.stdc.stdio;

class Point {
    int x;
    int y;
    int sum();
    void move_by(int dx, int dy);
};

int Point::sum() {
    return this->x + this->y;
}

void Point::move_by(int dx, int dy) {
    this->x += dx;
    this->y += dy;
}

int main() {
    Point p;
    p.x = 1;
    p.y = 2;
    printf("sum=%d\n", p:sum());
    p:move_by(3, 4);
    printf("xy=%d %d\n", p.x, p.y);
    return 0;
}
```

Inline methods and colon UFCS on `fnptr` fields:

```ccap
import core.stdc.stdio;

struct Rectangle {
    int width;
    int height;
    int area() {
        return this->width * this->height;
    }
    void scale(int factor) {
        this->width *= factor;
        this->height *= factor;
    }
};

int main() {
    Rectangle r;
    r.width = 4;
    r.height = 5;
    r:scale(2);
    printf("Area: %d\n", r:area());
    return 0;
}
```

```ccap
import core.stdc.stdio;

struct Stack {
    int[8] data;
    int count;
    void fnptr(struct Stack *, int) push;
    int fnptr(struct Stack *) pop;
};

void stack_push(struct Stack *s, int v) {
    s->data[s->count] = v;
    s->count = s->count + 1;
}

int stack_pop(struct Stack *s) {
    s->count = s->count - 1;
    return s->data[s->count];
}

void stack_init(struct Stack *s) {
    s->count = 0;
    s->push = &stack_push;
    s->pop = &stack_pop;
}

int main() {
    struct Stack s;
    stack_init(&s);
    s:push(10);
    s:push(20);
    printf("pop=%d\n", s:pop());
    printf("pop=%d\n", s:pop());
    return 0;
}
```

~~~~ccap
import core.stdc.stdio;

struct Vector {
    int x;
    int y;
    Vector operator_plus(Vector other) {
        Vector res;
        res.x = this->x + other.x;
        res.y = this->y + other.y;
        return res;
    }
};

int main() {
    Vector v1;
    v1.x = 1;
    v1.y = 2;
    Vector v2;
    v2.x = 10;
    v2.y = 20;
    Vector v3 = v1 `+ v2;
    printf("v3=%d %d\n", v3.x, v3.y);
    return 0;
}
~~~~

---

## 11. `defer`

Runs at the end of the enclosing block (including `return` / `break`).

```ccap
import core.stdc.stdio;

int main() {
    defer printf("defer 1 (outermost)\n");
    {
        defer printf("defer 2 (inner block)\n");
        printf("body inside inner block\n");
    }
    printf("body of outermost\n");
    return 0;
}
```

---

## 12. Nullable types

`T?`, compare with `null`, unwrap with `.value` or postfix `!`.

```ccap
import core.stdc.stdio;

int main() {
    int? x = null;
    int? y = 42;
    if (x == null) {
        printf("x is null\n");
    }
    if (y != null) {
        printf("y is not null: %d\n", y.value);
    }
    y = 50;
    printf("unwrap y: %d\n", y!);
    return 0;
}
```

---

## 13. Nested functions

Locals declared **before** the nested function are captured. Recursion works.

```ccap
import core.stdc.stdio;

int sum_to(int n) {
    int acc = 0;
    void add(int k) {
        if (k > 0) {
            acc = acc + k;
            add(k - 1);
        }
    }
    add(n);
    return acc;
}

int main() {
    printf("%d\n", sum_to(5));
    return 0;
}
```

---

## 14. Linear `move`

`move T*` is unique ownership. Unary `move` transfers and zeros the source. No automatic free.

Move-linearity warnings report use of a moved value and moving a value twice; reassigning the pointer clears the mark.

```ccap
import core.stdc.stdio;
import core.stdc.stdlib;

int main() {
    move int* p = cast(move int*)malloc(sizeof(int));
    *p = 42;
    move int* q = move p;
    printf("q=%d\n", *q);
    free(q);
    return 0;
}
```

---

## 15. Lambdas

Parameters must be typed. Capture follows nested-function rules.

```ccap
import core.stdc.stdio;

int main() {
    auto f = lambda (int x) => x * 2;
    auto g = lambda (int x, int y) => x + y;
    assert(f(2) == 4);
    assert(g(2, 3) == 5);
    int outer = 10;
    auto k = lambda (int y) => outer + y;
    assert(k(5) == 15);
    printf("lambda tests passed\n");
    return 0;
}
```

---

## 16. Refined types

Predicates are checked at runtime; ABI is the base type. `-no-refine-check` disables runtime refinement and struct-invariant checks.

```ccap
import core.stdc.stdio;

refined int Pos where (this > 0);

int main() {
    Pos p = 3;
    printf("pos=%d\n", cast(int)p);
    p = 9;
    printf("pos2=%d\n", cast(int)p);
    return 0;
}
```

---

## 17. Conditionals

`version (Name)` tests a version identifier; define one with `ccap -version=Name` or in source with `version = Name;`. `all` is always true and `none` always false. Built-in ids include `ccap`, `c_cap`, `BetterC`, and the target platform/architecture (`Windows`, `X86_64`, ...).

`static if (expr)` folds a compile-time constant expression. Both support `else`, `else static if`, and `else version` chains, statements or declarations, and struct members.

```ccap
import core.stdc.stdio;

version = demo_feature;

version (demo_feature) {
    const int FEATURE = 1;
} else {
    const int FEATURE = 0;
}

static if (sizeof(int) == 4) {
    const int INT4 = 1;
} else {
    const int INT4 = 0;
}

int main() {
    version (ccap) {
        printf("ccap on\n");
    }
    printf("FEATURE=%d INT4=%d\n", FEATURE, INT4);
    return 0;
}
```

---

## 18. Contracts and invariants

Function contracts attach `in` and `out (result)` blocks before the body; their assertions run on entry and exit. `out (result)` names the return value. `return` is not allowed inside a contract, and contracts are not supported on `inline` functions.

A struct `invariant (pred)` is checked on field stores, assignment, parameter passing, and returns. `-no-refine-check` disables runtime checks for refined types and struct invariants.

```ccap
import core.stdc.stdio;

struct Range {
    int lo;
    int hi;
    invariant (this.lo <= this.hi);
};

int add10(int x)
in {
    assert(x > 0, "x must be positive");
}
out (result) {
    assert(result >= 10);
}
{
    return x + 10;
}

int main() {
    Range r = { 1, 4 };
    printf("range=%d..%d add=%d\n", r.lo, r.hi, add10(5));
    return 0;
}
```

---

## 19. Capsular programming

- `fn name[sockets](params) -> ret { ... }` declares a function with an optional socket block; `;` is a prototype and `=> expr;` a shorthand body. An omitted return type is `void`. `static`, `inline`, and `extern` modifiers are accepted.
- Sockets are named `fn`-pointer parameters: `fn compute[log: fn(int), op: fn(int) -> int](int x) -> int`. Pass them at the call site with `compute[my_log, dbl](5)`.
- A function with no socket block is a **leaf** and is callable by name anywhere. A capsule (function with sockets) is callable by name only from the same layer, from a layer that lists its layer as a dependency (`layer ui: db, util;`), or through a socket / function-pointer parameter. Otherwise the compiler reports a `Capsule Violation`. Packages come from `module a.b.c;` (package `a`); layers are compared within a package.
- `let name: T = init;` / `let name = init;` declares a local variable (`for` initialisers too), and `cast<T>(x)` is a generic cast.
- Decorators: `@export` (no arguments) and `@import("lib")` (inlines `lib/lib.ccap`). Unknown decorators are rejected.

```ccap
module tutorial.capsular;
layer app;

import core.stdc.stdio;

fn my_log(int v) { printf("log %d\n", v); }
fn dbl(int v) -> int => v * 2;

fn compute[log: fn(int), op: fn(int) -> int](int x) -> int {
    log(x);
    return op(x);
}

@export
fn main() -> int {
    let n: int = compute[my_log, dbl](5);
    let ratio: int = cast<int>(2.9);
    printf("n=%d ratio=%d\n", n, ratio);
    return 0;
}
```

---

## 20. Showcase

Save as `tutorial.ccap` and run `ccap run tutorial.ccap`.

```ccap
module tutorial_showcase;

import core.stdc.stdio;
import core.stdc.math;

struct Point {
    int x;
    int y;
    int sum() {
        return this->x + this->y;
    }
};

int add(int a, int b) => a + b;
asmalias total = add;

int main() {
    Point p;
    p.x = 10;
    p.y = 20;
    printf("sum=%d\n", p:sum());
    printf("add=%d\n", total(25, 75));

    int[5] scores;
    int i;
    for (i = 0; i < 5; i++) {
        scores[i] = (i + 1) * 10;
    }
    int[] sl = scores[0..3];
    printf("slice.length=%d first=%d\n", sl.length, sl[0]);

    string raw = r"path\to\file";
    printf("raw=%s\n", raw);

    int? n = null;
    if (n == null) {
        printf("n is null\n");
    }
    n = 42;
    printf("n=%d\n", n.value);

    {
        defer printf("defer at block end\n");
        printf("inside block\n");
    }

    uint ticks = GetTickCount();
    printf(cast(const char*)"ticks_ok=%d\n", ticks > 0);

    int my-var = 50;
    printf("kebab=%d\n", my-var);
    return 0;
}
```

---

## 21. CLI

```powershell
cmake -B build
cmake --build build --config Release
build/Release/ccap.exe run tutorial.ccap
build/Release/ccap.exe build tutorial.ccap
```

```powershell
ccap -trace run app.ccap
ccap -check-leaks run app.ccap
ccap -json-errors build app.ccap
ccap -version=demo_feature run app.ccap
ccap -no-refine-check run app.ccap
ccap test
```

---

## 22. Omniscient debugger

`ccap omni` runs a program once while recording its execution history, then
opens a local timeline viewer:

```powershell
ccap omni tutorial.ccap
ccap omni -omni-out tutorial.omni tutorial.ccap
ccap omni -omni-no-open -omni-out tutorial.omni tutorial.ccap
ccap omni-view tutorial.omni
```

By default the bundle is written next to the current directory as
`tutorial.omni/`; `-omni-out dir` chooses another directory and `-omni-no-open`
(or setting `CCAP_OMNI_NO_OPEN=1`) records without launching a browser. The
directory contains `index.html`, `style.css`, `model.js`, `app.js`, `meta.js`
and `events.js`; it can be opened directly from disk.

What you can do in the viewer:

- **Step through code line by line and output events** with the toolbar,
  timeline slider, or keyboard (`Left`/`Right` = previous/next step,
  `[`/`]` = previous/next line, `Home`/`End` = first/last).
- **Step backward into history**: the entire run is recorded as event and value
  history lists, so moving backward just reads earlier recorded state. Nothing
  is re-executed.
- **Inspect state**: the call stack lists active frames; click a frame to see a
  caller's locals while a callee is running. Locals and parameters show typed
  values (integers, enums, chars, bools, floats, pointers, arrays, structs).
- **Browse value history**: click a variable to see every recorded value, then
  click an entry (or `Prev change` / `Next change`) to jump to that moment.
- **Read console output in time**: the console shows stdout and stderr produced
  up to the current step, with `All` / `stdout` / `stderr` filters. In the trace
  list, output events sit between the line events that produced them.
- **Click source lines** that executed to jump to their last execution; executed
  lines are shaded and the current line is highlighted.
- **Change a value and rerun** (post-hoc): pause on a line event, click `Edit`
  on an active variable in the current frame, enter a new value, and click
  `Stage override`. The viewer encodes the value and shows a rerun command
  containing `-omni-override site:occurrence:var=hex`. Run that command from
  the same directory, then click `Reload` (or use the newly opened viewer tab).
  The program is re-run with the value changed before that line event executes,
  so later output and control flow reflect your edit. You can stage several
  edits before rerunning; applied overrides are recorded in `meta.js` and shown
  in the viewer so you can chain further edits. Editing is available for the
  currently executing frame's locals/parameters at line events; use
  `hex:<bytes>` for arrays/structs whose full bytes were captured. If an edit
  changes control flow, later line-event occurrence numbers in the new timeline
  are computed fresh from the new run.

Example: for a loop that prints three lines, the trace timeline contains the
declaration line, each loop-condition/body iteration, the call/return lines and
the three `stdout` events. Select the last `stdout` event and press `Left` to
watch variables and the console rewind to the previous iteration.

Current scope: run-mode `.ccap` and literate `.md` sources, locals/parameters,
single-threaded programs, and common stdio output calls (`printf`, `fprintf`,
`puts`, `putchar`, `fputs`, `fputc`). Value editing is post-hoc via rerun
(`-omni-override`), not live memory mutation. Globals, heap field watches, raw
OS writes, and standalone compiled executables are not recorded in this version.

---

## 23. LLVM IR target

`ccap-llvm` is a separate target built from the same frontend. It emits textual
LLVM IR (`.ll`) instead of native machine code:

```powershell
cmake --build build --target ccap-llvm
build/ccap-llvm.exe -o hello.ll hello.ccap
llvm-as hello.ll -o hello.bc
llc -filetype=obj hello.ll -o hello.obj
clang hello.obj -o hello.exe -lmsvcrt-os
.\hello.exe
```

On Linux/macOS omit `-lmsvcrt-os`. With MSYS2 UCRT on Windows it resolves TCC
helper stdio imports (`__iob_func`). Without `-o`, `ccap-llvm hello.ccap`
writes `hello.ll`.

The LLVM target keeps the `.ccap` dialect semantics: contracts, `defer`,
`assert`, refined types, structs/unions/bitfields, slices, nested functions,
methods/classes, `let`, capsules, and decorators/sockets lower through the same
frontend into core operations, then `targets/llvm/llvm-gen.c` emits LLVM IR for
functions, virtual registers, frame locals, globals/strings, control flow,
calls, and struct copies. The backend also supports:

- Windows x64 C ABI interop with clang-compiled C: small structs (size 1/2/4/8)
  passed/returned as integers, large structs by pointer / hidden sret pointer,
  exported globals, static visibility, callbacks, and shared memory.
- variadic function definitions (`__builtin_va_start` with TCC's Windows x64
  `va_list` (`char *`) and `__builtin_va_arg`); non-PE variadic definitions
  remain an explicit error.
- `__atomic_*` builtins (`store`, `load`, `exchange`, `compare_exchange`,
  `fetch_*`, `*_fetch` for sizes 1/2/4/8) lowered inline to LLVM atomic
  instructions with `seq_cst` ordering.
- `__thread` / `thread_local` globals using LLVM `thread_local` and
  `llvm.threadlocal.address.p0`.
- `-g` LLVM DI metadata: compile unit, file, per-function subprogram, and
  source line locations on instructions (no variable/type DI yet).

A ccap-llvm object can link directly with C compiled by clang. For example,
compile `lib.c` with `clang -c lib.c -o lib.obj`, compile `app.ccap` with
`ccap-llvm -o app.ll app.ccap` + `llc -filetype=obj app.ll -o app.obj`, then link
`clang app.obj lib.obj -o app.exe -lmsvcrt-os`.

Current limitations are explicit compiler errors: `run`/`omni`, inline asm,
non-PE `long double`, and non-PE variadic definitions. VLAs remain rejected by
the dialect parser. Native `ccap run` also does not support TLS, but compiled
native executables and `ccap-llvm` do. Tests:

```powershell
python scripts/run_llvm_tests.py
```

The runner validates every fixture with `llvm-as`, builds an executable with
`llc` + `clang`, and compares stdout/exit status with native `ccap run` (or a
fixture `.expect` file). It also builds C/ccap mixed-link interop fixtures in
`test-llvm/interop/` with clang and verifies `-g` debug metadata.
