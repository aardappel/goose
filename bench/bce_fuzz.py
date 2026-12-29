#!/usr/bin/env python3
"""Differential fuzzing of bounds-check elimination: random programs built
from the loop shapes the pass proves (two indices walking towards each
other, lookaheads, branch-free partitions, min/max windows, `i + c <= len`
steps, chunks of `len / k`, `a..a + n` windows, scanners slicing
`start..pos`, ranges from `i + 1`, inclusive range ends, searches returning
an index or -1, doubling merge passes, helpers with early returns, push
loops a `continue` in a block may cut short, cursors moved before a break,
if-values as indices, multiples and quotients of an index against those of a
length, stride loops from a start above zero, masked probes, nonzero guards,
whole-struct stores through element references, pops under a length
guard, indices bounded by compound assignments, indices read out of const
tables, assertions with short-circuited divisors, guards kept across helpers
that grow, shrink or replace an array of a struct or two arrays that may be
one, counted pushes of values that change arrays themselves, what a loop that
counts and collects leaves behind), each with random off-by-one
mutations that make some of them unsafe. A quarter of the programs instead
index global arrays with ids typed by them (`named`), through references that
may be the array named, another one, or either. Another part has functions with
random `ensures` clauses (`promises`), of which those that the compiler proves are
kept, and asserts them wherever the function is called. Another part divides,
fills, empties, moves, asserts and aborts under guards that may be too weak
(`aborting`). Every program runs through the JIT
with the pass on and off; a check the pass wrongly elides turns an abort into
a read past the end, so the two runs differ. Where the pass finds that a check
can only fail it is an error, and the other run has to abort or not get to
that line. Programs that differ are kept.

  python bench/bce_fuzz.py [--exe build/Release/goose.exe] [--seed 1] [--count 200]
"""

