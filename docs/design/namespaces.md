# Namespaces: privacy, collisions and what else is left

<details>
<summary>Table of contents</summary>

- [What Goose has today](#what-goose-has-today)
- [Private names](#private-names)
- [Two libraries with one namespace](#two-libraries-with-one-namespace)
- [Nested namespaces](#nested-namespaces)
- [Opening a namespace](#opening-a-namespace)
- [Considered and not chosen](#considered-and-not-chosen)

</details>

A file declares a namespace with `namespace image;`, other files name its
declarations as `image::Pixel`, and a file may shorten a namespace for itself
with `namespace g = image;`. This document is about what namespaces do not do:
hide a library's internals, keep two libraries with the same namespace apart,
nest, or be opened. The rules that exist are in [spec
§11.1](../goose_spec.md#111-modules-and-globals), with examples in
[reference.md §21](../reference.md#21-program-structure); how the compiler
represents a qualified name is in [implementation.md
§2](../implementation.md#2-front-end).

## What Goose has today

A namespace is a table of names and nothing more. It has no runtime
representation, it cannot be passed or inspected, and it is not tied to a
file: one namespace may span several files, and any file may add to it, with
its own `namespace` directive or with a qualified declaration (`fn
image::blur(...)`). An import loads a file into the program. It gives the
importing file no names that other files lack: once any file has imported
`image`, every file can write `image::Pixel`.

The lookup rules are what later features have to fit:

* **Overload sets never merge.** An unqualified function name takes the whole
  set of the first namespace that has the name: the namespace of the code that
  uses it, then the global one. A reader can tell which functions a call may
  reach without knowing every file of the program.
* **A body resolves its names where it is defined**, also when it is generic
  and instantiated from elsewhere, and so do default values.
* **Methods and `format` hooks are found by type.** `p.brightness()` looks in
  the namespace of `p`'s type first, so a library's functions work as methods
  everywhere without being brought into scope.
* **What a file does with names stays in the file.** An alias is not seen by
  the files it imports nor by those that import it, so a library's short names
  cannot disturb its users.

## Private names

All declarations are public. A library cannot say which of its functions,
types and fields are its interface, so nothing stops a program from depending
on a helper that the next version removes, or from writing a field that an
algorithm relies on. The compiler cannot help either: completion after
`image::` lists the helpers with the rest.

The standard library's convention is a second namespace for internals.
`path.goose` puts its helpers in `path_detail`, `json.goose` in `json_detail`,
and so on. This keeps them out of the way of a program's own names and out of
completion, and tells a reader that they are internal. It is only a
convention, and it does not cover fields.

A design has to answer these questions:

* **Private to what?** The namespace is the wrong unit as it stands, because
  any file can declare itself part of any namespace. A file is too small for a
  library of several modules, unless its shared internals stay public. A
  package ([packages.md](packages.md), builds and packages) is a boundary that
  the compiler already knows for each file and that a program cannot enter.
  The standard library is a package under this rule too.
* **What is the default?** Rust and Zig make names private and mark the public
  ones. Every existing Goose library would stop working under that default. A
  mark on the private ones leaves them as they are, and leaves the interface
  of a library that does not use the mark undefined, as now.
* **How is it written?** `export` is taken: it makes a function callable from
  C.
* **Are fields included?** A struct whose fields are public can be put in any
  state by its users. The pools of the standard library can only ask, in their
  documentation, that a program does not write their bookkeeping.

The resolution rules need no change. A generic function or a default value
that uses a private helper keeps working when a program instantiates it, since
names are looked up where the body is defined. The check belongs where a name
has been resolved: if the declaration is private and the file that wrote the
name is of another package, it is an error. A private function in the
namespace of a type has to be skipped in the search for methods, or `x.f()` in
a program would fail on a helper that it cannot call, where a function of its
own would have served.

## Two libraries with one namespace

Namespaces are global to the program. By convention a package's files declare
the package's name as their namespace, but the compiler does not require it,
and the name of a package is whatever the root calls it. When two packages
both declare `namespace util;`:

* two types or globals of one name are an error at the declaration;
* two functions of one name are overloads of each other. If their parameters
  are the same, every call is an error, `ambiguous call to util::f`, also
  inside the libraries;
* if the parameters differ, the libraries silently share one overload set, and
  one can take over a call that the other makes. With `fn g(x: f64)` in the
  first library, its own call `g(1)` converts the 1 and runs that function.
  When the program also imports a second library that declares `util::g(x:
  i64)`, the same call in the first library runs the second library's
  function.

The program cannot repair this. An alias does not help, since both libraries'
declarations are in the one namespace that it would name. That it happens was
seen when a socket module was proposed for the standard library: its
`namespace net` had the same `net::listen` as an existing package, and a
program that imported both could not call either.

Separating them means that a declaration belongs to a package as well as to a
namespace, and that the root file has a way to say which package's `util` it
means. The cost is that much depends on a namespace being one string for the
whole program: the identity of a declaration, its C name (which holds the
namespace and its length), the names in diagnostics, and the output of
`--dump`, which merges all files into one text that must parse again.

Reporting the case is a smaller step. The compiler knows the package of every
file, so it could name the two packages that declare one namespace. Whether
that is an error or a warning is open, since adding a declaration to another
library's namespace is allowed today and a program may do it on purpose.

## Nested namespaces

`namespace a::b;` is a parse error, and a namespace's name is one identifier.
A library with several parts uses one namespace, or one per part under names
of its own. Nesting would let these be `gfx::text` and `gfx::sprite`.

The question it brings is lookup: whether code in `a::b` sees the names of `a`
unqualified. If it does, the search order gains a step for each level, and the
rule that the first namespace with the name supplies the whole overload set
makes an inner function hide every outer one of that name. If it does not,
nesting is only a longer name with a `::` in it. The convention of
`path_detail` would also have a better spelling, but privacy would serve that
purpose directly.

## Opening a namespace

There is no form such as `use image;` that makes a namespace's names usable
without a qualifier. Two opened namespaces that both have a `find` would need
their overload sets merged, which the lookup rules avoid on purpose, or an
order between them. Much of the need is gone: aliases shorten the qualifier,
and methods and `format` hooks are found without one. Importing chosen names,
as Rust's `use image::Pixel;` does, would avoid the merge if a function's name
brought its whole overload set and hid a global set of the same name.

A **re-export**, which gives a declaration a second name in another namespace,
is less pressing than in languages with modules. A library's entry file can
import its other modules, and their names are then available to the program.

## Considered and not chosen

* **An alias as part of the import**, `import image.filters as f;`. An import
  loads a file, and a file is not a namespace: it may declare none, and a
  namespace may span several.
* **Modules as values**, as in Zig, where `const image =
  @import("image.zig");` binds the file's container type and its declarations
  are its members ([language
  reference](https://ziglang.org/documentation/master/#import)). This fits a
  language whose types are compile-time values, which Goose's are not.
* **A tree of modules that follows the files**, as in Rust, where `mod` builds
  the hierarchy, `use` binds names, and everything is private unless marked
  `pub` ([modules](https://doc.rust-lang.org/reference/items/modules.html),
  [use
  declarations](https://doc.rust-lang.org/reference/items/use-declarations.html),
  [visibility](https://doc.rust-lang.org/reference/visibility-and-privacy.html)).
  Goose has the qualified paths of this design, and keeps file loading apart
  from namespaces.
* **Finding plain calls by their arguments' types**, as C++ does. `f(x)` looks
  only where the calling code does. A method call names the type it belongs
  to, so there the search by type is clear to a reader.
* **Separate compilation.** A namespace is not an interface that can be
  compiled against. The checker follows references and lifetimes through every
  call, which needs the bodies of the whole program.
