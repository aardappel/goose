// The Goose standard library: `dictionary` (docs/stdlib.md).
// Open addressing with linear probing over a power-of-two slot array,
// hash(key) & mask, backward-shift deletion (no tombstones). Keys and
// values are fixed-size; strings are keyed as u8[:] slices into text the
// caller owns, or as inline u8[..k]. A user key type provides
// `fn hash(k: key) -> u64` (and `==`), in its own namespace or the global
// one: `key.hash()` looks in the key type's namespace first (spec §11.1).
// A reference value is an optional one, plain or `in pool`: new slots hold
// default<V>(), which a non-optional reference has none of. An enum value's is
// its first variant, so one like `None` goes before `Some { v: T }`.
//
// Each slot keeps a tag: 0 when the slot is unused, else the low 31 bits of
// the key's hash with bit 31 set. A probe compares keys only where the tags
// agree, and while the table has at most 2^31 slots the tag holds the home
// slot, so growth and removal never hash a key again (a larger table hashes
// the keys it moves). The table doubles in place at 2/3 load. A maximum load
// of 1/2 measured 9-16% faster on small tables, but 8% slower where growth
// dominates and up to 1.8 times slower on 150K entries, which no longer fit in
// the cache at twice the size; 3/4 was no faster anywhere. The tag, 3 bytes a
// slot more than a used flag, gains 18-57% with string keys and costs at most
// 3% with u32 ones.
//
// The slot array is grow-shrink so that growth can resize it in place
// through a reference (spec §5.2); as a consequence a reference obtained
// from get/get_or_insert, or a binder inside each, may not be in scope at
// the next insert, update, remove or clear (the checker says so).

import std;

struct dictionary_slot<K, V> { key: K, val: V, tag: u32 }
struct dictionary<K, V> { count: i64 = 0, slots: dictionary_slot<K, V>[>..<] = [] }

fn dict_tag(h: u64) -> u32 { (h as! u32) | 2147483648 }

// The slot holding key, or -1.
fn dict_probe<K, V>(d: dictionary<K, V>&, key: K) -> i64 {
    if d.count == 0 { return -1; }
    let h = key.hash();
    let tag = dict_tag(h);
    let mask = d.slots.len - 1;
    var i = (h & (mask as u64)) as i64;
    loop {
        let t = d.slots[i].tag;
        if t == tag {
            if d.slots[i].key == key { return i; }
        } else if t == 0 {
            return -1;
        }
        i = (i + 1) & mask;
    }
}

// The slot holding key, or else the unused slot where it goes, for a table
// that has one.
fn dict_slot<K, V>(d: dictionary<K, V>&, key: K, h: u64) -> i64 {
    let tag = dict_tag(h);
    let mask = d.slots.len - 1;
    var i = (h & (mask as u64)) as i64;
    loop {
        let t = d.slots[i].tag;
        if t == tag {
            if d.slots[i].key == key { return i; }
        } else if t == 0 {
            return i;
        }
        i = (i + 1) & mask;
    }
}

// Room for one more entry: the table starts at 8 slots and doubles at 2/3
// load. With its two calls dict_grow stays a function of its own rather than
// being inlined into each caller, which keeps the callers small, and the
// stack top that resize fills through stays in a register there
// (docs/implementation.md §6.10).
fn dict_room<K, V>(d: dictionary<K, V>&) {
    if d.slots.len == 0 {
        dict_grow(d, 8);
    } else if (d.count + 1) * 3 > d.slots.len * 2 {
        dict_grow(d, d.slots.len * 2);
    }
}

// Grows the table to cap slots, a power of two above its length, in place:
// the new slots start unused, and every entry is re-placed by a walk over the
// old slots in cyclic order from just after an unused one. Each entry then
// lands within a run of slots that have all been walked already, so no
// entry yet to be moved ever lies on a moved entry's probe path.
fn dict_grow<K, V>(d: dictionary<K, V>&, cap: i64) {
    let old = d.slots.len;
    d.slots.resize(cap, dictionary_slot<K, V> { default<K>(), default<V>(), 0 });
    if d.count == 0 { return; }
    let mask = cap - 1;
    var s = 0;
    while d.slots[s].tag != 0 { s += 1; }
    for k in 1..old {
        var p = s + k;
        if p >= old { p -= old; }
        let t = d.slots[p].tag;
        if t != 0 {
            var q = (t as i64) & mask;
            if mask >= 2147483648 { q = (d.slots[p].key.hash() & (mask as u64)) as i64; }
            let e = d.slots[p];
            d.slots[p].tag = 0;
            while d.slots[q].tag != 0 { q = (q + 1) & mask; }
            d.slots[q] = e;
        }
    }
}

// A reference to the value for key, or null.
fn get<K, V>(d: dictionary<K, V>&, key: K) -> V? {
    let i = dict_probe(d, key);
    if i < 0 { return null; }
    return d.slots[i].val;
}

