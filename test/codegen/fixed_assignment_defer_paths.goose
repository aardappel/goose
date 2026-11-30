// all-levels: an inlined body's defer reads the destination before the caller assigns it (§§6.6, 7.3).
struct Small { value: i64 }
struct Big { values: i64[4096] }
var slot = Small { value: 7 };
var big = Big { values: [0; 4096] };

fn plain() -> Small {
    defer { print("plain ", slot.value); }
    return Small { value: 43 };
}

inline fn picked(c: bool) -> Small {
    defer { print("picked ", slot.value); }
    if c { return Small { value: 44 }; }
    return Small { value: 45 };
}

inline fn grown() -> Big {
    defer { print("big ", big.values[4095]); }
    var b = Big { values: [0; 4096] };
    b.values[4095] = 2;
    return b;
}

fn through(s: Small&) { s = picked(false); }

fn main() {
    slot = plain();
    slot = picked(true);
    through(slot);
    big.values[4095] = 1;
    big = grown();
    print(slot.value, " ", big.values[4095]);
}
