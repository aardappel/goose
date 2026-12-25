// xfail: accepts-invalid
// error: function value
// As function_name_statement, for a function value a parameter names (§7.6).
fn twice<F>() {
    F();
    F;
}
fn main() { twice() { print("b") }; }
