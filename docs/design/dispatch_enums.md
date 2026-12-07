# Dispatch enums: functions declared in an enum

Status: phases 1 to 3 implemented; phases 4 and 5 proposed.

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

## 4. Phase 3: per-variant constants

JEnum's constructor arguments give each constant fixed data:
`MERCURY = (3.303e+23, 2.4397e6)` with `__init__(self, mass, radius)`. Java
does the same with `MERCURY(3.303e+23, 2.4397e6)` and a constructor. In
Goose, the enum declares its **constants** once, after its name, and each
variant gives their values:

```goose
let G = 6.67300e-11;

enum Planet(mass: f64, radius: f64, rings: bool = false) {
    Mercury(3.303e+23, 2.4397e6),
    Venus(4.869e+24, 6.0518e6),
    Earth(5.976e+24, 6.37814e6) { fn life(p) -> bool { true } },
    Saturn(5.688e+26, 6.0268e7, true),

    fn surface_gravity(p) -> f64 { G * p.mass / (p.radius * p.radius) }
    fn life(p) -> bool { false }
}

enum Coin(label: u8[:], cents: i64) {
    Penny("penny", 1),
    Nickel("nickel", 5),
    Dime("dime", 10),
    Quarter("quarter", 25),
}

fn main() {
    for p in [Planet.Mercury, Planet.Venus, Planet.Earth, Planet.Saturn] {
        print(p, " ", p.surface_gravity(), " ", p.rings, " ", p.life());
    }
    let c = Coin.Dime;
    print(c.label, " ", 75 / c.cents);
}
```

A value stays its tag: a `Planet` is one byte, as it is without constants.
`p.mass` reads a constant table that the program holds once, indexed by the
tag. Today the same data needs a function or a `match` per field, or a case
per variant and field.

### Syntax

* `enum Name(constants) { … }`: the constants are a field list in
  parentheses, `name: T`, each with an optional default `= value`. The list
  may be empty, `()`, which declares nothing.
* A variant gives the values in parentheses after its name, `Earth(a, b)`,
  positionally, in the order the enum declares them. Values may be left off
  only from the end, and only where the constants left off have defaults. A
  variant with no parentheses takes every default.
* The values come before a payload or functions block:
  `Earth(5.976e+24, 6.37814e6) { fn life(p) -> bool { true } }` or
  `Label("label") { text: u8[varint] }`.

### Types and values

* A constant's type is an integer type, a float type, `bool`, or `u8[:]`, a
  string. Other types are an error at the declaration in v1.
* A value, and a default, is a constant: an integer or float constant
  expression (literals, named constants, and arithmetic of them, as
  `Val::ck` marks them), `true` or `false`, or a string literal. It is
  checked against the constant's type as an initializer is, with
  conversions of constants (§3.1, §6.3). Anything that runs at runtime, such
  as a call or a `var` global, is an error.
* The values are checked once per enum, after the globals' initializers,
  so that they may name constant globals, and whether or not anything reads
  them: an unused enum's errors are reported too.

### Reads

* `x.name` reads constant `name` when `x` is the enum, in either mode, a
  variant type such as `Planet.Earth`, or a reference to either. A variant
  type reads its own value. The enum reads its tag and indexes the table.
* The read is a value, not storage: it cannot be assigned, referenced with
  `&` or `.=`, or bound by reference. `p.mass = 1.0` is an error naming the
  constant.
* A constant's name differs from every payload field's name in every
  variant, so `x.name` means one thing whatever the variant.
* Equality, `match`, `print`, case dispatch and layout are as before: the
  value is its tag. `print(Planet.Earth)` still prints `Planet.Earth`.

### Restrictions (v1)

* A generic enum declares no constants, as it declares no functions.
* No `const for` source lists the constants yet. A later `constants<E>` could
  list them, as `fields<T>` lists fields.
* Values are positional only, with no `name: value`.

### Implementation

As built; the plan's guesses that changed are noted.