import argparse
import os
import random
import re
import subprocess
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def shape(r, a, n):
    """One loop shape over array `a` (lines of Goose); n makes names unique."""
    def pick(*xs):
        return r.choice(xs)
    i, j, lt, s, e, w = f"i{n}", f"j{n}", f"lt{n}", f"s{n}", f"e{n}", f"w{n}"
    off = pick(0, 0, 0, 1, -1)
    off2 = pick(0, 0, 0, 1, -1, 2)
    k = r.randint(0, 4)
    kind = r.randint(0, 26)
    if r.random() < 0.25:
        return helpers(r, a, n, k)
    if r.random() < 0.15:
        return tally(r, a, n)
    if kind == 0:   # two indices towards each other
        return [f"var {i} = {max(0, off)};", f"var {j} = {a}.len - {1 - off2 if off2 <= 1 else 0};",
                f"while {i} {pick('<', '<', '<=')} {j} {{",
                f"    acc += {a}[{i}] * 3 + {a}[{j}];", f"    {i}++;", f"    {j}--;", "}"]
    if kind == 1:   # lookahead
        return [f"var {i} = 0;", f"while {i} < {a}.len {{",
                f"    if {a}[{i}] > 4 && {i} + {1 + max(0, off)} {pick('<', '<', '<=')} {a}.len"
                f" && {a}[{i} + 1] > 2 {{ acc += {a}[{i} + 1]; {i} += 2; continue; }}",
                f"    {i}++;", "}"]
    if kind == 2:   # branch-free partition
        return [f"var {lt} = {max(0, off)};", f"for {i} in {a}.len{' - 1' if off2 == 1 else ''} {{",
                f"    let x{n} = {a}[{i}];", f"    acc += {a}[{lt}];",
                f"    {lt} += if x{n} < {k + 2} {{ 1 }} else {{ {pick(0, 0, 1)} }};", "}",
                f"if {lt} < {a}.len {{ acc += {a}[{lt}]; }}"]
    if kind == 3:   # min/max window
        return [f"for {i} in {a}.len {{", f"    let {s} = max({i} - {k}, {pick(0, 0, -1)});",
                f"    let {e} = min({i} + {k} + 1, {a}.len{' + 1' if off == 1 else ''});",
                f"    for {j} in {s}..{e} {{ acc += {a}[{j}]; }}", "}"]
    if kind == 4:   # i + c <= len steps
        return [f"var {i} = 0;", f"while {i} + {3 + off} <= {a}.len {{",
                f"    acc += {a}[{i}] + {a}[{i} + 1] * 2 + {a}[{i} + 2] * 4;",
                f"    {i} += {pick(3, 3, 2, 1)};", "}"]
    if kind == 5:   # chunks of len / c
        c = pick(2, 3, 4)
        return [f"for {i} in {a}.len / {c + (1 if off == -1 else 0)} {{",
                f"    for {j} in {c + (1 if off == 1 else 0)} {{ acc += {a}[{i} * {c} + {j}]; }}", "}"]
    if kind == 6:   # window a..a + n
        return [f"if {k} <= {a}.len {{", f"    let {w} = {a}[{pick(0, 0, 1)}..{pick(0, 0, 1)} + {k}];",
                f"    for {j} in {k + off} {{ acc += {w}[{j}]; }}", "}"]
    if kind == 7:   # scanner slicing start..pos
        return [f"var {i} = 0;", f"while {i} < {a}.len {{", f"    let {s} = {i};",
                f"    while {i} < {a}.len && {a}[{i}] != {k} {{ {i}++; }}",
                f"    acc += {a}[{s}..{i}{' + 1' if off == 1 else ''}].len;",
                f"    if {i} < {a}.len {{ {i}++; }}", "}"]
    if kind == 8:   # range from i + 1
        return [f"for {i} in {a}.len {{",
                f"    for {j} in {i} + {1 + off}..{a}.len {{ acc += {a}[{j}] * {a}[{i}]; }}", "}"]
    if kind == 9:   # inclusive range end
        return [f"if {a}.len > 0 {{", f"    let {e} = {a}.len - {1 - max(-1, min(off, 1))};",
                f"    for {j} in {pick(0, 1)}..{e} + 1 {{ acc += {a}[{j}]; }}", "}"]
    if kind == 10:  # search (often for the last element), then index
        v = pick(str(k), f"{a}[{a}.len - 1]")
        return [f"if {a}.len > 0 {{", f"    let {e} = find({a}, {v});",
                f"    if {e} >= {pick(0, 0, -1)} {{ acc += {a}[{e}{' + 1' if off == 1 else ''}]; }}", "}"]
    if kind == 12:  # a helper with early returns
        return [f"if {a}.len > 0 {{",
                f"    acc += {a}[clampi({k} + {off}, {pick(0, 0, -1)}, {a}.len - 1 + {max(0, off2)})];", "}"]
    if kind == 13:  # a push loop whose iterations a continue in a block may skip
        return [f"var q{n}: i64[>..] = [];",
                f"for {i} in {a}.len {{", f"    block {{ if {a}[{i}] > {k + 2} {{ continue; }} }}",
                f"    q{n}.push({a}[{i}]);", "}",
                f"if {a}.len > 0 {{ acc += q{n}[{pick(f'q{n}.len - 1', f'{a}.len - 1', f'q{n}.len - 1')}]; }}"]
    if kind == 14:  # a loop left through a break that moved the cursor
        return [f"var {i} = 0;", "loop {",
                f"    if {i} >= {a}.len {{ {i} += {max(0, off)}; break; }}", f"    {i}++;", "}",
                f"if {i} > 0 {{ acc += {a}[{i} - 1]; }}"]
    if kind == 15:  # an if's value as the index
        return [f"if {a}.len > 0 {{",
                f"    let {e} = if {a}[0] > {k} {{ {a}.len - 1 }} else {{ {max(0, off)} + {pick(0, 0, 1)} }};",
                f"    acc += {a}[{e}];", "}"]
    if kind == 16:  # multiples of the index against a multiple of the length
        c = pick(2, 3, 4)
        return [f"var r{n}: i64[>..] = [];", f"r{n}.resize({c} * {a}.len{pick('', '', ' - 1', ' + 1')}, 1);",
                f"for {i} in {a}.len {{",
                f"    for {j} in {c + max(0, off)} {{ acc += r{n}[{pick(f'{i} * {c}', f'{c} * {i}')} + {j}]; }}",
                f"    let {w} = r{n}[{c} * {i}..{c} * {i} + {c + max(0, off2 - 1)}];",
                f"    acc += {w}[{c - 1 + max(0, off)}] + r{n}[({i} + 1) * {c} - {1 - max(-1, min(off, 1))}];", "}"]
    if kind == 17:  # quotients of the index against a rounded-up quotient length
        sh = pick(1, 2, 3, 5)
        return [f"var f{n}: i64[>..] = [];",
                f"f{n}.resize(({a}.len + {(1 << sh) - pick(1, 1, 1, 2)}) >> {sh}, 1);",
                f"for {i} in {a}.len{' + 1' if off == 1 else ''} {{",
                f"    acc += f{n}[{i} >> {sh}];", f"    var {j} = {i} << 1;",
                f"    while {j} {pick('<', '<', '<=')} {a}.len {{ acc += f{n}[{j} >> {sh}]; {j} += {i} + 1; }}", "}"]
    if kind == 18:  # a stride loop from a start above zero
        c = pick(2, 3, 4)
        return [f"var {j} = {pick(1, 2, 3, 0, -1)};",
                f"while {j} + {c + min(0, off)} <= {a}.len {{",
                f"    acc += {a}[{j}] + {a}[{j} + {c - 1}];", f"    {j} += {c};", "}"]
    if kind == 19:  # an open-addressing probe under a mask
        return [f"if {a}.len {pick('!=', '!=', '>=')} 0 {{",
                f"    let m{n} = {a}.len{pick(' - 1', ' - 1', ' * 2 - 1', '')};",
                f"    var {i} = {k} & m{n};",
                f"    for {j} in 3 {{ acc += {a}[{i}]; {i} = ({i} + {pick(1, 1, 3)}) & m{n}; }}", "}"]
    if kind == 20:  # a nonzero guard before an index below
        return [f"for {i} in {a}.len {{", f"    if {i} != {pick(0, 0, 1)} {{ acc += {a}[{i} - 1]; }}", "}",
                f"if {a}.len != {pick(0, 0, 1)} {{ acc += {a}[{a}.len - 1] + {a}[0]; }}"]
    if kind == 21:  # whole-struct stores through element references
        return [f"var q{n}: Pt[>..] = [];", f"for {i} in {a}.len {{ q{n}.push(Pt {{ x: {a}[{i}], y: {i} }}); }}",
                f"for &p{n}, {i} in q{n} {{",
                f"    p{n} = Pt {{ x: p{n}.y, y: p{n}.x }};",
                f"    acc += {a}[{i}{' + 1' if off == 1 else ''}] + p{n}.x;", "}"]
    if kind == 22:  # pops under a length guard, from a stack or a limited array
        st = f"st{n}"
        decl = pick(f"var {st}: i64[>..] = [];", f"var {st}: i64[..] = [..24];")
        return [decl, f"for {i} in {a}.len {{ {st}.push({a}[{i}]); }}",
                f"while {st}.len {pick('>', '!=', '>=')} {pick(0, 0, 1, -1)} {{ acc += {st}.pop(); }}",
                f"for {i} in {k} {{ {st}.push({i}); }}",
                f"if {st}.len {pick('>=', '>=', '>')} {pick(2, 2, 1)} {{ acc += {st}.pop() * 3 + {st}.pop(); }}",
                f"if {st}.len != 0 {{ {st}.pop(); acc += {st}.len; }}"]
    if kind == 23:  # an index a compound assignment bounds, into the 8-entry table
        m = f"m{n}"
        step = pick([f"{m} &= {pick(7, 7, 7, 15, 8)};"], [f"{m} %= {pick(8, 8, 9, 4)};"],
                    [f"{m} >>= {pick(1, 2)};", f"{m} &= {pick(7, 7, 9)};"],
                    [f"{m} &= 3;", f"{m} *= {pick(2, 2, 3)};"],
                    [f"{m} &= 3;", f"{m} <<= {pick(1, 1, 2)};"],
                    [f"{m} &= 31;", f"{m} /= {pick(4, 4, 3, 5)};"],
                    [f"{m} &= 7;", f"{m} {pick('+=', '-=')} {pick(0, 0, 1)};"],
                    [f"{m} %= 4;", f"{m} *= 2;", f"{m} += {pick(0, 1, 2)};"])
        return [f"for {i} in {a}.len {{",
                f"    var {m} = {a}[{i}] * {pick(1, 3, 1000003, -7)} - {pick(0, 4, 4000)};"] + \
               ["    " + l for l in step] + [f"    acc += CT[{m}];", "}"]
    if kind == 24:  # an index read out of a const table, into a const table
        x = f"({a}[{i}] {pick('& 7', '& 7', '% 8', '& 15')})"
        inner = pick(f"CT[{x}]", f"CT[{x}] + {pick(0, 1, -1)}", f"CN[{a}[{i}] & 3] + {pick(2, 2, 1, 3)}",
                     f"(CT[{x}] + CN[{i} & 3]) & 7")
        outer = pick(f"CT[{inner}]", f"CS[CT[{x}] * 2 + CT[({i} + 1) & 7]{pick('', '', ' + 1', ' + 2')}]",
                     f"CS[CT[{inner}] + CT[{x}]]")
        return [f"for {i} in {a}.len {{", f"    acc += {outer};", "}"]
    if kind == 25:  # a table's value moved by compound assignments, then an index
        t = f"t{n}"
        return [f"for {i} in {a}.len {{", f"    var {t} = CT[{a}[{i}] & 7];",
                f"    {t} *= {pick(2, 2, 3)};", f"    {t} {pick('+=', '-=')} {pick(0, 1, 1)};",
                f"    if {a}[{i}] > 4 {{ {t} &= {pick(7, 15)}; }}",
                f"    acc += CS[{t}];", "}"]
    if kind == 26:  # a skipped remainder gives no lower bound on the divisor
        d = f"d{n}"
        return [f"let {d} = {a}.len / {k + 1};",
                f"assert({d} == 0 || {k} % {d} < {d});",
                f"assert({d} {pick('!=', '>=')} 0);", f"acc += {d};"]
    return [f"var {w} = 1;", f"while {w} < {a}.len {{", f"    var {i} = 0;",   # doubling passes
            f"    while {i} < {a}.len {{", f"        let {s} = min({i} + {w}, {a}.len);",
            f"        if {s} > {i} {{ acc += {a}[{s} - 1]; }}",
            f"        acc += {a}[min({i} + {w}{' + 1' if off == 1 else ''}, {a}.len - 1)];",
            f"        {i} += 2 * {w};", "    }", f"    {w} *= 2;", "}"]


