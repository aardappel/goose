// runtime-debug: a constant condition whose selected arm unwinds to another
// function cannot leave references to discarded parameter bindings behind.
import os;

fn negative_exit(x: i64) -> i64 {
    guard x >= 0 else { return -1 from negative_outer; }
    x * 2
}
fn negative_outer(x: i64) -> i64 {
    let v = negative_exit(x);
    v + 1
}

fn positive_exit(x: i64) -> i64 {
    if x >= 0 { return 99 from positive_outer; } else { x * 2 }
}
fn positive_outer(x: i64) -> i64 {
    let v = positive_exit(x);
    v - 1
}

fn cleanup_exit(x: i64) -> i64 {
    defer print("inner cleanup ", x);
    guard x >= 0 else { return -2 from cleanup_outer; }
    x * 2
}
fn cleanup_outer(x: i64) -> i64 {
    defer print("outer cleanup ", x);
    let v = cleanup_exit(x);
    v + 2
}

fn main() {
    print(negative_outer(5), " ", negative_outer(-5));
    print(positive_outer(5), " ", positive_outer(-5));
    // Runtime inputs keep both arms reachable in a separate instantiation.
    let n = arg_count() + 4;
    print(negative_outer(n), " ", negative_outer(-n));
    print(positive_outer(n), " ", positive_outer(-n));
    print(cleanup_outer(5));
    print(cleanup_outer(-5));
}
