// error: parameters tables and out of shift, which must stay distinct for the entire call
struct Table { values: const i64[:] }

fn shift(out: distinct i64[:], tables: Table[:]) {
    tables[0].values = out;
    par for &o, i in out { o = tables[0].values[(i + 1) % out.len]; }
}

fn main() {
    var a: i64[>..] = [1, 2, 3, 4];
    var b: i64[>..] = [5, 6, 7, 8];
    var tables: Table[>..] = [];
    tables.push(Table { values: b });
    shift(a, tables);
}