def tally(r, a, n):
    """A `for` loop that counts and collects, and what is guessed of both after it."""
    def pick(*xs):
        return r.choice(xs)
    c, out, i, x = f"c{n}", f"out{n}", f"i{n}", f"x{n}"
    start = pick(0, 0, 0, 1, 3, -2)
    kind = pick("i64", "i64", "i64", "i32", "i8", "u8")
    before = pick(0, 0, 1, 2)
    fast = kind in ("i8", "u8") and r.random() < 0.3   # starts so far up that it wraps
    if fast:
        start = {"i8": 124, "u8": 252}[kind]
    elif kind == "u8":
        start = max(start, 0)
    push_again = f"{out}.push(7);"
    step = [f"{c}++;", f"{c} += 1;", f"{c} += if {x} > 3 {{ 1 }} else {{ 0 }};", f"if {x} > {r.randint(0, 9)} {{ {c}++; }}"]
    push = [f"{out}.push({x});", f"if {x} > {r.randint(0, 9)} {{ {out}.push({i}); }}",
            f"if {x} > {r.randint(0, 9)} {{ {out}.push({i}); }} else {{ {out}.push(0); {pick('', push_again)} }}",
            f"{out}.push(block {{ {pick('', push_again)} {x} }});",
            f"match {x} % 3 {{ 0 => {{ {out}.push(0); }}, 1 => {{ {out}.push(1); {c}++; }}, _ => {{}} }}"]
    grow = f"if own{n}.len < 14 {{ own{n}.{pick('push(1)', 'push(1)', 'pop()')}; }}"
    other = [grow, grow, f"if {x} == {r.randint(0, 9)} {{ continue; }}", f"if {x} == {r.randint(0, 9)} {{ break; }}",
             f"acc += {x};", f"if {out}.len > 0 {{ acc += {out}[{out}.len - 1]; }}",
             f"if {out}.len > {r.randint(0, 4)} {{ {out}.pop(); }}", f"{out}.append({a}[..min(2, {a}.len)]);",
             f"for j in {r.randint(0, 2)} {{ {pick(step[0], push[0])} }}", f"{c} = {pick(0, start)};", f"{c}--;",
             f"if {x} > 8 {{ {out}.clear(); }}", f"defer {{ {pick(step[0], push[0])} }}"]
    body = r.sample(step, pick(0, 1, 1, 2)) + r.sample(push, pick(0, 1, 1, 2)) + \
        r.sample(other, pick(0, 0, 0, 1, 1, 2))
    r.shuffle(body)
    lo, hi = pick(0, 0, 1, 2), f"min({r.randint(0, 12)}, {a}.len)"
    head, times = pick((f"for {x}, {i} in {a} {{", f"{a}.len"), (f"for {x}, {i} in {a} {{", f"{a}.len"),
                       (f"for {i} in {a}.len {{ let {x} = {a}[{i}];", f"{a}.len"),
                       (f"for {i} in {lo}..{hi} {{ let {x} = {a}[{i}];", f"max(0, {hi} - {lo})"),
                       (f"for {i} in {lo}..{hi} {{ let {x} = {a}[{i}];", hi),
                       (f"for {x}, {i} in own{n} {{", f"own{n}.len"), (f"for {x}, {i} in own{n} {{", f"own{n}.len"),
                       (f"for {i} in {a}.len - 4 {{ let {x} = {a}[{i}];", f"{a}.len - 4"),
                       (f"for {i} in 5 {{ let {x} = {i} * 2;", "5"))
    off = pick(0, 0, 0, 0, -1, 1)
    guesses = [f"assert({c} as i64 <= {start} + {times} + {off});", f"assert({c} as i64 >= {start} + {off});",
               f"assert({out}.len <= {before} + {times} + {off});", f"assert({out}.len == {before} + {times} + {off});",
               f"assert({out}.len >= {before} + {off});", f"if {c} > 0 {{\n acc += {a}[{c} - 1]; }}",
               f"if {out}.len > 0 {{\n acc += {a}[{out}.len - {pick(1, 1, 2)}]; }}"]
    return [f"var {c}: {kind} = {start};",
            f"var {out}: i64[>..<] = [{', '.join('0' * before)}];",
            f"var own{n}: i64[>..<] = [];", f"own{n}.append({a});", head,
            *("    " + l for l in body), "}", *r.sample(guesses, pick(1, 2, 3)), f"acc += {out}.len + {c};"]


def helpers(r, a, n, k):
    """Accesses whose guard comes before a call that may change the length."""
    def pick(*xs):
        return r.choice(xs)
    w, i, s = f"w{n}", f"i{n}", f"s{n}"
    f = pick("a", "a", "b")
    out = [f"var {w} = W {{ a: [], b: [], n: {k} }};",
           f"for x{n} in {pick(2, 5, 8)} {{ {w}.a.push(x{n}); {w}.b.push(x{n} * 3); }}"]
    ref = pick(w, w, f"r{n}")
    if ref != w:
        out.append(f"let {ref} = &{w};")

    def op():
        return pick(f"grow({ref}, {pick(0, 1, k)});", f"grow({ref}, 1);", f"grow_b({ref});",
                    f"shrink({ref});", f"shrink_b({ref});", f"grow_shrink({ref});",
                    f"both({w}.a, {w}.b);", f"both({w}.b, {w}.a);", f"both({w}.{f}, {w}.{f});",
                    f"twice({w}.{f}, 1);",
                    f"swap({ref});", f"gw_grow(); {w}.n += gw.a.len;", f"gw_shrink();")

    def value():
        return pick("1", f"next({ref})", f"drop({ref})", f"next_b({ref})", f"{w}.a.len",
                    f"{w}.b.len")
    what = r.randint(0, 6)
    if what == 0:
        out += [f"let {i} = {pick(k, f'{a}.len')};",
                f"if {i} < {w}.{f}.len {{ {op()} acc += {ref}.{f}[{i}]; }}"]
    elif what == 1:
        out += [f"for {i} in {w}.{f}.len {{", f"    acc += {w}.{f}[{i}];", f"    {op()}", "}"]
    elif what == 2:
        out += [f"let {i} = {w}.{f}.len;", op(),
                f"for {s} in {i} {{ acc += {ref}.{f}[{s}]; }}"]
    elif what == 3:
        out += [f"let {i} = {w}.{f}.len;",
                f"for q{n} in {k + 1} {{ {w}.{f}.push({value()}); }}",
                f"acc += {w}.{f}[{i} + {k + pick(0, 0, 0, 1)}];"]
    elif what == 4:
        out += [f"if gw.{f}.len > {k} {{ {pick('gw_grow();', 'gw_shrink();', op())} "
                f"acc += gw.{f}[{k}]; }}"]
    elif what == 5:   # another array as long as this one was
        out += [f"var c{n}: i64[>..] = [];", f"c{n}.resize({w}.{f}.len, 1);", op(),
                f"for {i} in {ref}.{f}.len {{ acc += c{n}[{i}]; }}"]
    else:
        out += [f"if {w}.{f}.len >= {k + 1} {{ {op()} let {s} = {ref}.{f}[..{k + 1}]; "
                f"acc += {s}[{k}]; {op()} acc += {s}.len; }}"]
    out.append(f"acc += {w}.a.len * 7 + {w}.b.len;")
    return out


