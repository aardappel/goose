// error: poke writes through a reference or slice held in what its parameter n is handed, into parameter ns
// A self-relative link in the iteration's element leads to another element
// of the array (§3.9, §11.3), which the function handed the element writes.
struct Node { v: i64, next: Node&<u32>? }

fn poke(n: Node&, v: i64) {
    let nx = n.next;
    if nx { nx.v = v; }
}

fn bump(ns: Node[:]) {
    par for i in ns.len { poke(ns[i], i + 1); }
}

fn main() {
    var ns: Node[>..] = [];
    for i in 4 { ns.push(Node { v: i, next: null }); }
    for i in 4 { ns[i].next .= ns[0]; }
    bump(ns);
    for &n in ns { print(n.v); }
}
