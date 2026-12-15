// The type of a cast ends at a `..` that follows it: the dots are the range
// or slice operator, never a variable mode (§3.5), which a cast cannot
// convert to (§6.3). That holds for a type the parser cannot see through,
// an alias or a generic parameter, and for an index type.
type Idx = i64;

var nodes: i64[>..];
type NodeId = u32 in nodes;

fn span<T>(a: i32, b: T) {
    for i in a as T..b { print(i); }
}

fn main() {
    let a: i32 = 1;
    let b: i64 = 4;
    for i in a as i64..b { print(i); }
    for i in a as Idx..b { print(i); }
    for i in a as! i64..b { print(i); }
    for i in a as u8 as i64..b { print(i); }
    span(a, b);

    let data = [10, 20, 30, 40, 50];
    let lo: u8  = 1;
    let hi: i16 = 4;
    print(data[lo as i64..hi as i64]);
    print(data[lo as Idx..]);
    print(data[..hi as Idx]);
    print(data[^hi as i64..^lo as i64]);

    nodes.push(7);
    nodes.push(8);
    nodes.push(9);
    for n in lo as NodeId..nodes.len { print(nodes[n]); }
    for n in lo as u32 in nodes..nodes.len { print(nodes[n]); }

    // The parenthesized form is the same range.
    for i in (a as i64)..b { print(i); }
}
