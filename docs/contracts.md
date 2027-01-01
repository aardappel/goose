# Compile-time capability contracts and scalar refinements

This document describes two front-end extensions to Goose:

- **capability contracts** (`cap`, `uses`, `provide`, and explicit handles),
  which record and check which external authorities a function may use; and
- **scalar refinement types** (`type T = Base where ...`), which attach a
  compile-time predicate to a scalar type alias.

Both are compile-time metadata only. They do not add a heap, change a value
layout, alter the ABI, or generate runtime checks, dispatch tables, handler
frames, or dictionaries.

All new syntax words (`cap`, `uses`, `provide`, `where`) are contextual:
existing programs that use them as ordinary identifiers continue to compile.

## Capability contracts

A capability is an opaque, compile-time tag:

```goose
cap Clock;
cap Fs;
```

A function declares the capabilities its body may use with `uses { ... }`,
placed after its parameter/result list (and after any coroutine `yield` /
`resume` types) and before `requires` / `ensures`:

```goose
fn Clock::now() -> u64 uses { Clock } {
    return 100;
}

fn stamp() -> u64 uses { Clock } {
    return Clock::now();
}
```

Goose qualified names use `::`; the operation above is called as
`Clock::now()`, not `Clock.now()`.

### Checking rule

A call to a function whose `uses` set contains `Cap` is accepted only when
one of the following holds:

1. The innermost enclosing named function, or one of its lexical outer
   functions, declares `Cap` in its own `uses` clause; or
2. An enclosing function's `provide` clause currently provides `Cap`.

Otherwise type checking fails with a diagnostic such as:

```text
call to Clock::now requires capability Clock, which is not declared in the
uses of main and not provided here
```

The `uses` set of a caller is an explicit over-approximation: it is not
inferred. Inside a global initializer there is no enclosing named function,
so a capability-using call there is rejected unless an enclosing construct
provides the capability.

The check applies to direct named calls, overload/tag-dispatch arms, and
generic function values once they are instantiated (for example, passing
`SystemClock::now` to a generic parameter and calling it inside a function
that lacks `uses { Clock }` is rejected at the instantiation). Builtins have
no capability requirements.

`uses { ... }` has no runtime representation and does not change a
function's calling convention or generated code.

## Static capability provision

A function body can statically bind capability names to implementation
namespaces with `provide`:

```goose
cap Clock;

fn Clock::now() -> u64 uses { Clock } {
    return 100;
}

fn MockClock::now() -> u64 {
    return 7;
}

fn pure_clock() -> u64 provide { Clock = MockClock } {
    return Clock::now();       // statically resolves to MockClock::now()
}

fn main() {
    print(pure_clock(), "\n"); // prints 7
}
```

The clause is placed after `uses` (if present) and before `requires` /
`ensures`. Multiple bindings are comma-separated:
`provide { Clock = MockClock, Fs = MockFs }`.

### Scoping and resolution

- `provide` is scoped to the annotating function's body, including nested
  functions lexically declared inside it (their outer-function chain is
  searched).
- It discharges `uses` requirements of calls made in that lexical scope.
- A qualified call `Cap::op(...)` in that scope is redirected at compile time
  to `Impl::op(...)` when the implementation namespace declares `op`.
- If the implementation namespace does not declare the operation leaf, type
  checking reports an error rather than falling back to the original
  implementation.
- `provide` on an `extern fn` is rejected (there is no body to scope it).
- Duplicate capabilities in one clause, unknown capabilities, and unknown
  implementation namespaces are rejected during declaration resolution.

### Deliberate limits

`provide` performs lexical compile-time name resolution; it does not rewrite
or parameterize separately checked top-level callees. For example, a helper
declared outside the providing function still uses its own implementation
when called, even though the provider satisfies the `uses` check at the call
site. Similarly, an implementation passed as a generic function value is
resolved by the normal type checker, not rewritten by `provide`. Use a
nested function, or the explicit handle pattern below, when the
implementation must be chosen by the caller.

Because `provide` adds no runtime frame, handler, or dispatch table, it needs
no special interaction rules with `return ... from`; normal Goose rules for
long-distance returns still apply.

## Explicit capability handles

Full effect polymorphism (effect sets as generic parameters with union and
subset constraints) is not implemented. The interim pattern is an ordinary
Goose generic **function value** used as an explicit handle:

```goose
cap Clock;

fn SystemClock::now() -> u64 uses { Clock } { return 10; }
fn MockClock::now() -> u64 { return 20; }

// The handle is an explicit compile-time parameter. The `uses` clause is a
// conservative annotation: it covers any capability the callee may use.
fn read_with<Read>() -> u64 uses { Clock } {
    return Read();
}

// A pure handle needs no capability contract.
fn read_without<Read>() -> u64 {
    return Read();
}

fn main() uses { Clock } {
    print(read_with(SystemClock::now), " ",
          read_with(MockClock::now), " ",
          read_without(MockClock::now), "\n");
}
```

