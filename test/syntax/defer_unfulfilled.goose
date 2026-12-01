// Deferred functions with no fulfiller, none of whose callers the program
// compiles in (§7.15): a library checked, or a program whose reachable code
// never calls the declaration, runs without it. The code behind the deferred
// calls is checked standalone here, though: the calls typecheck against the
// declaration alone, and the "exactly once" requirement binds only where
// the generated program holds a call.
defer fn bar();
defer fn gen<T>(x: T) -> T;
defer fn pair() -> i64, i64;

fn baz() {
    bar();
    print(gen(3));
    let a, b = pair();
    print(a, " ", b);
}

fn main() {
    print("main ran");
}
