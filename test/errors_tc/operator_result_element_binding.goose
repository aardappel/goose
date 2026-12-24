// xfail: accepts-invalid
// error: binding r to a reference rooted at a temporary
// An operator's result lasts until the end of its statement (§§3.7, 9.2).
fn main() {
    let a = [1, 2];
    let r .= (-a)[0];
    print(r);
}
