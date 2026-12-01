// all-levels
// Fills of thousands of elements whose bytes differ, each copied as a whole
// afterwards, as a global's initializer or an assignment does.
struct Big { values: i64[4096] }
var big = Big { values: [1; 4096] };
var wide: i64[4096] = [3; 4096];
var halves: i32[4096] = [0x10002; 4096];
var floats: f64[4096] = [1.5; 4096];
var small: i64[8] = [5; 8];
var looped: i64[4096] = [0; 4096];
fn main() {
    var local: i64[4096] = [0x100; 4096];
    var filled: i64[4096] = [0; 4096];
    for i in 4096 { filled[i] = 2; }
    looped = filled;
    print(big.values[0], " ", wide[4095], " ", halves[100], " ", floats[0], " ", small[7], " ",
          local[100], " ", looped[4095]);
    for i in 4096 {
        assert(big.values[i] == 1 && wide[i] == 3 && halves[i] == 0x10002 &&
               floats[i] == 1.5 && local[i] == 0x100 && looped[i] == 2);
    }
    print("large fixed fills: ok");
}
