# Dispatch enums: functions declared in an enum

Status: phases 1 to 6 implemented.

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
| `for p in Planet`, `Planet.values()` | `for p in values<Planet>()` (phase 6); `const for <N, V> in variants<Planet>` lists the types at compile time (today) |
| `p.name`, `Planet.value_of(name)` | `name_of(p)`, `from_name<Planet>(s)` (phase 4) |
| Constructor arguments, `MERCURY = (3.303e+23, 2.4397e6)` | Per-variant constants (phase 3) |
| `body(ordinal=200)`, `from_ordinal` | Ordinals, `from_ordinal<E>(n)` (phase 4) |
| `a < b` by ordinal | `a < b` by ordinal, or declaration order without ordinals (phase 6) |
| Pickled by name | A fingerprint of the stored layout, ordinals included (phase 4) |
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

Phase 4 addresses this with names, ordinals and a fingerprint of the
stored layout that covers the ordinals too.

## 5. Phase 4: names, ordinals and a fingerprint

Values written out by one build of a program and read by another must be
read as the variants they were, or the difference must be detected (the
open issue of section 4). Phase 4 gives a program three tools:

* **Names**: `name_of(x)` is a variant's name, and `from_name<E>(s)` finds
  the variant with that name, as JEnum's `p.name` and `value_of` do and as
  Python pickles an `Enum`.
* **Ordinals**: an enum may declare a per-variant `ordinal`, an external
  number that reordering or inserting variants does not change, with
  `from_ordinal<E>(n)`.
* **A fingerprint**: `fingerprint<T>()` is a compile-time `u64` over
  everything that data of type `T` depends on: its layout, its field and
  variant names, the order of its variants and their ordinals. Ordinals
  are not stored in an image, but data written by ordinal depends on them,
  so renumbering one changes the fingerprint.

```goose
enum Status(ordinal: u16) {
    Ok(200),
    Created(201),
    NotFound(404),
    Gone,                // 405: one past the previous ordinal

    fn is_error(s) -> bool { s.ordinal >= 400 }
}

let STATUS_FP = fingerprint<Status>();   // a constant

fn main() {
    let s, ok = from_name<Status>("NotFound");
    print(ok, " ", name_of(s), " ", s.ordinal, " ", s.is_error());   // true NotFound 404 true
    let t, found = from_ordinal<Status>(405);
    print(found, " ", t);                                             // true Status.Gone
    let u, known = from_name<Status>("Teapot");
    print(known);                                                     // false
}
```

### How a program uses them

A program writes the fingerprint of what it stores with the data, and
compares it when it reads the data back:

* **The same fingerprint**: the data was written with the same layout,
  names, order and ordinals. A raw image (`to_bytes`) can be read as it is.
* **A different fingerprint**: another build wrote the data. A raw image
  cannot be trusted to mean the same, and the program rejects it or
  migrates it. Data the program wrote by name or ordinal can still be read:
  `from_name` and `from_ordinal` find each variant that still exists and
  return `false` for one that is gone.

The fingerprint detects a change; it does not protect against tampering.
`from_bytes` still verifies an untrusted image (`design/serialization.md`).

### Names

* `name_of(x) -> const u8[:]`: the variant's name as declared, without the
  enum's, so `"NotFound"` where `print` writes `Status.NotFound`. `x` is an
  enum value in either mode, a variant type, or a reference to either. The
  string is static data.
* `from_name<E>(s: u8[:]) -> E, bool`: the variant whose name is exactly the
  bytes of `s`, and `true`; the first variant and `false` if no variant has
  that name. It follows `from_bytes`, which also returns a value and whether
  it is good.
* A user function named `name_of` keeps the calls it matches, as a
  `format` overload does (the builtin takes the rest), so existing code
  with such a function still compiles.

### Ordinals

* An enum declares ordinals as a per-variant constant (phase 3) named
  `ordinal`, of an integer type, anywhere in its constants list:
  `enum Status(ordinal: u16)`. `x.ordinal` reads it as phase 3 reads any
  constant. An enum that declares no `ordinal` has no ordinals, so
  `x.ordinal` is an error, as for any constant it lacks.
