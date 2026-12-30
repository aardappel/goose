// all-levels
// Near -2^60 the prover may have only a one-sided bound on a sum.
fn separate(n: i64) requires n - 2 != n - 3 { print("separate"); }
fn rounded(n: i64) requires ((n - 2) >> 1) != -576460752303423488 { print("shifted"); }
fn signed_shift(n: i64)
    requires n > 1152921504606846975 && (((n - 2) - 1152921504606846975) >> 1) == -1
{ print("signed"); }
fn below(n: i64) requires n + 2 < -1152921504606846975 { print("unreachable"); }
fn try_it(n: i64) {
    if n == -1152921504606846975 { rounded(n); }
    if n < -1152921504606846975 { below(n); }
}
fn main() {
    separate(-1152921504606846975);
    signed_shift(1152921504606846976);
    try_it(-1152921504606846975);
    try_it(-1152921504606846976);
}
