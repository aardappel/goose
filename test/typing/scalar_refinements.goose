// Scalar refinement types. A `where` predicate is checked at compile
// time on constant values bound to the alias; the layout and runtime
// representation stay exactly the base scalar's.
type Month = u8 where self >= 1 && self <= 12;
type Even = i32 where self % 2 == 0;
type SmallMonth = Month where self <= 6;
type Ratio = f64 where self >= 0.0 && self <= 1.0;
type Flag = bool where self;

fn quarter(m: Month) -> u8 {
    return m;
}

fn take_small(s: SmallMonth) -> u8 {
    return s;
}

fn main() {
    let m: Month = 12;
    var n: Month = 1;
    n = 8;
    let even: Even = -4;
    let small: SmallMonth = 6;
    let ratio: Ratio = 0.5;
    let flag: Flag = true;
    print(quarter(m), " ", quarter(5), " ", n, " ", even, " ", take_small(small),
          " ", ratio, " ", flag);
}
