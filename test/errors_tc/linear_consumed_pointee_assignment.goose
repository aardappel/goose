// error: h was consumed at
var nums: i64[>..] = [];
trusted fn acquire() -> linear i64& { return nums.push(1); }
trusted fn release(h: linear i64&) {}

fn main() {
    var h = acquire();
    release(h);
    h = 4;
}
