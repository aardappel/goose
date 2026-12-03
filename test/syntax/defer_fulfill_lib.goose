// parse-only: the library side of the defer/fulfill test (§7.15). Every
// `defer fn` here is declared and called by the library, and its body is the
// importing program's `fulfill fn` (defer_fulfill.goose). The library
// checks on its own — that is what makes a distributed library with
// deferred functions work — and this file is parsed alone, its uses
// checked through the importer.
namespace deferlib;

// A plain signature the importer fills.
defer fn bar();

// A generic signature: the fulfill specializes it like any function.
defer fn twice<T>(x: T) -> T;

// Two results: their types are part of the match.
defer fn pair() -> i64, i64;

// A parameter default belongs to the declaration; the call sites use it.
defer fn bump(x: i64 = 7) -> i64;

// The library's own code calls what it did not provide.
fn baz() {
    bar();
    bar();
    bar();
}

fn uses() {
    print(twice(21));              // 21
    print(twice("twice"));         // twice
    let a, b = pair();
    print(a, " ", b);              // 3 4
    print(bump(), " ", bump(3));   // 107 103
    baz();                         // mine, each on its own line
}
