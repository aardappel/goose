// error: match pattern does not fit the scrutinee type u64
// An annotated `i64` global initialized with `~0` has the fixed signed value
// -1 (§6.1) and does not adapt to u64 in a match pattern (§8.1).
const ALL_I64: i64 = ~0;

fn main() {
    let x: u64 = 18446744073709551615;
    print(match x { ALL_I64 => 1, _ => 2 });
}
