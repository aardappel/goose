// all-levels: a defer runs between computing an exit value and assigning it.
var x = 7;
fn update<F>() { x = F(0); }

fn main() {
    x = if x == 7 { defer { print("if ", x); x = 2; } 42 } else { 0 };
    x = block { defer { print("block ", x); x = 3; } break 50; };
    x = loop { defer { print("loop ", x); x = 4; } break 60; };
    update() { defer { print("call ", x); x = 5; } 70 };
    print(x);
}