* A variant may leave its ordinal off, as it leaves off any value: from the
  end of its list. It then gets JEnum's default: one past the previous
  variant's ordinal (0 for the first), skipping every ordinal that a
  variant gives explicitly. `ordinal` has no `= default` of its own.
* Ordinals are non-negative and unique, and each fits the declared type.
  A duplicate is an error that names both variants.
* `from_ordinal<E>(n) -> E, bool`: the variant with ordinal `n`, any integer,
  and `true`; the first variant and `false` if no variant has it. `E` must
  declare ordinals.
* The tag stays the declaration index, so layouts, jump tables and the
  phase 3 tables do not change. Ordering with `<` by ordinal, which JEnum
  has, is phase 6.

### The fingerprint

* `fingerprint<T>() -> u64`, for any concrete type `T`: a struct, an enum
  in either mode (`Status` or `Shape..`), an array of either, and so on.
  It is a compile-time constant, so it can initialize a `let` global and
  appear in a constant expression.
* It covers what the meaning of stored data depends on:
  * scalars, with their storage (`u16`, `f32`, `bool`, a varint);
  * arrays, with their kind, size or capacity and length storage;
  * structs: each field's name and type, and each pad, in order;
  * enums: the mode, then each variant in declaration order (its tag) with
    its name, its ordinal where the enum declares ordinals, and its payload
    fields' names and types;
  * relative references: their width and kind, and the type they refer to.
* It leaves out what stored data does not depend on: the names of types and
  namespaces, functions, per-variant constants other than `ordinal`, field
  defaults, `let` and `const`, and comments. Renaming a type, or correcting
  a constant such as a planet's mass, keeps the fingerprint.
* A type that contains itself through a reference is hashed once: the inner
  occurrence is a back-reference to the enclosing struct or enum.
* The fingerprint is the 64-bit FNV-1a hash of a canonical text of the type,
  which the spec defines (an appendix) and the tests pin. It is the same on
  every platform and in every build. A change to the canonical text changes
  every fingerprint, so it is a language change.

### Restrictions (v1)

* `from_name` and `from_ordinal` take an enum whose variants have no payload
  (they may have functions and constants). A name or an ordinal alone cannot
  rebuild a payload. A program stores a payload in its own format after the
  name or ordinal, and rebuilds the variant itself.
* No `const for` source lists ordinals, and a variant type has no ordinal or
  name without a value. A later step could fold `Status.Gone.ordinal` and
  `name_of` of a variant binding to constants, for generic readers.
* `<` on ordinals is phase 6.

### Implementation

As built; the plan's guesses that changed are noted.

* `builtins.h`: `B_NAME_OF`, `B_FROM_NAME`, `B_FROM_ORDINAL` and
  `B_FINGERPRINT`, with their documentation entries, which the LSP's hover
  reads.
* `ast.h`: `SEnum::ordinalk`, the index of the constant named `ordinal`
  (-1 for none), set by the parser; `SEnum::constantscheck`, which replaced
  phase 3's unused `constantschecked` with three states (not run, running,
  done); `Call::fingerprint`, the value codegen emits, which `Call::Cp1`
  copies.
* `parser.h`: `ParseEnumConstants` sets `ordinalk` and rejects
  `ordinal = default`; `ParseConstantValues` lets a variant leave `ordinal`
  off without a default.