Properties of this pattern:

- The implementation is chosen explicitly at each call site; there are no
  implicit dictionaries, runtime tables, or dynamic dispatch.
- Passing a capability-using function value to a callee that does not
  declare the corresponding `uses` is still rejected when the callee is
  instantiated. For example, `read_without(SystemClock::now)` fails because
  the instantiated body calls `SystemClock::now` without `Clock`.
- The callee's `uses` annotation is not inferred per handle. `read_with`
  must declare `uses { Clock }` even when called with `MockClock::now`, so
  effect sets are approximated by the programmer for now.
- A `provide` scope can discharge the callee's declared `uses` requirement
  at the call site.

## Scalar refinement types

A type alias may attach a compile-time predicate with `where`:

```goose
type Month = u8 where self >= 1 && self <= 12;
type Even = i32 where self % 2 == 0;
type Ratio = f64 where self >= 0.0 && self <= 1.0;
type Flag = bool where self;
```

The base type must be a scalar (integer, float, or bool). Refinement types
are deliberately **not** allowed on arrays, structs, references, or other
compound values; in particular they do not interact with data-stack growth
or nested values.

### Predicate language

`self` denotes the value being checked. Predicates may contain:

- integer, float, and boolean literals, and `self`;
- unary `+`, `-`, `!`, `~`;
- arithmetic `+`, `-`, `*`, `/`, `%`;
- shifts `<<`, `>>` and bitwise `&`, `|`, `^`;
- comparisons `==`, `!=`, `<`, `<=`, `>`, `>=`;
- short-circuit `&&` and `||`.

Other expressions in a predicate (variables, calls, field access, etc.) are
rejected when the alias is resolved:

```text
refinement type Month: refinement predicates support only `self`, literals,
and arithmetic, bitwise, comparison, and logical operators
```

### Usage rule

A constant value that is bound to a refined type must satisfy its predicate.
This is checked at type-fit sites including `let`/`var`/`const`
initializers, assignments, function arguments, returns, struct fields,
array elements, and parameter defaults:

```goose
type Month = u8 where self >= 1 && self <= 12;

fn quarter(m: Month) -> u8 {
    return m;
}

fn main() {
    let ok: Month = 12;
    print(quarter(ok), " ", quarter(5), "\n");
    // let bad: Month = 13;   // error: value 13 does not satisfy ...
}
```

Diagnostics name the failing refinement and the rejected value:

```text
value 0 does not satisfy the refinement of type Month
```

Constants are evaluated with the same small compile-time evaluator used for
the predicate, so simple constant expressions such as `0 + 0` are rejected.
Non-constant values (variables, call results, etc.) are accepted: refinement
types currently check only compile-time constants. There is no runtime
`.check` method, no SMT solver, and no integration with `match`
exhaustiveness.

### Refinement chains

A refinement alias may be built on another refinement alias:

```goose
type Month = u8 where self >= 1 && self <= 12;
type SmallMonth = Month where self <= 6;
```

Both predicates must hold. A value failing the derived predicate reports the
derived alias; a value that passes the derived predicate but fails the base
reports the base alias (for example `0` for `SmallMonth` reports `Month`).
Plain alias chains (`type Alias = Month;`) preserve the refinement too.

A refinement alias's layout, size, and type identity are the base scalar's;
the predicate is compile-time metadata only.

## Examples and tests

- `test/typing/capability_contracts.goose` — positive capability/provision
  fixture.
- `test/typing/scalar_refinements.goose` — positive scalar refinement
  fixture.
- `test/typing/explicit_capability_handles.goose` — explicit handle fixture.
- `test/errors/` and `test/errors_tc/` — rejection fixtures with exact
  `// error:` markers.
- `samples/36_contracts.goose` — end-to-end contract sample.

Direct checks from the repository root:

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/goose run test/typing/capability_contracts.goose
./build/goose run test/typing/scalar_refinements.goose
./build/goose run test/typing/explicit_capability_handles.goose
./build/goose --check test/errors_tc/cap_missing_use.goose   # exits 1
```

## Implementation map

| Area | Files |
|---|---|
| AST declarations, clauses, refinement metadata | `src/ast.h` |
| Parser (contextual `cap`/`uses`/`provide`/`where`) | `src/parser.h` |
| Declaration validation and refinement alias chains | `src/resolve.h` |
| Refinement predicate validation/evaluator | `src/refinements.h` |
| Refinement checks at value-fit sites | `src/typecheck_exprs.h` |
| Capability checking and `provide` redirection | `src/typecheck_calls.h` |
| Dump/roundtrip and traversal stubs | `src/dump.h`, `src/clone.h`, `src/optimize.h`, `src/codegen_nodes.h`, `src/typecheck_nodes.h` |
| Header wiring | `src/main.cpp` |

Generated C for capability and refinement programs contains no capability
tables, handler frames, mocks, refinement checks, or other runtime support.
Function signatures and data layout are unchanged from Goose.
