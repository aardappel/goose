// error: parameter xs of set_table is distinct, but a store during this call may make it share storage with ys
struct Table { values: const i64[:] }
let defaults: i64[4] = [10; 4];

fn set_table(xs: distinct Table[:], ys: Table[:]) {
    ys[0].values = defaults;
}

fn main() {
    var a: i64[>..] = [1, 2, 3, 4];
    var b: i64[>..] = [5, 6, 7, 8];
    var xs: Table[>..] = [];
    var ys: Table[>..] = [];
    xs.push(Table { values: a });
    ys.push(Table { values: b });
    set_table(xs, ys);

    // Only the second caller supplies defaults through the first argument.
    var zs: Table[>..] = [];
    var ws: Table[>..] = [];
    zs.push(Table { values: defaults });
    ws.push(Table { values: b });
    set_table(zs, ws);
}
