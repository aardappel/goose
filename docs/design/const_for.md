# Extending `const for` and `const if`

<details>
<summary>Table of contents</summary>

- [1. What Goose has](#1-what-goose-has)
- [2. What an extension has to keep](#2-what-an-extension-has-to-keep)
- [3. What a program can ask about a type](#3-what-a-program-can-ask-about-a-type)
  - [3.1 The kind of a type](#31-the-kind-of-a-type)
  - [3.2 How a field is stored](#32-how-a-field-is-stored)
  - [3.3 Counts, indices and names](#33-counts-indices-and-names)
  - [3.4 Defaults and annotations](#34-defaults-and-annotations)
- [4. What an expansion can repeat over](#4-what-an-expansion-can-repeat-over)
- [5. Where a fragment can stand](#5-where-a-fragment-can-stand)
  - [5.1 Argument and element lists](#51-argument-and-element-lists)
  - [5.2 A `const if` with a value](#52-a-const-if-with-a-value)
  - [5.3 Declarations](#53-declarations)
- [6. The compiler](#6-the-compiler)
  - [6.1 Fields after one of variable size](#61-fields-after-one-of-variable-size)
  - [6.2 Seeing the expansion](#62-seeing-the-expansion)
- [7. Testing](#7-testing)
- [8. What was considered and not chosen](#8-what-was-considered-and-not-chosen)

</details>

Goose's reflection is an expansion: while a function is specialized,
`const for` writes a piece of ordinary code once for each field, variant, type
or constant, and `const if` picks between pieces. A library builds its own
visitors, printers and readers out of the two.
[Section 1](#1-what-goose-has) says where they are specified. The rest of
this document is about what programs have asked for, or run into, that they
cannot say.

## 1. What Goose has

All of it is specified in [spec §6.5](../goose_spec.md#65-for) and shown in the
reference ([`const
for`](../reference.md#const-for-expansion-at-specialization-time), [`const
if`](../reference.md#const-if-selection-at-specialization-time)).

| | Forms |
|---|---|
| Sources of a `const for` | `fields<T>` (name, accessor, and optionally the type a read gives), `variants<E>` (name, variant), `types<T1, T2, ..>`, `[c1, c2, ..]` |
| Conditions of a `const if` | constants, comparisons of two, `!`, `&&`, `\|\|`, and the queries `has_default<A>`, `same<T1, T2>`, `holds_linear<T>` |
| Where both can stand | a statement list, a constructor's initializers, the arms of a `match` |
| `const assert c, "message";` | a statement that rejects the specialization where `c` is false |

Integer generic parameters (`fn f<i64 N>`, [spec
§7.7](../goose_spec.md#77-generics-and-monomorphization)) are constants to all
of these: `const for <C> in [N, N * 2]` and `const if N > 2` work. The checker
expands a fragment where it reaches it, and the passes after it see ordinary
statements, initializers and arms.

## 2. What an extension has to keep

* **It is no second language.** Code in a fragment is ordinary code that runs
  when the program does. A source or a condition is taken from a short closed
  list. There is no evaluator behind it: a call, a loop or a local is never
  run at compile time.
* **It never falls back to runtime.** What is not a constant where one is
  needed is an error, and a `const if` does not become an `if`.
* **Compile-time queries stay in compile-time places.** `has_default<A>` is
  valid in the condition of a `const if` or a `const assert` only, as
  `fields<T>` is valid only after `in`. That keeps the two kinds of code apart
  for a reader. The names are ordinary identifiers everywhere else, and a query
  has angle brackets and no parentheses, since it is not a call.
* **Nothing is left at run time.** No iterator, type registry or
  per-object metadata, and a program that expands nothing pays nothing.
* **Bindings are followed by identity, not by text.** An accessor `A` means
  the field it was bound to, also where the struct has a field named `A`.
  Nothing is pasted into names, strings or tokens.
* **Nothing is skipped silently.** A field on which the generated code is an
  error gives that error, with the entry named. Leaving one out is for the
  program to write.
* **An accessor is not an offset.** It selects a field with all the rules of
  selecting it: writability, roots, representation. Offsets, if they are ever
  asked for, are a separate question about types of fixed size
  ([section 3.2](#32-how-a-field-is-stored)).
* **Names and order are not a stored format.** A field's or variant's name and
  position change when the source is edited. A program that persists them
  picks its own numbers, in a `match`.

## 3. What a program can ask about a type

### 3.1 The kind of a type

A generic walk over a struct wants to say "and if the field is a struct too, go
into it". It cannot, because `fields<U>` of anything else is an error and no
condition tells the two apart:

<!-- fragment -->
```goose
// Not Goose today: is_struct.
fn walk<T>(v: T&) {
    const for <N, A, U> in fields<T> {
        const if is_struct<U> { walk(&v.A); }
        else { print(N, " = ", v.A); }
    }
}
```

What a library does instead is list every type that is a leaf, with `same<U,
i64> || same<U, f64> || ..` or with an overload each. An overload for all the
rest is no way out once there are generic ones for arrays: `T&` matches a
growing array as well as `T[>..]&` does, and ties are errors ([spec
§7.1](../goose_spec.md#71-declarations-and-generics)). Honk, a web framework
that reads JSON into plain structs, gets its catch-all by giving every
overload an extra parameter, an `i64` in the specific ones and an `f64` in the
last ([issue #201](https://github.com/aardappel/goose/issues/201)).

So this is the query with the clearest use. `is_struct<T>`, `is_adt<T>`,
`is_array<T>` and `is_integer<T>` were the first candidates. Which set to build
should follow from what a real walk needs. Two things to settle:

* what a query says of a reference and an optional: `fields` does not look
  through them, so the kind of the type as written fits best;
* how to go on from "it is an array" to its element type, which no source or
  query names. An overload over `T[:]` binds it, and may be enough.

### 3.2 How a field is stored

The third binding of `fields<T>` is the type a read gives. A `varint` field
reads as an `i64` and a relative reference as an ordinary one, so nothing
tells `Node&<u16>` from `Node&<u32>`. Code that describes a layout to something
outside the program (a file format, a shader, another language) needs the
stored type, and then the numbers: the size of an element and the offset of
each field. Today it takes the size from the `bytes_of` of a one-element array,
which needs a default value to put in, and adds offsets up from sizes found by
overloading. Both fail for a struct with a link that is not optional, and
`fields<T>` does not visit `pad` fields.

Two parts:

* *The storage type.* A binding for it would stand for types that no value
  has, since a `varint` and a relative reference exist in storage only
  ([spec §3.9](../goose_spec.md#39-relative-references)). So it needs a rule
  for where such a binding may be used. A comparison with `same` is the use
  that code describing a layout has.
* *Sizes and offsets*, such as a `size_of<T>`, as integer constants. They
  exist for types of fixed size only. They would be the first queries whose
  value is no `bool`, so they need a rule for where they may stand: in a
  comparison, and in the integer expressions that array sizes and constant
  lists take.

### 3.3 Counts, indices and names

* **A count as a constant.** `var seen: bool[count<T>]` in a reader of structs
  is a fixed array with one flag for each field. A runtime counter in the
  expansion gives each field its index, and a `bool[64]` with an `assert` is
  what the array becomes today. A count of fields and of variants would be the
  same kind of integer query as a size, and needs the same rule.
* **An index binding** was left out on purpose, since `var i = 0;` and `i++`
  do the same. What a counter does not give is a constant, for a condition or
  an array size.
* **The name of a variant.** `name_of(e)` is four lines of library:

  ```goose
  fn name_of<E>(e: E&) -> const u8[:] {
      match e {
          const for <N, V> in variants<E> { V => N, }
      }
  }
  ```

  It has been asked for as a library function ([issue
  #488](https://github.com/aardappel/goose/issues/488)). The way back,
  `from_name`, works only for variants without a payload.
* **The name of a type** as a string, for messages. It must not come to be
  used as an id or in a stored format, which is the argument for leaving it
  out until something needs it.

### 3.4 Defaults and annotations

`has_default<A>` says that a default is written, and `T { .. }` gives the value
of all of them at run time. What a reader of external data still has no way to
say about a field is a name to use in the data in place of its own, older names
to accept, that it is left out when it has its default, or how an older version
of it converts.

All of these are facts that somebody has to write next to the field, so they
need a syntax in the declaration, and a source or a query to read it back.
Neither has been designed. The rule that must hold is the one defaults have:
a default may contain runtime work, so it is not executed, inspected or
compared while the code is expanded.

Until then the exceptions can be written in the reader, with `const if N ==
"kind"`. A name there that is no field of the struct goes unnoticed.

## 4. What an expansion can repeat over

* **A range of integers**, `const for <C> in 0..4`. It is an error now, and
  `[0, 1, 2, 3]` is what one writes. With integer generic parameters the list
  cannot always be written: `in 0..N` has no other form. The syntax is the
  half-open one of `for`. The ends are integer constant expressions, whose type
  `C` takes, and the limit on expanded code
  ([section 6.2](#62-seeing-the-expansion)) covers a range that is too long.
* **A sequence that a program computes**: sorted, filtered, grouped, or put
  together from two. Filtering is a `const if` in the fragment. The rest needs
  values that exist while compiling and code that runs on them, which is the
  evaluator that section 2 rules out. It would be a design of its own.

## 5. Where a fragment can stand

### 5.1 Argument and element lists

`f(const for <N, A> in fields<T> { v.A, })` would pass each field as an
argument, and `[const for .. { .. }]` build an array from them. Both lists have
the shape of the three that work, entries between commas. Each has a question
that they do not:

* *Arguments.* Which overload is called depends on the number and types of the
  arguments, so the list must be expanded before the call is resolved, where
  other lists are expanded as they are checked. A call that is written
  `v.f(..)` and a function value after the call count as arguments too.
* *Elements.* The element type of an array literal comes from its elements, and
  the fields of a struct seldom share one. It is of use where the literal has a
  type written, or for a list of constants.

### 5.2 A `const if` with a value

<!-- fragment -->
```goose
// Not Goose today.
let step = const if same<T, f32> { 0.5 } else { 1 };
```

Today it takes a variable that both branches assign, or a function for each.
The branch chosen is a block with a value already, and there is nothing to
join, so the checker's part is small. Three decisions come with it:

* the parser has to accept `const if` where an expression begins, while
  `const` at the start of a statement can still be a declaration;
* whether a block ends in a statement or a value is decided before conditions
  are evaluated, by the shape of its last item. For a `const if` it looks at
  every branch today. With a value form, one branch may have a value and
  another not;
* an `else` would have to be there, as for an `if` with a value.

A `const for` has no value, and nothing here asks for one.

### 5.3 Declarations

A `const if` around a global, a function or a struct is conditional
compilation, and a `const for` there would generate them. Neither is a list
that is expanded while a function is specialized. The names in a file are
collected before anything is checked, so a condition would have to be decided
before the constants and types it mentions are. Overload sets would depend on
it, and a generated declaration needs a name, which section 2 does not allow
an expansion to make up. The same holds for the fields of a struct and the
variants of an enum. All of it needs a design of its own, starting from a
program that wants it.

## 6. The compiler

### 6.1 Fields after one of variable size

The accessor of the fourth `u8[]` field of a struct reads the lengths of the
three before it to find it. An expansion over the struct does that for each
field again, so visiting `n` such fields reads about `n * n / 2` lengths. A
hand-written list of the same accesses costs the same. The generated C shows
it, and no program has been timed for it.

A cursor that goes forward with the fields would remove it. It belongs in the
optimizer, for any run of accesses in declaration order with nothing written to
the record between them, and not in the meaning of `A`.

### 6.2 Seeing the expansion

An error in expanded code names the entries that led to it, and the source dump
shows the unexpanded form. No option shows the expanded one. For someone
debugging a library's generic visitor it would be the function as it was
specialized, in Goose. The checker replaces the nodes in place, so the tree
after it has the expanded code, along with everything else that the checker
rewrites. Telling the two apart is the work in this.

The compiler stops at 100,000 nodes cloned by expansions in one compilation.
That is one limit for the whole program, so a large program with many visitors
could reach it with no single expansion at fault.

## 7. Testing

An addition needs the fixtures its neighbours have: `const_for_*.goose` and
`const_if_*.goose` in `test/typing/` for what works, and in `test/errors/` and
`test/errors_tc/` one for each error. What they have to cover for a new form:

* an empty source, a nested expansion, and a binding that hides another name;
* two instantiations of one generic function that choose differently;
* a branch that is not chosen and would not compile;
* the source dump, which must parse back to the same program;
* the new names as ordinary identifiers elsewhere;
* the grammars for tree-sitter and VS Code.

## 8. What was considered and not chosen

* **Field visitors built into the compiler** ([issue
  #35](https://github.com/aardappel/goose/issues/35),
  [PR #36](https://github.com/aardappel/goose/pull/36)). They would keep a
  hand-written list of fields from falling behind the struct, which was the
  request. Expansion gives a library the same, with names, signatures and
  callbacks of its own, and constructors and pairs of objects as well.
* **Macros**, over text or syntax trees. Expansion inside a generic function
  uses the checking, overloading and specialization that generic functions
  have, and generated code can only be what could be written there.
* **`decltype(v.A)`** for the type of a field. The third binding of
  `fields<T>` gives it with no value at hand.
* **`has_default` in an ordinary `if`.** Both branches would be checked for
  every field. It led to `const if` instead ([issue
  #200](https://github.com/aardappel/goose/issues/200)).
* **`has_type<A, T>`**: `same<U, T>` with the third binding.
* **`has_field<T, "name">`**: a `const for` over the fields with
  `const if N == "name"` reaches the field if it is there.
* **`else if` after a `const if`.** A reader could not tell whether the second
  condition is checked by the compiler or by the program. It is `else const if`
  or `else { if .. }`.
* **`within<f>`**, true where the code is inside a call of `f` ([issue
  #631](https://github.com/aardappel/goose/issues/631), still open; the
  analysis there advises against it). What a function does would depend on who
  calls it, so moving a call out of a handler would silently turn a throw into
  an exit, and every function between the two would need a version for each
  case. A handler in `main`, or a function value for the reaction, does what
  was asked.
