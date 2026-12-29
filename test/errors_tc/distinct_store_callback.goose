// error: parameter out of shift is distinct, but a store during this call may make it share storage with tables
struct Table { values: const i64[:] }
root struct Tables { entries: Table[>..] = [] }

fn shift<F>(out: distinct i64[:], tables: Tables&) {
    F();
    par for &o, i in out { o = tables.entries[0].values[(i + 1) % out.len]; }
}

fn main() {
    var a: i64[>..] = [1, 2, 3, 4];
    var b: i64[>..] = [5, 6, 7, 8];
    var tables = Tables { .. };
    tables.entries.push(Table { values: b });
    shift(a, tables) {
        let saved = tables.entries[0].values;
        tables.entries[0].values = a;
        tables.entries[0].values = saved;
    }
}
