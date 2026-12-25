// xfail: accepts-invalid
// error: function value
// As function_name_statement, as the last expression of a block (§7.6).
fn f() { print("f"); }
fn main() {
    if true { f }
    print("end");
}