* Typecheck:
  * `GetEnumInst`: `ordinal` must have an integer type, and the phase 3
    check already rules out a varint.
  * `CheckEnumConstants` skips an `ordinal` left off, then
    `AssignOrdinals` numbers those by JEnum's rule and checks that every
    ordinal is non-negative, unique and fits its type. It runs after the
    globals, or earlier where a fingerprint needs the ordinals, and in a
    frame of its own either way (`DefaultScope`), so that a value names
    globals alone, whatever code asked. The pass after the globals skips an
    enum already checked. A fingerprint that a constant of the same enum
    asks for, while the enum's ordinals are being assigned, is an error.
  * `CheckBuiltin`: `name_of` takes an enum, a variant type or a reference
    to either and returns a static `const u8[:]`. `from_name` and
    `from_ordinal` check their type argument (a fixed-mode enum without
    payloads, with ordinals for `from_ordinal`) and return `E, bool`, as
    `qpoll` does. `fingerprint` returns a `u64` constant (`Val::ck`, with
    `uns` for a value above `i64.max`), so a `let` initialized with it is a
    named constant.
  * `ConstIntValue` takes `fingerprint<T>()`, checked or not, so it works in
    a `const assert` or `const if` condition and in an array size, directly
    or through a named constant.
  * `Fingerprint` hashes the text `FingerprintText` writes from the
    resolved instances (`GetStructInst`, `GetEnumInst`).
* Codegen:
  * `ConstTable` takes -1 for the variants' names, one more table,
    `gs_Status_g_names_g`; `name_of` indexes it with the tag. `ValueTag`,
    taken out of `Dot::CgX`, reads the tag for both, and a variant type's
    own index.
  * `from_name` and `from_ordinal` (`EmitFromNameOrOrdinal`) search the
    names table, or the ordinals' table that `x.ordinal` reads, with a loop
    at the call; the plan's per-enum function and `switch` were more code
    for no gain at these sizes. The result starts as the first variant.
  * `fingerprint`: the value, as a `u64` literal.
* The VS Code grammar highlights the four builtins.
* Docs: spec §8.5, the §12 builtin table and Appendix F (the canonical
  text); reference §9, §25 and the glossary; a pointer from
  `design/serialization.md`.

### Decisions

1. Ordinals are a per-variant constant named `ordinal`, which needs no new
   syntax; not C's `Ok = 200`.
2. `from_name` and `from_ordinal` take only enums without payloads in v1.
3. One fingerprint, which covers the variants' declaration order.
4. Type names are left out: the fingerprint is structural.
5. The canonical text is not exposed (`layout_of<T>()`) in v1.

## 6. Phase 5: editors

The tree-sitter grammar (`tree-sitter/grammar.js`) parses what phases 1 and
3 added, and its generated parser is rebuilt:

* A function in an enum's body or a variant's block is a
  `function_declaration` there. Neither takes a comma after it, as in the
  compiler.
* An enum's constants are an `enum_constants` node of `field_declaration`s,
  which the highlight and tags queries already treat as properties and
  fields.
* A variant's values are an `argument_list`, as a call's are, so the Helix
  indent, rainbow and argument text-object queries apply unchanged.
* A variant's block stays a `field_declaration_list` in the tree, an alias
  of a rule that also takes functions, so a struct's body takes none and the
  queries that name the list still match.

Phase 4 adds no syntax, and its builtins' highlighting is its own item.

The VS Code grammar highlights `fn` wherever it appears and needs nothing.
Its outline without the language server skips everything inside an enum's
braces and parentheses.

The language server's outline used to list an enum's functions as top-level
symbols after the enum. It now nests them: the enum lists its constants, its
variants with each variant's cases, and its defaults. A variant's range runs
through the cases it holds, so each child lies inside its parent.

## 7. Phase 6: order and every value

