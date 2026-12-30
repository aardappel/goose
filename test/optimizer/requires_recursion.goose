// `requires` (§7.17) where the optimizer rewrites the calls: a tail call that
// became a loop's step, a base case tested at the call, and a cycle. Each is
// judged like a call that stays one, and a cycle's own calls may use the
// clause its functions were entered with.

// An accumulator's tail call: the check is made on the way in, and the step
// establishes the clause again. A local before the guard keeps the base
// case in the loop, so the tail call becomes a continue.
recursive fn sum(xs: i64[6]&, i: i64, acc: i64) -> i64
    requires i >= 0 && i <= xs.len // abort:elide
{
    let end = xs.len;
    if i == end { return acc; }
    return sum(xs, i + 1, acc + xs[i]); // requires:met bce:elide
}

// One whose step may leave the clause, which the loop then checks.
recursive fn drop(n: i64, by: i64) -> i64
    requires n >= 0
{
    let done = n == 0;
    if done { return by; }
    return drop(n - by, by); // requires:open
}

// A leading base case, copied to the calls: the clause is checked there first.
recursive fn fib(n: i64) -> i64
    requires n >= 0 // abort:elide
{
    if n < 2 { return n; }
    fib(n - 1) + fib(n - 2) // requires:met
}

recursive fn fact(n: i64) -> i64 requires n >= 1 { // abort:elide
    if n == 1 { 1 } else { n * fact(n - 1) } // requires:met
}

// A cycle through two functions.
recursive fn even(xs: i64[:], i: i64) -> i64
    requires 0 <= i && i < xs.len // abort:elide
{
    let v = xs[i]; // bce:elide
    if i + 1 < xs.len { return v + odd(xs, i + 1); } // requires:met
    v
}
recursive fn odd(xs: i64[:], i: i64) -> i64
    requires 0 <= i && i < xs.len // abort:elide
{
    let v = xs[i]; // bce:elide
    if i + 1 < xs.len { return even(xs, i + 1) - v; } // requires:met
    -v
}

fn main() {
    let xs: i64[6] = [3, 1, 4, 1, 5, 9];
    print(sum(xs, 0, 0), " ", fib(15), " ", fact(6), " ", even(xs, 0)); // requires:met
    print(drop(xs[5], xs[0]));
    print(drop(xs[4], xs[0]));
}
