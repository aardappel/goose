// A separator in either half of a tag name is legal in a Goose identifier.
enum A { B_g_C, End }
enum A_g_B { Start, C }

fn main() {
    print(A.B_g_C, " ", A_g_B.C);
}