HELPERS = """root struct W { a: i64[>..], b: i64[>..], n: i64 }
var gw = W { a: [1, 2, 3, 4], b: [5, 6, 7], n: 0 };
fn grow(w: W&, k: i64) { for i in k { w.a.push(i + w.n); } }
fn grow_b(w: W&) { w.b.push(w.n); }
fn shrink(w: W&) { if w.a.len > 0 { w.a.pop(); } }
fn shrink_b(w: W&) { if w.b.len > 0 { w.b.pop(); } }
fn grow_shrink(w: W&) { grow(w, 1); shrink(w); shrink(w); }
fn swap(w: W&) { let t = w.b.len; w.b.clear(); for i in t / 2 { w.b.push(i); } }
fn both(x: i64[>..]&, y: i64[>..]&) { x.push(y.len); if y.len > 1 { y.pop(); } }
fn twice(x: i64[>..]&, k: i64) { x.push(k); x.push(k + 1); }
fn next(w: W&) -> i64 { w.a.push(3); return w.a.len; }
fn next_b(w: W&) -> i64 { w.b.push(3); return w.b.len; }
fn drop(w: W&) -> i64 { if w.a.len > 0 { return w.a.pop(); } return -1; }
fn gw_grow() { gw.a.push(gw.b.len); gw.b.push(1); }
fn gw_shrink() { if gw.a.len > 1 { gw.a.pop(); } if gw.b.len > 1 { gw.b.pop(); } }"""


def named(r):
    """Ids of two root owners' arrays and of two plain ones, all of different
    lengths, indexing what references name that functions, aliases, nested
    functions and function values pass on."""
    def pick(*xs):
        return r.choice(xs)
    nfn = r.randint(2, 4)
    mixing = r.random() < 0.5   # Whether calls swap the owners and the arrays.

    def body(f, n):
        """Statements of function f, whose references are in scope."""
        own, arr, out = ["c", "d"], ["xs", "ys"], []

        def owner():
            return pick(*own, *own, "oa", "ob")

        def array():
            return pick(*arr, *arr, "pa", "pb", f"{owner()}.v")

        def read():
            i = pick("ia", "ia", "ib", "ip", "iq")
            o = {"ia": "c", "ib": "d", "ip": "xs", "iq": "ys"}[i]
            if r.random() < 0.1:
                o = pick(*own) if i in ("ia", "ib") else pick(*arr)
            return f"acc += {o}{'.v' if i in ('ia', 'ib') else ''}[{i}];"

        for k in range(r.randint(2, 5)):
            what = pick(r.randint(0, 11), r.randint(0, 11), 9, 11)
            if what < 5:
                out.append(read())
            elif what == 5:
                e = f"e{n}_{k}"
                x, y = owner(), owner()
                out.append(f"let {e}: Own& = {pick(x, x, f'if k % 2 == 0 {{ {x} }} else {{ {y} }}')};")
                own.append(e)
                if x == y or r.random() < 0.3:
                    out.append(f"acc += {e}.v[{'ia' if x in ('c', 'oa') else 'ib'}];")
            elif what == 6:
                e = f"z{n}_{k}"
                out.append(f"let {e}: i64[>..]& = {array()};")
                arr.append(e)
            elif what == 7:
                out.append(f"{array()}.push(k);")
            elif what == 8:   # A length read under one name, an index under another.
                out.append(f"if k < {array()}.len {{ acc += {array()}[k]; }}")
            elif what == 9:
                g = f"g{n}_{k}"
                out += [f"recursive fn {g}(ia: Ia, ib: Ib, ip: Ip, iq: Iq, m: i64) -> i64 {{",
                        "    var acc = 0;",
                        f"    if m > 0 {{ return {g}(ia, ib, ip, iq, m - 1) + {g}(ia, ib, ip, iq, m - 2); }}",
                        "    " + read(), "    " + read(), "    return acc;", "}",
                        f"acc += {g}(ia, ib, ip, iq, {pick(0, 1, 2)});"]
            elif what == 10:
                out.append(f"acc += with({owner()}) {{ o => o.v[{pick('ia', 'ib')}] + k }};")
            elif f + 1 < nfn:
                out.append(call(r.randint(f + 1, nfn - 1), own, arr, "k"))
        return out

    def call(g, own, arr, k):
        c, d, x, y = own[0], own[1], arr[0], arr[1]
        if mixing and r.random() < 0.4:
            c, d = pick((d, c), (c, c), (d, d), (pick(*own), pick(*own)))
        if mixing and r.random() < 0.4:
            x, y = pick((y, x), (x, x), (y, y), (pick(*arr), pick(*arr)))
        return f"acc += f{g}({c}, {d}, {x}, {y}, ia, ib, ip, iq, {k});"

    lines = ["root struct Own { v: i64[>..] = [], n: i64 = 0 }",
             "var oa = Own { .. };", "var ob = Own { .. };",
             "var pa: i64[>..] = [];", "var pb: i64[>..] = [];", "var picks: i64[>..] = [];",
             "type Ia = u32 in oa.v;", "type Ib = u32 in ob.v;",
             "type Ip = u32 in pa;", "type Iq = u32 in pb;",
             "inline fn with<F>(o: Own&) -> i64 { return F(o); }"]
    for f in range(nfn):
        lines += [f"{pick('', '', 'inline ', 'recursive ')}fn f{f}(c: Own&, d: Own&, xs: i64[>..]&, "
                  "ys: i64[>..]&, ia: Ia, ib: Ib, ip: Ip, iq: Iq, k: i64) -> i64 {",
                  "    var acc = 0;"]
        lines += ["    " + l for l in body(f, f)] + ["    return acc;", "}"]
    lens = [pick(1, 2, 7, 8) for _ in range(4)]
    lines += ["fn fill() -> i64 {"]
    lines += [f"    for q in {n} {{ {x}.push(q * {m}); }}"
              for x, n, m in zip(("oa.v", "ob.v", "pa", "pb"), lens, (1, 10, 100, 1000))]
    lines += [f"    for q in [{', '.join(str(pick(0, n - 1, n - 1)) for n in lens)}] {{ picks.push(q); }}",
              "    return 0;", "}", "var filled = fill();"]
    ids = "picks[0] as Ia, picks[1] as Ib, picks[2] as Ip, picks[3] as Iq"
    if r.random() < 0.4:   # From an initializer, which inlines less.
        lines.append(f"var early: i64 = f{r.randint(0, nfn - 1)}(oa, ob, pa, pb, {ids}, 1);")
    lines += ["fn main() {", "    var acc = 0;",
              f"    for k in {pick(1, 2, 3)} {{",
              "        let ia = picks[0] as Ia;", "        let ib = picks[1] as Ib;",
              "        let ip = picks[2] as Ip;", "        let iq = picks[3] as Iq;"]
    for _ in range(r.randint(1, 3)):
        lines.append("        " + call(r.randint(0, nfn - 1), ["oa", "ob"], ["pa", "pb"], "k"))
        lines.append("        print(acc);")
    return "\n".join(lines + ["    }", "}"]) + "\n"


