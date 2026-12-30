// error: match pattern does not fit the scrutinee type u64
// A negative named constant does not fit a u64 scrutinee (§8.1).
const NEG: i64 = -1;

fn main() {
    let x: u64 = 18446744073709551615;
    print(match x { NEG => 1, _ => 2 });
}
