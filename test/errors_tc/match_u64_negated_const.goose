// error: match pattern does not fit the scrutinee type u64
// Negating a positive named constant yields a negative value that does not
// fit a u64 scrutinee (§8.1).
let ONE = 1;

fn main() {
    let x: u64 = 18446744073709551615;
    print(match x { -ONE => 1, _ => 2 });
}
