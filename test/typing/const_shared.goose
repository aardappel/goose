// The size depends on a shared initializer at each level.
let v0: u8 = 3;
let v1 = v0 + v0 + v0 + v0 + v0 + v0 + v0 + v0;
let v2 = v1 + v1 + v1 + v1 + v1 + v1 + v1 + v1;
let v3 = v2 + v2 + v2 + v2 + v2 + v2 + v2 + v2;
let v4 = v3 + v3 + v3 + v3 + v3 + v3 + v3 + v3;
let v5 = v4 + v4 + v4 + v4 + v4 + v4 + v4 + v4;
let v6 = v5 + v5 + v5 + v5 + v5 + v5 + v5 + v5;
let v7 = v6 + v6 + v6 + v6 + v6 + v6 + v6 + v6;
let v8 = v7 + v7 + v7 + v7 + v7 + v7 + v7 + v7;
let v9 = v8 + v8 + v8 + v8 + v8 + v8 + v8 + v8;
let v10 = v9 + v9 + v9 + v9 + v9 + v9 + v9 + v9;

fn main() {
    let xs: i64[v10 + 1] = [0];
    print(xs.len);
}
