// xfail: accepts-invalid
// error: binding s to a slice rooted at a temporary
// An operator's result lasts until the end of its statement (§§3.7, 9.2).
fn main() {
    let a = [1, 2];
    let s = (a + a)[..];
    print(s);
}
