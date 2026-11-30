// A loop reads its sequence's references again before every iteration (§6.5):
// a rebind that keeps the optional narrowed, or one the loop leaves after, is fine.
fn main() {
    var rows = [1, 2];
    var other = [3, 4];
    var seq: i64[2]&? = rows;
    if seq {
        for n in seq {
            print(n);
            seq .= other;
        }
        for n in seq {
            if n > 3 {
                seq .= null;
                break;
            }
            print(n);
        }
    }
    print(seq == null);
}
