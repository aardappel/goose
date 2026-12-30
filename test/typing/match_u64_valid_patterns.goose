// Valid u64 match patterns (§8.1): untyped and u64-typed ~c constants,
// unsigned wrapping constants, negated negative constants, high u64 ranges,
// const for expansions, and matching through u64& references remain accepted
// while negative patterns are rejected (errors_tc/match_u64_*).

let ALL = ~0;
let F_ROAD = 4;
let NOT_ROAD = ~F_ROAD;
let ALL_U64: u64 = ~0;
let TOP_UNTYPED = 18446744073709551615;
let ZERO_U64: u64 = 0;
let WRAP_U64 = ZERO_U64 - 2;
let NEG = -5;

fn classify(x: u64) -> i64 {
    match x {
        ALL_U64 => 1,
        NOT_ROAD => 2,
        -NEG => 3,
        9223372036854775807..18446744073709551615 => 4,
        _ => 0,
    }
}

fn via_wrap(x: u64) -> i64 { match x { WRAP_U64 => 1, TOP_UNTYPED => 2, _ => 0 } }

fn via_const_for(x: u64) -> i64 {
    match x { const for <C> in [ALL, NOT_ROAD] { C => 1, }, _ => 0 }
}

fn main() {
    print(classify(18446744073709551615), " ", classify(18446744073709551611), " ",
          classify(5), " ", classify(9223372036854775808), " ", classify(42));
    print(via_wrap(18446744073709551614), " ", via_wrap(18446744073709551615), " ", via_wrap(0));
    print(via_const_for(18446744073709551615), " ", via_const_for(18446744073709551611), " ",
          via_const_for(1));
    var big: u64 = 18446744073709551615;
    let r: u64& = big;
    print(match r { ALL => 1, _ => 0 });
}
