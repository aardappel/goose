fn check<T>() {
    const assert same<fn(T[1 + 1]) -> (T, bool), fn(i64[2]) -> (i64, bool)>, "same signature";
    const assert !same<fn(T), fn(bool)>, "argument types differ";
    const assert !same<fn(T) -> (T, bool), fn(T) -> (bool, T)>, "result order differs";
    const assert !same<fn, fn()>, "bare fn has no signature";
}
fn main() {
    check<i64>();
    print("ok");
}