def promises(r, dropped):
    """Functions that promise relations between their results, the lengths of
    what they are passed and constants, whose callers assert each of them.
    `dropped` has the (function, condition) pairs the compiler did not prove."""
    def pick(*xs):
        return r.choice(xs)
    nfn = r.randint(2, 4)
    kinds = [pick("", "i", "i", "i", "ii", "s", "v", "a", "ai") for _ in range(nfn)]
    results = {"": [], "i": ["r"], "ii": ["r", "q"], "s": ["r.len"], "v": ["r.len"], "a": ["r.len"],
               "ai": ["r.len", "q"]}
    lens = ["xs.len", "ys.len", "s.len", "w.a.len", "w.b.len"]
    clauses = []

    def relation(kind):
        x = pick(*(results[kind] * 4), *lens, "n") if results[kind] else pick(*lens)
        y = pick(*lens, "n", str(r.randint(0, 4)), str(r.randint(0, 4)))
        if r.random() < 0.1:
            y = f"n % {pick(*lens)}"   # Of what may well be zero.
        off = pick("", "", "", " + 1", " - 1")
        return f"{x} {pick('<', '<=', '<=', '==', '==', '>=', '>=', '>', '!=')} {y}{off}"

    for f in range(nfn):
        cs = []
        for _ in range(r.randint(9, 16)):
            c = relation(kinds[f])
            if c not in cs and (f"f{f}", c.replace(" ", "")) not in dropped:
                cs.append(c)
        clauses.append(cs)
    requires = [" && ".join(relation("") for _ in range(r.randint(1, 2))) if r.random() < 0.3 else ""
                for _ in range(nfn)]
    unique = iter(range(1000))

    def call(g, arrays, slices, ints, fuel, again=False):
        """Statements that call function g and assert what it promises. A
        recursion, `again`, passes the same storage on (§7.8)."""
        n = next(unique)
        x, y = ("xs", "ys") if again else (pick(*arrays), pick(*arrays))
        w = "w" if again else pick("w", "w", "w", "v")
        num = pick(*ints)
        sl, slen = pick(*slices)
        out = [f"let n{n} = {num};", f"let l{n} = {slen};"]
        if sl.endswith("k]"):
            sl = sl.replace("k]", f"l{n}]")
        # An argument that changes what another one names. What it passes for n
        # is its own result, which no assert here can name.
        moving = f"grown({pick(x, y, *([sl] if sl == 'sa' else []))})" if not again and r.random() < 0.15 else None
        t = {"": "", "ii": f"let t{n}, o{n} = ", "ai": f"let t{n}, o{n} = "}.get(kinds[g], f"let t{n} = ")
        out.append(f"{t}f{g}({x}, {y}, {sl}, {moving or pick(num, f'n{n}')}, {w}, {fuel});")
        names = {"xs.len": f"{x}.len", "ys.len": f"{y}.len", "s.len": f"l{n}", "n": f"n{n}",
                 "w.a.len": f"{w}.a.len", "w.b.len": f"{w}.b.len", "r": f"t{n}", "q": f"o{n}",
                 "r.len": f"t{n}.len"}
        guess = [relation(kinds[g])] if r.random() < 0.3 else []   # Which may well fail.
        for c in clauses[g] + guess:
            if not (moving and "n" in c.split(" ")):
                out.append(f"assert({' '.join(names.get(p, p) for p in c.split(' '))});")
        if kinds[g] in ("i", "ii"):
            out.append(f"if t{n} > 0 && t{n} <= {x}.len {{ acc += {x}[t{n} - 1]; }}")
            ints = ints + [f"t{n}"]
        elif kinds[g]:
            out.append(f"for e in t{n} {{ acc += e; }}")
            if kinds[g] == "v":   # Nor may a recursion have it in scope.
                return ["{"] + ["    " + l for l in out] + ["}"], ints
            ints = ints + [f"t{n}.len"]
        return out, ints

    def value(kind, ints, depth=0):
        """An expression of a function's result."""
        if kind == "s":
            leaf = pick("s", "s", "s[..min(s.len, 2)]", "s[s.len / 2..]", "s[..s.len / 2]")
        elif kind == "v":
            return "out"
        elif kind == "a":
            leaf = pick("xs", "xs", "ys")
        else:
            leaf = pick(*ints, *lens, "xs.len - 1", "min(n, xs.len)", "max(n, 0)", str(r.randint(0, 4)))
        if depth < 2 and r.random() < 0.4:
            a, b = value(kind, ints, depth + 1), value(kind, ints, depth + 1)
            c = f"{pick(*ints, *lens)} {pick('<', '<=', '>', '==')} {pick(*ints, *lens, '2')}"
            if r.random() < 0.2:
                return f"match m {{ 0 => {a}, _ => {b} }}"
            return f"if {c} {{ {a} }} else {{ {b} }}"
        return leaf

    def ret(kind, ints):
        if not kind:
            return "return;"
        if kind == "ii":
            return f"return {value('i', ints)}, {value('i', ints)};"
        if kind == "ai":    # The second value may resize what the first one names.
            q = value("i", ints)
            if r.random() < 0.5:
                q = f"block {{ {pick('xs', 'ys', 'w.a')}.{pick('push(1)', 'clear()')}; {q} }}"
            return f"return {value('a', ints)}, {q};"
        return f"return {value(kind, ints)};"

    def body(f):
        kind, ints, out = kinds[f], ["n", "n", "m"], []
        if kind == "v":
            out.append("var out: i64[>..] = [];")
        for _ in range(r.randint(2, 6)):
            x = pick("xs", "xs", "ys", "w.a", "w.b", *(["out"] * 6 if kind == "v" else []))
            what = r.randint(0, 14)
            if what <= 1:
                out.append(f"{x}.push(n);")
            elif what == 2:
                out.append(f"if {x}.len > {r.randint(0, 2)} {{ {x}.pop(); }}")
            elif what == 3:
                out.append(f"{x}.clear();")
            elif what == 4:
                out.append(f"{x}.resize({pick('1', '2', '3', 's.len', 'max(n, 0)', 'xs.len')}, 0);")
            elif what == 5:
                out.append(f"for i in {pick('2', '3', 's.len', 'n')} {{ {x}.push(i); }}")
            elif what == 6 and x != "out":
                out.append(f"defer {{ {pick(f'{x}.push(1);', f'if {x}.len > 1 {{ {x}.pop(); }}')} }}")
            elif what == 7:
                out.append(f"if {pick(*ints, *lens)} {pick('<', '>', '==')} {pick(*ints, '1', '2')} "
                           f"{{ {ret(kind, ints)} }}")
            elif what == 8:
                out.append(f"assert({pick(*ints, *lens)} {pick('<=', '>=')} {pick(*ints, '0', '1', '3')});")
            elif what == 9 and kind != "v":
                out.append("if m > 0 {")
                out += ["    " + l for l in call(f, [], [("s", "s.len")], ints, "m - 1", True)[0]]
                out.append("}")
            elif what == 10:    # A counter which exists only where x has an element.
                c = f"c{next(unique)}"
                out += [f"for i in {pick('2', 'm', 's.len')} {{", f"    if {x}.len > {pick('0', '0', '1', 'n')} {{",
                        f"        var {c} = 0;", f"        if {c} + 1 < {x}.len {{ {c}++; }}",
                        f"        acc += {x}[{c}];", "    }", "}"]
            elif what == 11:    # Left on its first iteration, if it has one.
                c = f"c{next(unique)}"
                leave = pick("break;", "break;", ret(kind, ints))
                out += [f"var {c} = 0;", f"while {c} < {pick(x + '.len', x + '.len', 's.len', 'n')} {{",
                        f"    if {pick(f'{c} == 0', f'{x}.len == {x}.len', f'{c} < {x}.len')} {{ {leave} }}",
                        f"    {c}++;", "}"]
            elif f + 1 < nfn:
                lines, ints = call(r.randint(f + 1, nfn - 1), ["xs", "ys", "w.a", "w.b"],
                                   [("s", "s.len"), ("s[..k]", "s.len / 2"), ("sa", "sa.len")], ints, "m")
                out += lines
        return out + ([ret(kind, ints)] if kind or r.random() < 0.3 else [])

    types = {"": "", "i": "-> r: i64 ", "ii": "-> r: i64, q: i64 ", "s": "-> r: i64[:] ",
             "v": "-> r: i64[>..] ", "a": "-> r: i64[>..]& ", "ai": "-> r: i64[>..]&, q: i64 "}
    lines = ["import std;", "root struct W { a: i64[>..], b: i64[>..] }", "var acc = 0;",
             "var v = W { a: [1, 2], b: [3] };", "var pg: i64[>..] = [4, 5];", "var sa: i64[>..] = [6];",
             "fn grown(xs: i64[>..]&) -> n: i64 ensures n == xs.len { xs.push(1); xs.len }"]
    for f in range(nfn):
        code = body(f)
        clause = f"requires {requires[f]} " if requires[f] else ""
        clause += "ensures " + " && ".join(clauses[f]) + " " if clauses[f] else ""
        lines += [f"{'recursive ' if any(f'f{f}(' in l for l in code) else pick('', '', 'inline ')}"
                  f"fn f{f}(xs: i64[>..]&, ys: i64[>..]&, s: i64[:], n: i64, w: W&, m: i64) "
                  f"{types[kinds[f]]}{clause}{{"] + ["    " + l for l in code] + ["}"]
    lines += ["fn main() {", "    var w = W { a: [1, 2, 3], b: [] };", "    var pa: i64[>..] = [7, 8, 9];",
              "    var pb: i64[>..] = [];", "    let base: i64[6] = [3, 1, 4, 1, 5, 9];",
              f"    for k in {r.randint(1, 3)} {{"]
    for _ in range(r.randint(1, 3)):
        code, _ = call(r.randint(0, nfn - 1), ["pa", "pa", "pb", "w.a", "w.b", "v.a", "pg"],
                       [("base", "base.len"), ("base[..k]", "k + 1"), ("base[..k]", "2"), ("sa", "sa.len")],
                       ["k", "0", "2", "pa.len", "pb.len", "w.a.len"], pick("0", "1", "2"))
        lines += ["        " + l for l in code] + ["        print(acc);"]
    return "\n".join(lines + ["    }", "}"]) + "\n"


