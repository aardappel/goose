// A reference held in a value is followed where print, str and format render
// the value (§3.7), and shows what the function rendering it has pushed or
// popped so far, whichever way that function names the array.
struct Held { r: i64[>..]&, n: i64 }
struct Maybe { r: i64[>..]&? }
struct Popped { r: i64[>..<]& }
enum Tree { Leaf { r: u8[>..]& }, Empty }

var log: i64[>..] = [1];

recursive fn param(p: i64[>..]&, n: i64) {
    let h = Held { p, n };
    if n > 0 { param(p, n - 1); }
    for i in 0..2 {
        p.push(i);
        print(h);
    }
}

fn main() {
    var g: i64[>..] = [7];
    param(g, 1);
    let ms: Maybe[2] = [Maybe { log }, Maybe { null }];
    recursive fn global(n: i64) {
        if n > 0 { global(n - 1); }
        log.push(n);
        print(ms[..]);
    }
    global(1);
    var u: u8[>..]   = "ab";
    var q: i64[>..<] = [1, 2, 3];
    let t = Tree.Leaf { u };
    let p = Popped { q };
    recursive fn captured(n: i64) {
        if n > 0 { captured(n - 1); }
        for i in 0..2 {
            u.push('c');
            let s = str(t);
            print(s);
            q.pop();
            var o: u8[>..] = [];
            o.format(p, i);
            q.push(9);
            print(o, p);
        }
    }
    captured(1);
}
