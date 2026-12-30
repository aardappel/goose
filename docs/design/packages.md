# Builds and packages: what is left to build

<details>
<summary>Table of contents</summary>

- [1. What Goose has today](#1-what-goose-has-today)
- [2. A package that needs a newer compiler](#2-a-package-that-needs-a-newer-compiler)
- [3. Files a package reads at run time](#3-files-a-package-reads-at-run-time)
- [4. Build steps](#4-build-steps)
- [5. Native parts](#5-native-parts)
- [6. Fetching and declaring](#6-fetching-and-declaring)
- [7. Smaller items](#7-smaller-items)
- [8. Considered and not chosen](#8-considered-and-not-chosen)

</details>

`goose build` turns a program into an executable, and a program takes
libraries, written in Goose or C, from git repositories and directories. This
document is about what that does not cover yet. What exists is described in
[packages.md](../packages.md) for users, with the options in
[command_line.md](../command_line.md); the language rules for imports are in
[spec §11.1](../goose_spec.md#111-modules-and-globals), and the compiler's
side is in [implementation.md §1](../implementation.md#1-pipeline) (the verbs,
native parts) and [§2](../implementation.md#2-front-end) (resolving imports).

## 1. What Goose has today

A root file declares the packages a program uses, each pinned to a tag, a
commit or a branch of a git repository, or taken from a directory. Everything
else about a package is found by convention: its entry file is `name.goose`,
and what is not code (C files, a CMake target, system libraries, the names of
shared libraries) is in a sidecar, `name.build`, read by the Goose lexer. The
compiler calls git, cmake and a C compiler that it finds on the machine, and
keeps what it makes under `GOOSE_HOME`. The graphics, audio, ui and physics
modules are packages in repositories of their own, which `src/blessed.txt`
pins, so `import gfx;` works without a declaration.

These decisions bind the work below:

* **Dependencies are flat, and one version of a package exists in a program.**
  Goose compiles whole programs, and a namespace is global to the program
  ([namespaces.md](namespaces.md), privacy and collisions), so two versions of
  a library could not live beside each other. Only the root declares packages.
  A library states what it needs in the same `import name from "source";`
  form, and the compiler checks that against the root and prints the line to
  add.
* **Code is declared in code, and the rest in the sidecar.** A dependency is
  an import, because the program's source is where a reader looks for it. A
  new build setting is a new sidecar key. An unknown key is an error that
  lists the known ones, so a compiler older than a key refuses the package
  rather than ignoring it.
* **Tools are called, not replaced.** A missing tool is an error that names
  the tool and the package that needs it. A pure Goose program needs none.
* **A program links its packages statically.** A shared library of a package's
  C exists only so that `goose run` can load it. Libraries installed on the
  machine are bound by name at run time instead
  ([dynamic_externs.md](dynamic_externs.md), shared libraries bound at
  startup).
* **A package's C is self-contained.** It may not include another package's
  headers or call its functions; packages that must share C share a
  repository.
* **Building a package runs its code.** A CMake project can do anything at
  build time, as other languages' build scripts can. Pinning a commit is what
  protects a program from a tag that moves.

## 2. A package that needs a newer compiler

Goose is still changing, and a package written against a newer compiler fails
under an older one with whatever error its source happens to give: a parse
error inside the library, a builtin that is not declared, an unknown sidecar
key. The error is in the package, but the fix is to update the compiler, and
nothing says so. The blessed packages avoid the problem because the compiler
pins them: the compiler that expects a new version of `gfx` is the one that
names it. No other package has that relation to the compiler.

What is missing is a way for a package to state the oldest compiler it works
with, and a check of it before anything else of the package is read, so that
the error says what to do:

    mylib needs goose v2026.8 or later; this is v2026.7

The sidecar is the place for it by the rule above, since it is a setting and
not code. The check has to run when the package is loaded, before its entry
file is parsed. A compiler too old to know the key stops at it with the
"unknown key" error, which at least names the key.

What to compare is the open question. `goose version` prints the release's tag
(`v2026.7`) or, for a compiler built from the tree, what `git describe` says
of it (`v2026.7-141-g62df51da`: 141 commits after that tag). Two such versions
on one branch are ordered by the tag and then the count. Two cases have no
order:

* a compiler built from another branch, whose count means something else;
* a compiler built from a tree without git or tags, whose version is `unknown`
  (`cmake/version.cmake`). Refusing every package that states a minimum would
  make such a compiler useless.

A test needs a package under `test/packages/pkgs/` that asks for a version no
compiler has, and one that asks for the first release.

## 3. Files a package reads at run time

A library can put a file into the program with `embed_file` ([spec
§12](../goose_spec.md#12-builtins-the-standard-library-and-what-v1-leaves-out)).
This covers fonts, tables and shaders. It does not cover a package that hands
a file name to its C library, or one whose data is too large to be part of
every executable.

Such a package cannot find its files today. `resource_dir()` is the directory
of the program's root source under `goose run`, and the directory of the
executable in a built program. Neither is the package's directory, which is in
the cache or wherever a path source says.

The design that fits is a call that names the package, `package_dir("gfx")`
(not in the language today). Under `goose run` it gives the package's own
directory. `goose build` copies the package's data beside the executable, and
the call gives that copy's place, found from the executable at run time as
`resource_dir()` is. The copy is what makes a built program work on a machine
without the package's cache.

Left to decide are how a package says which of its files are data (a list in
the sidecar, since copying a whole repository beside a program is not wanted),
what the directory beside the executable is called, and what an export to a
shared library (`goose build --shared`) does. Every program that uses such a
package then stops being a single file, which is the reason to keep
`embed_file` as the first choice.

`test/resource_paths.py` tests `resource_dir()` under both backends and after
an executable has moved; the same cases apply here.

## 4. Build steps

A package cannot run a tool of its own while a program compiles, for example
to turn an asset or a schema into a Goose module or a table. Shaders need no
such step only because the compiler has a shader compiler built in, behind
`embed_shader`.

One case works. A package with a `cmake_target` can run anything from its
CMake project, and the CMake variable `GOOSE_EXECUTABLE` gives it the compiler
that is running the build. So its C can be generated by a Goose program. This
needs CMake and a C compiler on the machine, and it happens after the
program's Goose source has been read, so it cannot make a module or a file
that `embed_file` reads.

The natural form for the rest is a Goose program that the sidecar names and
the compiler runs in-process before it parses the package. TinyCC is part of
every compiler, so such a tool needs no C compiler. The pieces it depends on
exist: the in-process run ([jit_backend.md](jit_backend.md), what TinyCC
cannot do), the build directory a package has under `GOOSE_HOME`, and the
stamps that decide when a native part is built again.

What has to be worked out:

* **Inputs and outputs.** The step has to be skipped when nothing it reads has
  changed, so it must name its inputs, or the runtime must record the files it
  opens. Its outputs belong under `GOOSE_HOME` and not in the checkout, which
  several programs share.
* **How the package reaches the outputs**, as modules (`import` would have to
  look in the build directory) and as files (`embed_file`).
* **What `goose check` and the language server do.** Neither builds anything
  today. A generated module is needed to typecheck the program, so either they
  run the step, or a program that has not been built once cannot be checked.
  The language server does not even fetch packages
  ([language_server.md](language_server.md), what the server may do).
* **Cross-compilation.** The step runs on the machine that builds, whatever
  the program is built for. This is one more reason for a Goose program under
  the JIT rather than a C tool compiled with the program's flags.

## 5. Native parts

### Prebuilt binaries

`goose run` of a program whose package has C needs a C compiler, and cmake for
a CMake package, unless the package is compiled into the compiler. A release
binary of Goose has the blessed ones compiled in; no other package can be used
without a toolchain. `extern "name" { ... }` avoids this for a library that is
installed on the machine or shipped beside the program, but not for a package
with C of its own.

Prebuilt static and JIT libraries, fetched with the package, would remove the
need. The cost is mostly the package author's: a build for each platform and
architecture, and on Windows a static library links only with an MSVC at least
as new as the one that built it. It is worth the effort once packages outside
the blessed ones are used by people who do not have a C compiler.

The part that needs a design in the compiler is compatibility. `goose.h`, the
header that native C gets from the compiler, repeats layouts that the
generated C also uses (`gs_stack`, `gs_rhdr`, `gs_rref`). A native part built
from source is built again when that header changes. A prebuilt part would be
linked against a program whose layouts may have moved on, so these layouts
need a version number, which the prebuilt part records and the compiler
compares before linking or loading it.

### C++ in `c_sources`

`c_sources` is for C. A C++ library goes through a CMake target, whose link
line includes the C++ standard library. Nothing refuses a `.cpp` file in
`c_sources`: it is handed to the C driver like the others, which compiles it
as C++ because of its extension. With clang and clang-cl on Windows such a
package builds and runs. But the program is linked by the C driver too, which
on Linux and macOS does not add the C++ standard library.

Supporting it means compiling these files with the toolchain's C++ driver,
which `goose toolchain` already reports, and linking with that driver, or
adding its standard library, when a program has any. The JIT library needs the
same.

## 6. Fetching and declaring

**Transitive dependencies on request.** The root lists every package,
including those that only a library needs. The compiler prints the line to
add, one library at a time. A `goose deps add` command, or an `--auto-deps`
flag, could do what the message says. The requirement lines already hold
everything it needs, so no format changes. A command that writes the lines
into the root file keeps the property that the root shows every dependency; a
flag that satisfies them silently does not. Two libraries that require
different refs of one package still need a person to choose, as they do today,
where the root's ref is used and the compiler warns.

**A lockfile.** A tag or a commit pins a package, and a branch is fetched once
and then kept until `goose fetch --update`. So one machine is stable, but two
machines that fetched a branch on different days have different code. A
lockfile would record the commit behind each ref. It is worth having only if
programs come to depend on branches, since a commit in the source line does
the same with nothing beside it.

**Packages in a subdirectory of a repository.** The root of a git source is
the root of the repository. A repository that holds several libraries can be
used from a checkout, by path, but not from git: in `owner/repo/sub@v1` the
first component is read as a host. The source string needs a separate spelling
for the directory within the repository. With it, two packages could come from
one repository at one ref, which is refused today because a package is
identified by its directory. They would share one checkout and need a build
directory each.

**Fetching without git.** GitHub serves a tarball of any tag or commit over
HTTPS, which would let a machine without git use packages. It needs an HTTPS
client and an unpacker in the compiler, or another tool to call, and it does
not include submodules, which the blessed packages use for SDL and Box3D.
Today the error for a missing git suggests cloning the repository by other
means and declaring it by its path.

The offline `file://` repositories of `test/packages_git.py` can test all of
these but the last.

## 7. Smaller items

* **Windows programs without a console.** An executable that `goose build`
  makes on Windows opens a console window when it is started from the desktop.
  A sidecar key for the program (`windows_subsystem`, say) would pass the
  linker the other subsystem and the entry point that goes with it.
* **`goose test` and `goose clean`.** Neither exists. A library's tests are
  programs under its `test/` directory, each a root file, run one at a time.
  `goose clean` would delete what a program or a package left under
  `GOOSE_HOME/build`; deleting the directory by hand does the same.
* **The test runners' own compiler discovery.** `scripts/toolchain.py` finds
  Visual Studio and the other compilers itself, beside `src/toolchain.h`,
  since the runners compile C at several levels, with a second front end and
  in batches of programs. It could take the compiler from `goose toolchain
  --json` and keep only how it calls it.
* **`--<package>-link`.** These flags print the response file of a package
  that is compiled into the compiler, for a build system that links the C
  itself. The link command that `goose build --dry-run` prints names the
  response file of every package the program uses. The flags can go once the
  windowed gfx tests, which compile a C program of their own, no longer need
  them.

## 8. Considered and not chosen

* **A manifest file and a registry**, as Cargo and npm have. The root file,
  which already names the program's modules, declares its packages, and a
  source is a git repository at a ref.
* **Version ranges and a dependency solver.** With one version of a package in
  a program, a solver would only choose what the root can say directly.
* **Fetching what a library asks for** without the root's declaration. The
  root lists everything, and the compiler prints the line that is missing.
* **`goose vendor`**, a command that exports a program's packages for a
  machine without a network. The cache is a directory that can be moved:
  `goose fetch` with `GOOSE_HOME` set to a directory of the project fills it,
  and `goose build --offline` with the same setting uses the copy on the other
  machine.
* **A conditional declaration in the source for a platform.** A package hides
  platform differences in its C, and the sidecar's `_windows`, `_linux` and
  `_macos` keys choose what is compiled and linked.
* **Native modules inside the compiler's repository**, with their submodules,
  their C and a list of their functions in the compiler. This is how gfx,
  audio, ui and physics began. Each touched eight places in the tree, and a
  compiler built without one could not run programs that used it. The symbol
  table that the compiler generates from a package's `extern fn`s replaced
  those lists.
* **An optional TinyCC.** It is vendored and always built, so that every
  compiler can run a program without a C compiler.