JEnum orders its constants by ordinal: `a < b` compares ordinals, and the
class iterates its constants in ordinal order (`for p in Planet`,
`Planet.values()`). Java does the same, its ordinals being the declaration
order. Goose has only equality: `a < b` on an enum is an error ("ordering
comparison requires numeric operands"). Its variants are listed only at
compile time, and as types, by `const for <N, V> in variants<E>`, which
gives no loop over values and no slice to index or search.

```goose
import std;

enum Level(ordinal: u8) {
    Debug(10),
    Info(20),
    Warn(30),
    Error(40),
}

fn main() {
    let threshold = Level.Warn;
    for l in values<Level>() {
        if l >= threshold { print(name_of(l), " ", l.ordinal) }   // Warn 30, then Error 40
    }
    print(max(Level.Info, Level.Debug), " ", values<Level>().len);   // Level.Info 4
}
```

### An enum's order

* An enum whose variants have no payload is ordered: by its ordinals where
  it declares them (phase 4), by declaration order otherwise. That is
  JEnum's order, since its ordinals are the declaration indices where none
  is written, and Java's.
* `<`, `<=`, `>` and `>=` compare two values of the same enum in that
  order: in either mode, through references, and against the enum's own
  variant types, as `==` does. Values of two different enums do not
  compare, where JEnum compares them by ordinal.
* `==` is unchanged, and agrees with the order: two values are equal
  exactly when they are the same variant, and each variant's ordinal is
  its own.
* The stdlib's generic functions that use `<` then take such an enum:
  `min`, `max`, `clamp`, `sort` and `binary_search`.
* Reordering the variants of an enum without ordinals changes its order,
  as it does in Java. An enum whose order matters to stored data, or that
  should not change when its variants move, declares ordinals, which pin
  the order and which the fingerprint covers.

### Every value

* `values<E>() -> const E[:]`: every variant of `E`, in `E`'s order, as a
  slice of static data, as a string literal is. It works wherever a slice
  does: `for l in values<Level>()`, `.len`, indexing, and the stdlib's
  slice functions. `binary_search` works on it, since it is sorted.
* `E` is an enum in fixed mode whose variants have no payload, as for
  `from_name` (phase 4).
* Where the ordinals do not rise with the declaration, `values<E>()[i]` is
  the i-th variant by ordinal, not the variant with tag i.
  `const for <N, V> in variants<E>` stays in declaration order: it lists
  types, at compile time.

### Restrictions (v1)

* Enums with payloads are neither ordered nor listed. An order would have
  to compare payloads to agree with `==`, which compares them, and a list
  would need a value for each payload. `const for` over `variants<E>`
  lists their types.
* No `for l in Level`: an enum's name is a type, not a value, and a loop
  over a type would be a new kind of `for`. It could come later, as sugar
  for `for l in values<Level>()`.
* A comparison is not a constant: `const if Level.Warn < Level.Error` is
  still an error.

### Implementation

As built:

* Typecheck: `CheckBinaryResult` takes an ordering comparison where either
  operand is an enum or a variant type, before the numeric rules. The
  operands, references already decayed (`Operand`), must name one enum
  (`SameAdt`), and two enum values must have one type and mode
  (`TopConstEq`), as for `==`; the enum's variants must have no payload.
  `DecidedComparison`, the bounds-check analysis (`bce.h`), `RangeTest`,
  `Speculatable`, the optimizer's constant folds and `MinMaxShaped` all
  require numeric operands, so none sees an enum's comparison and none
  needed a change. A `const if` condition that compares enums is the
  existing error for a condition that is no constant.
* `builtins.h`: `B_VALUES`, with its documentation entry. `CheckBuiltin`
  checks `values<E>()` in the case of `from_name` and `from_ordinal`, whose
  type-argument checks it shares, and returns a `const E[:]` of static data,
  as `name_of`'s result is.
* Codegen:
  * `EnumOrder` gives the variants' indices in the enum's order, and
    `OrderKey` what a value sorts by from its tag: the tag where that order
    is the declaration's, else an entry of the ordinals' table that
    `x.ordinal` reads.
  * `Binary::CgX` reads each operand's tag with `ValueTag`, the left one
    into a temporary where the right operand has statements, so that it is
    read first, and compares the two keys.
  * `ConstTable` takes `KT_VALUES` for a table of the variants' values in
    the enum's order, `gs_Level_g_values_g`, and `KT_NAMES` names phase 4's
    -1 for the names. `values<E>()` is a slice of the values table.
* VS Code grammar: `values`.
* Docs: spec §4.5, §6.1, §8.6 and the §12 builtin table; reference §9
  ("Order and every value"), §25 and the glossary's Ordinal; `stdlib.md`'s
  `min`, `max` and `clamp`.

### Decisions

1. `<` orders every enum whose variants have no payload: by its ordinals
   where it declares them, by declaration order otherwise.
2. Iteration is the builtin `values<E>()`, a slice; `for l in Level` may
   come later as sugar.
3. The builtin is named `values`.
4. `values<E>()` is in the `<` order, so it is sorted.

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

Phase 4:

- [x] Settle the questions in section 5 (Decisions)
- [x] `builtins.h`: `name_of`, `from_name`, `from_ordinal`, `fingerprint`,
      with documentation entries
- [x] `ast.h` and `parser.h`: `SEnum::ordinalk`; `ordinal` may be left off
      without a default, and may not have one
- [x] `typecheck`: `ordinal`'s type; JEnum's assignment of omitted ordinals,
      with the non-negative, unique and fit checks; `CheckEnumConstants` on
      demand
- [x] `typecheck`: the four builtins in `CheckBuiltin`; `Fingerprint` and its
      canonical text; `fingerprint` in `ConstIntValue`
- [x] `codegen`: `ConstTable` with the names table; the lookups; the
      fingerprint constant
- [x] VS Code grammar: the four builtins
- [x] Tests: `test/typing/enum_names.goose` (names in both modes, of a
      variant type and through references; ordinals assigned and written,
      anywhere in the list; lookups that succeed and fail; fingerprints that
      differ for a change of mode, order, name, ordinal or payload and agree
      for other constants and functions; pinned values, one in a
      `const assert`); `test/errors/enum_ordinal_default.goose`;
      `test/errors_tc/enum_ordinals.goose` (duplicate, negative, assigned
      out of range), `enum_ordinal_type.goose`, `enum_lookups.goose`,
      `fingerprint_cycle.goose`; an ordinal left off in
      `test/syntax/enum_constants_dump.goose`
- [x] Docs: spec §8.5, Appendix F and the builtin table; reference §9, §25
      and the glossary; `design/serialization.md`
- [x] Full test run

Phase 5:

- [x] `tree-sitter/grammar.js`: functions in an enum's body and a variant's
      block; `enum_constants`; a variant's values; the parser rebuilt
- [x] Helix queries: `enum_constants` indents and is a rainbow scope
- [x] Corpus: `Functions in an enum`, `Per-variant constants`
      (`test/corpus/declarations.txt`)
- [x] `build.py --check`: every `.goose` file parses, the 12 enum fixtures
      of phases 1 to 3 included
- [x] Language server: the outline nests an enum's constants, variants,
      cases and defaults (`DocumentSymbols`); `test/lsp/enum_outline.goose`,
      and dotted paths and `none` in the `symbol` check
- [x] Docs: `implementation.md` (document symbols), `testing.md` (the
      `symbol` check)
- [x] Full test run

Phase 6:

- [x] Settle the questions in section 7 (Decisions)
- [x] `typecheck`: ordering comparisons of an ordered enum in
      `CheckBinaryResult`; the errors for payloads and for two enums; check
      that `DecidedComparison`, `bce.h` and `optimize*.h` leave them alone
- [x] `builtins.h` and `CheckBuiltin`: `values<E>()`
- [x] `codegen`: the comparison by tag or by the ordinals' table; the
      values table and its slice
- [x] VS Code grammar: `values`
- [x] Tests: `test/typing/enum_order.goose` (`<`, `<=`, `>`, `>=` with and
      without ordinals, with ordinals that do not rise with the declaration
      and a u64 one past i64.max, in both modes, through references and
      against variant types in cases and defaults; `min`, `max`, `clamp`,
      `sort` and `binary_search` on an enum; `values<E>()` in a loop, by
      index, by `.len` and in a global, in order; the left operand read
      first); `test/errors_tc/enum_order.goose` (an enum with payloads, two
      enums, an enum and an integer either way round, two modes, and
      `values` of an enum with payloads, in variable mode, of a non-enum
      and without its type argument)
- [x] Docs: spec §4.5, §6.1, §8.6 and §12; reference §9, §25 and the
      glossary; `stdlib.md`
- [x] Full test run