def aborting(r):
    """Functions over divisions, arrays that can be full or empty, moves,
    chunks, assertions and aborts, each under guards that may be too weak."""
    def pick(*xs):
        return r.choice(xs)

    ints = ["n", "m", "t", "u"]

    def atom():
        return pick(*ints, *ints, "g.len", "l.len", "s.len", "n - m", "n + 1", str(r.randint(-1, 7)))

    def cond(about, limit):
        """What makes `about` fit below `limit`, or nearly."""
        lo = pick(f"{about} >= 0", f"{about} > 0", f"{about} >= 0", f"{about} >= -1", f"{about} != -1")
        hi = pick(f"{about} < {limit}", f"{about} <= {limit}", f"{about} + 1 <= {limit}", f"{limit} > {about}",
                  f"{about} != {limit}")
        return pick(f"{lo} && {hi}", f"{lo} && {hi}", hi, lo)

    def nonzero(d):
        return pick(f"{d} != 0", f"{d} != 0", f"{d} > 0", f"{d} != 0 && {d} != -1", f"{d} < 0", f"{d} != 1",
                    f"{d} >= 0", f"!({d} == 0)", f"{d} > 0 || {d} < -1", f"{d} != 0 && n >= 0")

    def op():
        """An operation that may abort, and what it takes for it not to."""
        x, d = pick(*ints, "n", "g.len", "n - m"), pick(*ints, "n - m", "s.len", "m + 1")
        k = pick(*ints)
        match r.randint(0, 17):
            case 16: return f"t = over({x}, {d});", nonzero(d)
            case 17: return "t = none();", pick("n < 0", "n > 100", "m != 0")
            case 0: return f"t = {x} {pick('/', '%')} {f'({d})' if ' ' in d else d};", nonzero(d)
            case 1: return f"u {pick('/=', '%=')} {d};", nonzero(d)
            case 2: return f"t = (n as! i32 {pick('/', '%')} m as! i32) as i64;", nonzero("m")
            case 3: return f"t = (n as! u64 {pick('/', '%')} m as! u64) as! i64;", nonzero("m")
            case 4: return f"t += (n as! u8 {pick('/', '%')} (m as! u8)) as i64;", nonzero("m")
            case 5: return "l.push(t);", pick("l.len < 6", "l.len <= 6", "l.len + 1 < 6", "l.len != 6", "6 > l.len")
            case 6: return "l.append(s);", pick("l.len + s.len <= 6", "s.len <= 6", "l.len + s.len < 8",
                                                "s.len <= 6 - l.len")
            case 7: return "t = g.pop();", pick("g.len > 0", "g.len >= 0", "g.len != 0", "g.len > 1", "g.len >= 1")
            case 8: return f"g.pop_n({k});", cond(k, "g.len")
            case 9: return f"g.resize({k});", cond(k, "g.len")
            case 10: return f"l.resize({k}, t);", cond(k, pick("6", "6", "7"))
            case 11: return "h[..].move_from(s);", pick("h.len == s.len", "h.len >= s.len", "s.len == h.len",
                                                         "h.len == s.len && n > 0")
            case 12:
                a, b = pick(*ints), pick(*ints)
                return (f"g[..{a}].move_from(h[..{b}]);", f"{cond(a, 'g.len')} && {cond(b, 'h.len')} && " +
                        pick(f"{a} == {b}", f"{a} <= {b}", f"{b} == {a}", f"{a} == {b} + 1"))
            case 13:
                b = pick(*ints)
                return f"t = g.chunk({k}, {b}).len;", cond(k, b)
            case 14:
                c = cond(k, pick("g.len", "6", "m"))
                return f"assert({c});", pick(c, c, cond(k, "g.len"))
            case 15:
                c = cond(k, pick("g.len", "6", "m"))
                return f"if {c} {{ abort(\"reached\"); }}", f"!({pick(c, c, cond(k, 'g.len'))})"

    def between():
        """What may undo what a guard says of the operation after it."""
        return pick("n -= 1;", "m += 1;", "u = n;", "if g.len > 2 { g.clear(); }", "l.clear();", "g.push(m);",
                    "t = bump(g, m);", "u = drop_one(g);", "m = t;", f"if {nonzero('m')} {{ m = 3; }}")

    def block(depth):
        out = []
        for _ in range(r.randint(1, 3)):
            code, guard = op()
            inner = ([between()] if r.random() < 0.2 else []) + [code]
            match r.randint(0, 6 if depth < 2 else 3):
                case 0 | 1: out += [f"if {guard} {{"] + ["    " + l for l in inner] + ["}"]
                case 2: out += [f"if !({guard}) {{ return t; }}"] + inner
                case 3: out += [f"assert({guard});"] + inner
                case 4:
                    leave = pick("break;", "continue;", "return u;")
                    tail = inner if r.random() < 0.6 else [leave] + inner
                    out += [f"for i in {r.randint(1, 3)} {{", f"    if !({guard}) {{ {leave} }}"]
                    out += ["    " + l for l in tail + block(depth + 1)] + ["}"]
                case 5: out += [f"if {guard} {{"] + ["    " + l for l in inner + block(depth + 1)]
                case 6:
                    out += [f"if {guard} {{", "    u = 2;", "} else {", f"    return {atom()};", "}"] + inner
            if out[-1] != "}" and out[-1].startswith("    "):
                out.append("}")
            if r.random() < 0.3:
                out.append(between())
        return out

    big = "-9223372036854775807 - 1"
    lines = ["import std;", f"let given: i64[8] = [{big}, -1, 0, 1, 2, 3, 5, 9];",
             "fn bump(g: i64[>..<]&, m: i64) -> i64 { g.push(m); g.len }",
             "fn drop_one(g: i64[>..<]&) -> i64 { if g.len > 0 { g.pop() } else { 0 } }",
             "fn over(x: i64, y: i64) -> i64 { x / y }",
             f"var few = {r.randint(0, 2)};", "fn none() -> i64 { 10 / few }"]
    nfn = r.randint(1, 2)
    for f in range(nfn):
        code = block(0)
        if f and r.random() < 0.7:
            code.append(f"if {nonzero('m')} {{ t = f0(n, m, g, l, h, s); }}")
        lines += [f"fn f{f}(a: i64, b: i64, g: i64[>..<]&, l: i64[..6]&, h: i64[>..<]&, s: const i64[:]) -> i64 {{",
                  "    var n = a;", "    var m = b;", "    var t = 1;", "    var u = n;"]
        lines += ["    " + l for l in code] + ["    t + u % 1000", "}"]
    small = r.random() < 0.3
    if small:   # A body that the optimizer reduces to a value in main.
        v = pick("none()", "none()", "over(7, few)", "over(few, 7)", "10 / few", "Rate { n: 1 }.per")
        lines += ["struct Rate { per: i64 = 10 / few, n: i64 }", f"fn f{nfn}() -> i64 {{ {v} }}"]
    calls = r.sample([(a, b) for a in range(8) for b in range(8)], 6)
    lines += ["fn main() {", "    var g: i64[>..<] = [1, 2, 3];", "    var l: i64[..6] = [4, 5];",
              "    var h: i64[>..<] = [6, 7, 8];"]
    if small:
        lines.append(f"    print(f{nfn}());")
    for a, b in calls:
        if r.random() < 0.3:
            lines.append(f"    g.resize(given[{r.randint(2, 6)}], 1);")
        lines += [f"    print(f{nfn - 1}(given[{a}], given[{b}], g, l, h, h[..given[{r.randint(2, 5)}]]), g, l, h);"]
    return "\n".join(lines + ["}"]) + "\n"


