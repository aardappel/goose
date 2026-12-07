# Dispatch enums: functions declared in an enum

Status: phases 1 and 2 implemented; phases 3 to 5 proposed.

A dispatch enum keeps the behavior of each constant with the constant. Callers
ask the value what to do, `op.apply(x, y)`, and never branch on which
constant they hold. The model is [JEnum](https://github.com/dvadura/JEnum)
(`DEnum` for Python), itself after Java's enums with constant-specific
methods.

Goose already does most of this. Case functions (§8.2) are one overload per
variant, called with the enum. The call dispatches on the tag through a jump
table, and the checker requires a case for every variant. What it lacks is a
way to write the behavior *in the enum*, and a default that the variants
without their own case share. A catch-all overload does not work as a default
today. `fn invertible(o) -> bool { true }` beside
`fn invertible(o: Op.Modulo) -> bool { false }` takes every call with an
`Op`, `Op.Modulo` included: the untyped overload is an ordinary candidate for
the whole enum, so the call never dispatches.

## 1. JEnum and Goose

| JEnum (`DEnum`) | Goose |
|---|---|
| `class Operation(DEnum)` | `enum Operation { … }` |
| A constant, `NORTH = ()` | A variant, `North` |
| Inline subclass `class PLUS(Operation): def apply(self, …)` | A function in the variant's block: `Plus { fn apply(op, …) … }` (phase 1) |
| A method on the enum class, overridden per constant | A function at the enum's level: the default (phase 1) |
| `@Operation.override('PLUS')` after the class | A free case function `fn apply(op: Operation.Plus, …)` (today) |
| `raise NotImplementedError` as an abstract stub | No default: a call is a compile error until every variant has a case (today) |
| `op.apply(x, y)` | `op.apply(x, y)`, UFCS (today) |
| `for p in Planet`, `p.name` | `const for <N, V> in variants<Planet>` (today, at compile time) |
| Constructor arguments, `MERCURY = (3.303e+23, 2.4397e6)` | Per-variant constants (phase 3) |
| `body(ordinal=200)`, `from_ordinal`, `<` | Ordinals (phase 4) |
| Immutable singletons | Values are values; a payload-less variant is one byte |
| Final once constants exist | Closed world: no inheritance |

Goose's version checks more than JEnum's. A variant without a case is a
compile error at the call, where JEnum raises `NotImplementedError` when the
call runs.

## 2. Phase 1: functions in an enum

```goose
enum Operation {
    Plus   { fn apply(op, x: f64, y: f64) -> f64 { x + y } },
    Minus  { fn apply(op, x: f64, y: f64) -> f64 { x - y } },
    Modulo {
        fn apply(op, x: f64, y: f64) -> f64 { x % y }
        fn invertible(op) -> bool { false }
    },

    fn invertible(op) -> bool { true }   // the default: Plus and Minus
}

fn main() {
    for op in [Operation.Plus, Operation.Minus, Operation.Modulo] {
        print(op, " ", op.apply(7.0, 2.0), " ", op.invertible());
    }
}
```

### Syntax

* An enum's body holds function declarations among its variants. A variant
  is followed by a comma unless it is last, as today. A function takes no
  comma after it.
* A variant's block holds function declarations among its fields. A block
  with functions and no fields is no payload: `Plus { fn … }` is payload-less,
  as `Plus` is, and `Point {}` still has an empty payload.
* A function there is declared with `fn`, and optionally `recursive`,
  `inline`, `deprecated`, `checkfree` or `trusted`. It cannot be `extern`,
  `export`, `thread_fn` or `simd`.

### The receiver

The first parameter is the value the function is called on, as Python's
`self` and Goose's UFCS (`x.f(y)` is `f(x, y)`) have it. It is written
without a type, and every function in an enum has one.

* In a variant's block, the parser gives it that variant's type,
  `Operation.Modulo`. The function is an ordinary case function (§8.2),
  exactly as if declared outside with that type.
* At the enum's level, it stays untyped: the function is a **default case**.
  Like any untyped parameter it is generic, so each variant that uses the
  default gets a specialization in which the receiver has that variant's
  type. Inside a default, `op.other()` resolves statically for each
  variant.

### Defaults

A default case of a name is used, for a call dispatching on the enum, by every
variant that has no case of that name of its own: none in its block and none
declared outside. Each variant still needs exactly one case, its own or the
default. A variant's own case takes precedence over the default, even when
the own case converts an integer argument to a float and the default needs no
conversion. A default is a candidate for nothing else: not for the whole
enum, which goes to dispatch, and not for an unrelated type, even though its
receiver is untyped.

The free case function stays the way to add a case from outside the enum
(JEnum's `@override`), and it combines with a default in the enum.

### Restrictions (phase 1)

* A generic enum takes no functions yet: its variant types need the enum's
  type arguments, which a function in it would have to take as well.
* The receiver is written untyped. A case taking the payload by reference
  (`Shape.Rect&`, variable mode only) is still written as a free case
  function.

### Implementation

* `SFunction::memberof` is the enum whose body declares the function, and
  `SFunction::isdefault` marks an enum-level one. `SEnum::fns` and
  `SVariant::fns` keep the declarations in place for the dump.
* The parser (`ParseEnumDecl`) parses the functions with `ParseFnDecl`, types
  a variant function's receiver, and pushes the declarations to `topdecls`
  after the enum's, so every pass that walks `topdecls` sees them.
* `TryMatch` rejects a default whose receiver argument is not a variant of its
  enum. `TryDispatch` takes a variant's own case before a default.
* The dump prints the functions inside the enum, with the receiver untyped, so
  the dump reparses to the same program.
* The formatter adds no trailing comma after a function that ends a `{`
  list.

## 3. Phase 2: a missing case names the variant

Before phase 2, a dispatched call with no case for some variant failed as an
ordinary call: `no matching overload for call to apply`, and a candidate
list saying `cannot pass Op as Op.Plus`. Where some variant of the enum
has a case, the error says which variants have none, or more than one:

```
error: call to apply dispatches on Op, but variant Op.Minus has no case of
apply, and Op declares no default for it (§8.2)
```

* `TryDispatch` counts each variant's cases once, for both the dispatch and
  the message. Where no argument dispatches, it reports the first argument
  with an enum for which some variant has a case. The message lists the
  variants with no case and those with several. It adds that the enum
  declares no default case of the name when the overload set holds none.
* `ResolveCall` reports this message where it would otherwise report no
  matching overload. A builtin of the name, or an ordinary overload that
  converts an integer to a float, still takes the call first.

## 4. Phase 3: per-variant constants (sketch)

JEnum's constructor arguments give each constant fixed data. The value stays
one tag, and `p.mass` reads a constant table indexed by the tag:

```goose
enum Planet(mass: f64, radius: f64) {
    Mercury(3.303e+23, 2.4397e6),
    Earth(5.976e+24, 6.37814e6),

    fn surface_gravity(p) -> f64 { G * p.mass / (p.radius * p.radius) }
}
```

Today the same data is written as a function per field, a `match` or a case
per variant. Open questions: whether constant fields mix with payload fields,
and how a generic function names them (`fields<E>`?).

## 5. Phase 4: ordinals (sketch)

An ordinal is a per-variant integer constant (phase 3) with an implicit
default: its declaration index, or one past the previous ordinal, as JEnum
assigns them. It gives `p.ordinal`, ordering with `<`, and
`E.from_ordinal(n)`, which returns `E?`. The tag stays the declaration
index, so layouts, serialization and jump tables do not change.

## 6. Phase 5: editors

The tree-sitter grammar (`tree-sitter/grammar.js`) parses functions in enum
bodies and variant blocks, and its generated parser is rebuilt. The VS Code
grammar highlights `fn` wherever it appears and needs nothing. The language
server lists an enum's functions as top-level symbols after the enum; its
outline could nest them under the enum and its variants.

## Plan

Phase 1:

- [x] Map JEnum onto Goose; confirm the gaps with probes (this document)
- [x] `ast.h`: `SFunction::memberof`, `isdefault`; `SEnum::fns`, `SVariant::fns`
- [x] `parser.h`: functions in an enum body and in variant blocks; receiver
      typing; restrictions
- [x] `typecheck_calls.h`: a default is a candidate only for its enum's
      variants; dispatch prefers a variant's own case
- [x] `dump.h`: print the functions inside the enum, receiver untyped
- [x] `format.h`: no trailing comma after a function ending a `{` list
- [x] Tests: `test/typing/enum_functions.goose` (run),
      `test/syntax/enum_functions_dump.goose` (dump round trip),
      `test/errors/enum_function_*.goose`, `test/errors_tc/enum_default_not_variant.goose`,
      `test/errors_tc/enum_function_missing_case.goose`, a golden case in
      `test/format.py`
- [x] Docs: spec §3.5, §7.1, §8.3 (new) and Appendix D; reference §9 and
      glossary; tutorial §9
- [x] Full test run: `python3 test/run_tests.py`, all tests passed

Phase 2:

- [x] `typecheck_calls.h`: one count of a variant's cases (TryDispatch);
      the message where no argument dispatches; `ResolveCall` reports it
- [x] Tests: update `test/errors_tc/enum_function_missing_case.goose`; add
      `test/errors_tc/dispatch_missing_cases.goose` (several variants, cases
      declared outside any enum) and `test/errors_tc/dispatch_duplicate_case.goose`
- [x] Full test run, existing `no matching overload` fixtures included: all
      tests passed

Later phases: 3 (per-variant constants), 4 (ordinals), 5 (tree-sitter).