* `ast.h`: `SEnum::constants` (a `vector<Field>`, with `hasconstants` for
  an empty list), `SVariant::constvals` (the values as written) and
  `SVariant::constvalues` (every constant's, folded: a `ConstValue`),
  `EnumInst::ctypes` (the constants' resolved types), and a `Dot::constant`
  index (-1 for none), which `Dot::IsField()` excludes, so every pass that
  asks whether a `Dot` is storage treats a constant as a computed value, as
  it does `.len`. `Dot::Cp1` (optimize.h) copies it.
* `parser.h`: `ParseEnumConstants` parses the parenthesized list with
  `ParseFieldList`, which now takes its closing token, after the generics;
  `ParseConstantValues` parses a variant's values before its block and
  checks their count against the defaults. Both parentheses get the
  `R_LIST` role, so the formatter aligns and commas them as any list. A
  payload field with a constant's name is an error where the variant's
  block ends.
* Typecheck:
  * `GetEnumInst` resolves the constants' types with the field types and
    rejects any but the four kinds. It runs up front for every non-generic
    enum, so a bad type is an error at the declaration.
  * `CheckEnumConstants`, from `CheckRoots` after the globals: each
    variant's values, a default cloned for each variant that takes it,
    checked with `CheckValue` at the constant's type (a string at
    `const u8[:]`) and required to be constant: `Val::ck` for numbers (an
    integer converts to a float constant), a `BoolLit`, a `StrLit`.
  * `Dot::Check`: after the built-in properties, `EnumConstant` finds the
    name among the constants of a `TY_ENUM` or `TY_VARIANT` object (a
    reference is already followed), sets `Dot::constant` and `einst`, and
    returns a `Val` with no storage. A string is static data, as a string
    literal is (`StrLit::Check`).
  * `ResolveMemberLValue`: a constant's name is an error, so assignment,
    `&` and binding by reference all report it. A call passing the read to
    an `i64&` parameter finds no overload, as for `.len`.
* Codegen:
  * `ConstTable`: one `static const` C array per constant read, emitted to
    the data section where it is first read and named for the enum and
    constant, `gs_Planet_g_mass_g[4] = { 3.303e+23, … }`. A string's
    entries are slices of the literal bytes `StrRaw` emits; an integer's
    are cast to the constant's C type.
  * `Dot::CgX`: the object's tag indexes the table. `GenTag`, extracted
    from `MatchExpr::CgAny`, reads it as a `match` does: `.tag` of a
    fixed-mode value, the leading bytes of a variable-mode or resizable
    one, through a reference too. A variant type indexes with its own
    index, a C constant, after the object is evaluated for its effects.
* Dump: `enum Planet(mass: f64, …) {` and `Earth(5.976e+24, 6.37814e6)`.
  The `const for` binder and the LSP walk the new expressions; the LSP
  shows a constant's type and documentation on hover and highlights it as
  a read-only property.
* Docs: spec §8.4 and Appendix D; reference §9 (a section and a glossary
  entry); tutorial §9.

### Decisions

1. The syntax: constants in parentheses after the enum's name, and values in
   parentheses after each variant's name, as Java and JEnum write them.
2. Defaults are in v1.
3. Constants whose type is an enum, such as `opposite: Dir`, are left out of
   v1.

### Open issue: externalized values

An enum value is its tag, the variant's index in the declaration. A value
written out (a raw image from `to_bytes`, a file, a message) and read back
by a program whose enum has changed is mapped by index, not by name.
Inserting, removing or reordering variants then reads an old value as a
different variant, silently. `from_bytes` range-checks the tag, and nothing
else: the image carries no type identity (`design/serialization.md`). A
variant with a payload is worse off, since the payload stored with it is
read with the layout of whichever variant the tag now names.

Per-variant constants add no stored data: they follow the tag that is read.
A corrected constant (a new `mass` for Earth) is seen by old values, which
is right, but a reordered enum gives an old value another variant's
constants and cases.

To track, in phase 4 or later:

* An explicit ordinal (phase 4) as the external key, which reordering and
  inserting variants do not change, with `E.from_ordinal(n) -> E?`.
* A mapping by name, as JEnum and Python's `Enum` pickle by name:
  `E.from_name(s) -> E?`. Today a variant's name string is not a
  persistence identifier (spec §8, `variants<E>`).
* For raw images, a layout fingerprint of an enum (its variant names, order
  and payload types) that a program can store with an image and compare
  when it loads one.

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

Phase 3:

- [x] Settle the questions in section 4 (Decisions)
- [x] `ast.h`: `SEnum::constants`, `SVariant::constvals`, `Dot::constant`;
      `Dot::Cp1` copies it
- [x] `parser.h`: the constants list after the enum's name; a variant's
      values before its block; errors for a generic enum
- [x] Checks at declaration: constant types, names that clash with payload
      fields
- [x] `typecheck`: `CheckEnumConstants` (count, defaults, types, constness);
      the read in `Dot::Check`; the write error in `ResolveMemberLValue`
- [x] `codegen`: the static tables; the read in `Dot::CgX` for a fixed,
      variable-mode or variant-typed object, and through a reference
- [x] `dump.h`: constants and values round trip
- [x] Tests: a run fixture (Planet, Coin, a variable-mode enum with
      constants and payloads, reads through references, in a default and in
      a variant's case); parse and typecheck errors (count, missing value
      without a default, a non-constant value, an unsupported type, a name
      clash, a write, a generic enum); a dump round trip; a format golden
      case
- [x] Docs: spec §8.4 and Appendix D; reference §9; tutorial §9
- [x] LSP: hover and semantic tokens for a constant
- [x] Full test run

Later phases: 4 (ordinals), 5 (tree-sitter).
