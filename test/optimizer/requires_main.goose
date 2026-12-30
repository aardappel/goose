// The recursive call establishes the clause. Program startup does not.
var k = 0;
recursive fn main() requires k > 0 { // abort:keep
    print("running ", k);
    if k == 0 {
        k = 3;
        main(); // requires:met
    }
}