def divisions(r):
    """Functions over three variables of one integer type, which divide by one
    under tests of it that a write may have undone, on some path or another."""
    def pick(*xs):
        return r.choice(xs)

    kind = pick("u64", "u64", "u64", "i64", "i32", "u8")
    signed = kind[0] == "i"
    names = ["a", "b", "c"]
    high = {"u64": "18446744073709551615", "i64": "-9223372036854775807 - 1", "i32": "-2147483647 - 1",
            "u8": "255"}[kind]
    given = ["0", "1", "2", "3", pick("7", "64"), high] + (["-1"] if signed else [pick("0", "200")])
    refs = r.random() < 0.3   # A variable that a reference is made of has fewer facts.
    small = lambda: str(r.randint(-1 if signed else 0, 3))

    def value():
        return pick(*names, *names, small(), f"{pick(*names)} {pick('+', '-', '*')} {pick(*names, small())}",
                    f"{pick(*names)} >> 1", f"same({pick(*names)})", f"(if {test(pick(*names))} {{ {pick(*names)} }} else {{ {pick(*names, '1')} }})")

    def test(d):
        o = pick(*(n for n in names if n != d))
        return pick(f"{d} != 0", f"{d} != 0", f"{d} != 0", f"0 != {d}", f"{d} > 0", f"0 < {d}", f"{d} >= 1", f"!({d} == 0)",
                    f"{o} < {d}", f"{d} > {o}", f"!({d} <= {o})", f"{d} >= {o}", f"{d} != {o}", f"{d} != 1",
                    f"{d} != 0 && {o} != 0", f"{d} != 0 || {o} != 0", f"{o} == 0 || {d} != 0",
                    f"{d} != 0 && {o} / {d} != 1", f"!({d} == 0 || {o} % {d} == 1)")

    def divide(d):
        x = pick(*names)
        return pick(f"t = {x} / {d};", f"t = {x} % {d};", f"{x} /= {d};", f"{x} %= {d};", f"let q = {x}; t = q / {d};",
                    f"let e = {d}; t = {x} / e;", f"t = by({x}, {d});", f"t = {x} / (if {d} == 0 {{ 1 }} else {{ {d} }});")

    def write(v):
        if refs and r.random() < 0.3:
            return pick(f"zero({v});", f"let r = &{v}; r = {value()};", "swap(a, b);")
        return pick(f"{v} = {value()};", f"{v} = {value()};", f"{v} += {small()};", f"{v} -= 1;", f"{v}++;", f"{v}--;",
                    f"{v} >>= 1;", f"{v} = 0;", f"if {test(v)} {{ {v} = {value()}; }}",
                    f"twice() {{ {v} = {value()}; }};")

    def block(depth):
        out = []
        for _ in range(r.randint(1, 3)):
            d = pick(*names)
            body = ([write(pick(d, *names))] if r.random() < 0.3 else []) + [divide(d)]
            inner = ["    " + l for l in body + (block(depth + 1) if depth < 2 and r.random() < 0.4 else [])]
            match r.randint(0, 8):
                case 0 | 1: out += [f"if {test(d)} {{"] + inner + ["}"]
                case 2: out += [f"if !({test(d)}) {{ return t; }}"] + body
                case 3: out += [f"if {d} == 0 {{ {d} = {pick('1', '2', value())}; }}"] + body
                case 4: out += [f"if {test(d)} {{", "    " + write(pick(*names)), "} else {",
                                f"    {d} = {pick('1', '3', value())};", "}"] + body
                case 5: out += [f"for i in {r.randint(1, 3)} {{", f"    if !({test(d)}) {{ {pick('break', 'continue')}; }}"] + inner + ["}"]
                case 6: out += ["var i = 0;", f"while i < 3 && ({test(d)}) {{", "    i++;"] + inner + ["    " + write(d), "}"]
                case 7: out += ["defer { " + write(d) + " }", f"if {test(d)} {{"] + inner + ["}"]
                case 8: out += [write(d), f"if {test(d)} {{"] + inner + ["}"]
        return out

    lines = [f"let given: {kind}[{len(given)}] = [{', '.join(given)}];",
             f"fn same(x: {kind}) -> {kind} {{ x }}", f"fn zero(x: {kind}&) {{ x = 0; }}",
             f"fn swap(x: {kind}&, y: {kind}&) {{ let was = x; x = y; y = was; }}",
             "fn twice<F>() { F(); F(); }",
             f"fn by(x: {kind}, y: {kind}) -> {kind} requires y != 0 {{ x / y }}",
             f"fn f(a_: {kind}, b_: {kind}, c: {kind}) -> {kind} {{",
             "    var a = a_;", "    var b = b_;", f"    var t: {kind} = 1;"]
    names = ["a", "b"]
    body = ["    " + l for l in block(0)]
    names = ["a", "b", "c"]
    lines += body + ["    t ^ a ^ b ^ c", "}", "fn main() {"]
    for _ in range(12):
        lines.append(f"    print(f({', '.join(f'given[{r.randint(0, len(given) - 1)}]' for _ in range(3))}));")
    return "\n".join(lines + ["}"]) + "\n"


