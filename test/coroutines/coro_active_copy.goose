// runtime-debug all-levels
coro fn tick() {
    if !taken {
        taken = true;
        snapshot = f;
    }
    yield;
}
var taken = false;
var f: tick = tick {};
var snapshot: tick = tick {};
fn main() {
    print(resume(f));
    print(resume(snapshot));
}
