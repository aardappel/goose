// As valueless_pushed_block, for the element of `alloc_index` and `alloc_ref`
// (§§5.4, 7.3), and where a branch gives one.
struct Slot { n: i64 }
reusable var pool: Slot[>..] = [];
fn index() -> i64 { let i = pool.alloc_index(block { return 7; }); return i; }
fn ref() -> i64 { let r .= pool.alloc_ref(block { return 8; }); return r.n; }
fn branch(stop: bool) -> i64 {
    return pool.alloc_index(if stop { return 9; } else { Slot { n: 1 } });
}
fn main() {
    print(index(), " ", ref(), " ", branch(true), " ", pool.len);
    print(branch(false), " ", pool.len);
}