UNPROVEN = re.compile(r"error: fn (\w+) ensures `([^`]*)`, which (?:is not proven|never holds)")


def kindof(seed):
    """The generator of a seed's program, or None for the shapes below."""
    kind = random.Random(seed * 104729 + 7).random()
    return next((g for below, g in ((0.25, named), (0.5, promises), (0.65, aborting), (0.8, divisions))
                 if kind < below), None)


def program(seed, dropped=frozenset()):
    kind = kindof(seed)
    if kind is promises:
        return promises(random.Random(seed), dropped)
    if kind:
        return kind(random.Random(seed))
    r = random.Random(seed)
    tr = random.Random(seed * 7919 + 13)
    vmax = tr.choice([7, 7, 7, 8, 5, 3])
    lines = ["import std;", "struct Pt { x: i64, y: i64 }",
             f"const CT: i64[8] = [{', '.join(str(tr.randint(0, vmax)) for _ in range(8))}];",
             f"const CS: i64[16] = [{', '.join(str(tr.randint(0, 15)) for _ in range(16))}];",
             f"const CN: i64[4] = [{', '.join(str(tr.randint(-2, 3)) for _ in range(4))}];",
             HELPERS,
             "fn find(xs: i64[:], v: i64) -> i64 {", "    for x, i in xs { if x == v { return i; } }",
             "    return -1;", "}",
             "fn clampi(x: i64, lo: i64, hi: i64) -> i64 {",
             "    if x < lo { return lo; }", "    if x > hi { return hi; }", "    return x;", "}",
             "fn body(a: i64[:], b: i64[:]) -> i64 {", "    var acc = 0;"]
    for n in range(r.randint(2, 5)):
        lines += ["    " + l for l in shape(r, r.choice(["a", "b"]), n)]
    lines += ["    return acc;", "}", "fn main() {",
              f"    var xs: i64[>..] = [{', '.join(str(r.randint(0, 9)) for _ in range(12))}];",
              f"    var ks: i64[>..] = [{r.randint(0, 12)}, {r.randint(0, 12)}];",
              "    print(body(xs[..ks[0]], xs[..ks[1]]));", "}"]
    return "\n".join(lines) + "\n"


def run(exe, path, nobce, level):
    argv = [exe, level, "--jit"] + (["--no-bce"] if nobce else []) + [str(path)]
    try:
        p = subprocess.run(argv, capture_output=True, text=True, errors="replace", timeout=60)
    except subprocess.TimeoutExpired:
        return None
    return p.returncode, p.stdout, [l for l in p.stderr.splitlines() if "error" in l]


def claimed(exe, path, level):
    """Whether the program is accepted with its last function declared
    abortfree, and then ends in a run-time error above main all the same."""
    text = path.read_text(encoding="utf-8")
    top = text.index("\nfn main(")
    at = text.rindex("\nfn f", 0, top) + 1
    name = text[at + 3:text.index("(", at)]
    main = re.sub(rf"\n    print\((?!{name}\()f\d*\(.*", "", text[top:])   # Others may abort.
    claiming = path.with_suffix(".claimed.goose")
    claiming.write_text(text[:at] + "abortfree " + text[at:top] + main, encoding="utf-8", newline="\n")
    got = run(exe, claiming, False, level)
    accepted = got is not None and not any(": error:" in l for l in got[2])
    at = [int(m[1]) for l in (got[2] if got else ()) if (m := re.search(r"runtime error: .*:(\d+)\)", l))]
    broken = accepted and got[0] != 0 and (not at or at[0] < text.count("\n", 0, top) + 2)
    if not broken:
        claiming.unlink()
    return accepted, broken


def unreached(exe, path, on, off):
    """Whether a run without the pass aborts, or never gets to the line that
    the pass refused for a check that can only fail."""
    if off[0]:
        return any("runtime error" in l for l in off[2])
    lines = path.read_text(encoding="utf-8").splitlines()
    lines.insert(int(on[2][0].split(": error:")[0].rsplit(":", 1)[1]) - 1, 'print("reached");')
    marked = path.with_suffix(".marked.goose")
    marked.write_text("\n".join(lines), encoding="utf-8", newline="\n")
    again = run(exe, marked, True, "-O0")
    marked.unlink()
    return again is not None and again[0] == 0 and "reached" not in again[1]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", default=str(ROOT / "build" / "Release" / "goose.exe"))
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--count", type=int, default=200)
    ap.add_argument("-j", "--jobs", type=int, default=max(1, (os.cpu_count() or 2) // 2))
    args = ap.parse_args()
    args.exe = str(Path(args.exe).resolve())
    out = ROOT / "build" / "gen" / "bce_fuzz"
    out.mkdir(parents=True, exist_ok=True)
    ran = refused = refuted = aborted = accepted = bad = 0

    def both(seed):
        path = out / f"f{seed}.goose"
        level = ("-O2", "-O0", "-O1")[seed % 3]
        dropped = set()
        while True:
            path.write_text(program(seed, dropped), encoding="utf-8", newline="\n")
            on = run(args.exe, path, False, level)
            unproven = {(m[1], m[2].replace(" ", "")) for l in (on[2] if on else ()) if (m := UNPROVEN.search(l))}
            if not unproven - dropped:
                kind = kindof(seed)
                claims = claimed(args.exe, path, level) if kind in (aborting, divisions) else (False, False)
                return path, on, run(args.exe, path, True, level), claims
            dropped |= unproven

    with ThreadPoolExecutor(args.jobs) as pool:
        results = list(pool.map(both, range(args.seed, args.seed + args.count)))
    for path, on, off, (holds, broken) in results:
        accepted += holds
        if broken:
            bad += 1
            print(f"ABORTS {path}: with the function that main calls accepted as abortfree")
            continue
        if on is None or off is None:
            bad += 1
            print(f"TIMEOUT {path}: with the pass {on}, without {off}")
            continue
        if on == off and off[0] == 1 and any(": error:" in l for l in off[2]):
            # A slice kept across a call that may shrink its array (§5.1).
            refused += 1
            if refused * 10 > args.count:
                print(f"REFUSED {path}: {off[2][0]}")
            continue
        ran += 1
        aborted += off[0] != 0
        if on[0] == 1 and any("can only fail" in l for l in on[2]) and unreached(args.exe, path, on, off):
            refuted += 1
            path.unlink()
            continue
        if on != off or (off[0] and not any("runtime error" in l for l in off[2])):
            bad += 1
            print(f"MISMATCH {path}: with the pass {on}, without {off}")
        else:
            path.unlink()
    print(f"bce_fuzz: {ran} programs, {aborted} of them aborting, {refuted} refused "
          f"for a check that can only fail, {refused} refused, {accepted} accepted as abortfree, {bad} mismatches")
    return 1 if bad or refused * 10 > args.count else 0


if __name__ == "__main__":
    raise SystemExit(main())