fn contains<K, V>(d: dictionary<K, V>&, key: K) -> bool { dict_probe(d, key) >= 0 }

// Sets key to val; true if the key was new. Like get_or_insert and update,
// it makes room for the key before the one walk that finds it or the unused
// slot where it goes.
fn insert<K, V>(d: dictionary<K, V>&, key: K, val: V) -> bool {
    dict_room(d);
    let h = key.hash();
    let i = dict_slot(d, key, h);
    if d.slots[i].tag != 0 {
        // The whole slot, since `=` into a reference V would write its
        // pointee (§3.8); the stored key stays.
        d.slots[i] = dictionary_slot<K, V> { d.slots[i].key, val, d.slots[i].tag };
        return false;
    }
    d.slots[i] = dictionary_slot<K, V> { key, val, dict_tag(h) };
    d.count += 1;
    return true;
}

// The value for key, inserted as v0 first if absent.
fn get_or_insert<K, V>(d: dictionary<K, V>&, key: K, v0: V) -> V& {
    dict_room(d);
    let h = key.hash();
    let i = dict_slot(d, key, h);
    if d.slots[i].tag == 0 {
        d.slots[i] = dictionary_slot<K, V> { key, v0, dict_tag(h) };
        d.count += 1;
    }
    return d.slots[i].val;
}

// F(val&) on the value for key, inserted as v0 first if absent.
fn update<K, V, F>(d: dictionary<K, V>&, key: K, v0: V) {
    dict_room(d);
    let h = key.hash();
    let i = dict_slot(d, key, h);
    if d.slots[i].tag == 0 {
        d.slots[i] = dictionary_slot<K, V> { key, v0, dict_tag(h) };
        d.count += 1;
    }
    F(&d.slots[i].val);
}

// Removes key; true if it was there.
fn remove<K, V>(d: dictionary<K, V>&, key: K) -> bool {
    var i = dict_probe(d, key);
    if i < 0 { return false; }
    let mask = d.slots.len - 1;
    var j = i;
    loop {
        j = (j + 1) & mask;
        let t = d.slots[j].tag;
        if t == 0 { break; }
        var h = (t as i64) & mask;
        if mask >= 2147483648 { h = (d.slots[j].key.hash() & (mask as u64)) as i64; }
        // An entry whose home is not in the cyclic range (i, j] can move up
        // into the hole without leaving its probe sequence.
        if ((j - h) & mask) >= ((j - i) & mask) {
            d.slots[i] = d.slots[j];
            i = j;
        }
    }
    d.slots[i] = dictionary_slot<K, V> { default<K>(), default<V>(), 0 };
    d.count -= 1;
    return true;
}

fn clear<K, V>(d: dictionary<K, V>&) {
    for &s in d.slots { s.tag = 0; }
    d.count = 0;
}

// Room for n entries without growing.
fn reserve<K, V>(d: dictionary<K, V>&, n: i64) {
    let need = max(next_pow2((n * 3 + 1) / 2), 8);
    if need > d.slots.len { dict_grow(d, need); }
}

// F(key, val&) for every entry, in no particular order.
fn each<K, V, F>(d: dictionary<K, V>&) {
    for &s in d.slots { if s.tag != 0 { F(s.key, &s.val); } }
}

// Own byte-string keys and assign each distinct spelling a dense integer ID.
// The dictionary borrows keys only from this grow-only arena, never from the
// caller's input. ends[id] is the exclusive end of the corresponding spelling;
// storing only ends also handles empty keys. Treat all fields as bookkeeping.
root struct string_interner {
    bytes: u8[>..]                      = [],
    ends:  i64[>..]                     = [],
    index: dictionary<const u8[:], i64> = dictionary<const u8[:], i64> {},
}

// IDs are local to this owner and are never recycled in its lifetime.
fn count(p: string_interner&) -> i64 { p.ends.len }

// The ID for s, or -1 without inserting it.
fn lookup(p: string_interner&, s: const u8[:]) -> i64 {
    let id = p.index.get(s);
    if id { return id; }
    return -1;
}

// Assign an ID on the first insertion only; s need not outlive this call.
fn intern(p: string_interner&, s: const u8[:]) -> i64 {
    let old = p.lookup(s);
    if old >= 0 { return old; }
    let start = p.bytes.len;
    p.bytes.append(s);
    let id = p.ends.len;
    p.ends.push(p.bytes.len);
    p.index.insert(p.bytes[start..], id);
    return id;
}

// A read-only spelling, valid across later calls to intern on this owner.
fn resolve(p: string_interner&, id: i64) -> const u8[:] {
    if id < 0 || id >= p.ends.len { abort("string_interner.resolve: invalid symbol ID"); }
    let start = if id == 0 { 0 } else { p.ends[id - 1] };
    return p.bytes[start..p.ends[id]];
}
