// An enum whose variants have no payload is ordered, by its ordinals where
// it declares them and by declaration otherwise, and values<E>() lists its
// variants in that order (docs/design/dispatch_enums.md §7).
import std;

enum Plain { X, Y, Z }

enum Level(ordinal: u8) { Debug(10), Info(20), Warn(30), Error(40) }

// Ordinals that do not rise with the declaration: the order is C, A, B.
enum Mixed(ordinal: u64) {
    A(5) { fn below_c(m) -> bool { m < Mixed.C } },
    B(18446744073709551615),
    C(1),

    fn below_c(m) -> bool { m <= Mixed.C }
}

let all_levels = values<Level>();

fn lt(a: Plain&, b: Plain&) -> bool { a < b }
fn vge(a: Plain..&, b: Plain..&) -> bool { a >= b }

var g = Mixed.B;
fn set_g() -> Mixed { g = Mixed.C; Mixed.A }

fn main() {
    // Without ordinals: declaration order, in both modes and through references.
    let x = Plain.X;
    var z = Plain.Z;
    print(x < z, " ", z > x, " ", x <= x, " ", z >= x, " ", z < x);
    print(lt(x, z), " ", lt(z, x));
    let vy: Plain.. = Plain.Y;
    let vz: Plain.. = Plain.Z;
    print(vy < vz, " ", vz <= vy, " ", vge(vz, vy), " ", vge(vy, vz));

    // Ordinals that rise with the declaration.
    let threshold = Level.Warn;
    for l in values<Level>() {
        if l >= threshold { print(name_of(l), " ", l.ordinal) }
    }

    // Ordinals that do not, the largest a u64.
    print(Mixed.A < Mixed.B, " ", Mixed.C < Mixed.A, " ", Mixed.B > Mixed.C, " ",
          Mixed.A <= Mixed.A, " ", Mixed.A > Mixed.C);
    for m in values<Mixed>() { print(name_of(m), " ", m.ordinal) }
    print(values<Plain>().len, " ", values<Mixed>()[0], " ", all_levels[3]);

    // Against variant types, in a variant's own case and in the default.
    print(Mixed.A.below_c(), " ", Mixed.B.below_c(), " ", Mixed.C.below_c());

    // The stdlib's ordered functions.
    print(max(Level.Info, Level.Debug), " ", min(Mixed.B, Mixed.A), " ",
          clamp(Plain.Z, Plain.X, Plain.Y));
    var xs: Mixed[4] = [Mixed.B, Mixed.A, Mixed.C, Mixed.A];
    sort(xs[..]);
    for m in xs { print(name_of(m)) }
    let i, found = binary_search(values<Mixed>(), Mixed.A);
    print(i, " ", found);

    // The left operand is read before the right one runs.
    print(g < set_g(), " ", name_of(g));
    print(g < set_g(), " ", name_of(g));
}
