// Semantic checking is separate from emission. This is an experimental
// bootstrap checker; the fixture's scope is described in README.md.
struct Value {
    ty: TypeId = 0 as TypeId,
    root: MaybeSymbol = MaybeSymbol {},
    place: MaybeSymbol = MaybeSymbol {},
    readonly: bool = false,
    growshrink: bool = false,
    inexact: bool = false,
    known: bool = false,
    bits: u64 = 0,
    held: MaybeSymbol = MaybeSymbol {},
    fields: MaybeEdge = MaybeEdge {},
}
struct Specialization {
    symbol: SymbolId,
    body: MaybeNode,
    scope: ScopeId,
    result: MaybeType,
    state: i64 = 0,
    result_root: MaybeSymbol = MaybeSymbol {},
    parameters: NodeId,
    shrinks: MaybeShrink = MaybeShrink {},
    caller: MaybeSpec = MaybeSpec {},
    in_cycle: bool = false,
    return_seen: bool = false,
    result_fields: MaybeEdge = MaybeEdge {},
    result_readonly: bool = false,
    result_growshrink: bool = false,
    result_inexact: bool = false,
    result_used: bool = false,
    visit: i64 = 0,
    c_slots: i64 = 0,
    returned: MaybeSymbol = MaybeSymbol {},
}
struct CheckedCall { node: NodeId, scope: ScopeId, callee: SpecId }
// A specialization shrinks an array with such elements in the root's storage.
struct Shrink { root: SymbolId, element: TypeId, balanced: bool, next: MaybeShrink = MaybeShrink {} }

fn value_of(n: NodeId) -> Value {
    let x = ctx.nodes[n];
    return Value { ty: the_type(x.ty), root: x.root, place: x.place, readonly: x.readonly, growshrink: x.growshrink, inexact: x.inexact, known: x.known, bits: x.bits, held: x.held, fields: x.fields };
}
fn annotate(n: NodeId, v: Value) -> Value {
    ctx.nodes[n].ty = some_type(v.ty); ctx.nodes[n].root = v.root; ctx.nodes[n].place = v.place;
    ctx.nodes[n].readonly = v.readonly; ctx.nodes[n].known = v.known; ctx.nodes[n].bits = v.bits;
    ctx.nodes[n].held = v.held;
    ctx.nodes[n].fields = v.fields;
    ctx.nodes[n].growshrink = v.growshrink;
    ctx.nodes[n].inexact = v.inexact;
    return v;
}
fn decay(v: Value) -> Value {
    var r = v;
    if ctx.types[r.ty].kind == T_REFERENCE { r.ty = the_type(ctx.types[r.ty].element); }
    return r;
}
// An operand: an index is a plain integer to every operator.
fn operand_of(v: Value) -> Value {
    var r = decay(v); r.ty = plain_type(r.ty); return r;
}
fn numeric(ty: TypeId) -> bool { return ctx.types[ty].kind == T_INTEGER || ctx.types[ty].kind == T_FLOAT; }
fn default_integer() -> TypeId { return integer_type(8, false); }
fn symbol_type(s: SymbolId) -> TypeId { return the_type(ctx.symbols[s].ty); }
fn root_depth(root: MaybeSymbol) -> i64 {
    let r = root.past;
    if r == 0 { return 0; }
    return ctx.scopes[ctx.symbols[r - 1].scope].depth;
}
// The owner that ends first of two that a value may refer into, the later
// where they end together. None is a constant's, and says nothing.
fn innermost(root: MaybeSymbol, other: MaybeSymbol) -> MaybeSymbol {
    if other.past > 0 && root_depth(other) >= root_depth(root) { return other; }
    return root;
}
fn root_outlives(source: MaybeSymbol, bound: MaybeSymbol) -> bool {
    let s = source.past; let b = bound.past;
    if s == 0 || s == b { return true; }
    if b == 0 { return false; }
    return scope_contains(ctx.symbols[s - 1].scope, ctx.symbols[b - 1].scope);
}
recursive fn contains_view(ty: TypeId) -> bool {
    let t = ctx.types[ty];
    if t.kind == T_REFERENCE || t.kind == T_SLICE { return true; }
    if t.kind == T_ARRAY { return contains_view(the_type(t.element)); }
    if t.kind == T_STRUCT {
        var f = t.first.past;
        while f > 0 { if contains_view(ctx.fielddefs[f - 1].ty) { return true; } f = ctx.fielddefs[f - 1].next.past; }
    }
    return false;
}
fn store_lifetime(v: Value, destination: MaybeSymbol, token: TokenId) {
    if !contains_view(v.ty) { return; }
    let root = content_root(v);
    if root_depth(root) > root_depth(destination) { error_at(token, "stored reference would outlive its owner"); }
    let d = destination.past;
    if d > 0 && root_depth(root) >= root_depth(ctx.symbols[d - 1].held) { ctx.symbols[d - 1].held = root; }
}
fn content_root(v: Value) -> MaybeSymbol {
    if ctx.types[v.ty].kind == T_REFERENCE || ctx.types[v.ty].kind == T_SLICE { return v.root; }
    return v.held;
}
fn received(v: Value, target: TypeId) -> Value {
    var result = v; result.ty = target; return result;
}
fn scope_contains(outer: ScopeId, inner: ScopeId) -> bool {
    var s = some_scope(inner).past;
    while s > 0 { if s - 1 == outer { return true; } s = ctx.scopes[s - 1].parent.past; }
    return false;
}
fn holds_view_of(ty: TypeId, element: MaybeType) -> bool {
    now.visit++;
    return holds_view_walk(ty, element, now.visit);
}
recursive fn holds_view_walk(ty: TypeId, element: MaybeType, visit: i64) -> bool {
    if ctx.types[ty].view_visit == visit { return false; }
    ctx.types[ty].view_visit = visit;
    let t = ctx.types[ty];
    if t.kind == T_SLICE { return t.element == element; }
    if t.kind == T_REFERENCE { return t.element == element || (ctx.types[the_type(t.element)].kind == T_STRUCT && holds_view_walk(the_type(t.element), element, visit)); }
    if t.kind == T_ARRAY { return holds_view_walk(the_type(t.element), element, visit); }
    if t.kind == T_STRUCT {
        var f = t.first.past;
        while f > 0 { if holds_view_walk(ctx.fielddefs[f - 1].ty, element, visit) { return true; } f = ctx.fielddefs[f - 1].next.past; }
    }
    return false;
}
// Whether a view of type `ty` may point into storage that `root` names and
// that can shrink under it.
fn views_grow_shrink(ty: TypeId, root: MaybeSymbol) -> bool {
    if root.past == 0 || !contains_view(ty) { return false; }
    let owner = ctx.types[decay(Value { ty: symbol_type(the_symbol(root)) }).ty];
    return owner.kind == T_ARRAY && owner.flags == 4 && holds_view_of(ty, owner.element);
}
fn check_stored_view(v: Value, token: TokenId) {
    if v.growshrink { error_at(token, "a value that may refer into a grow-shrink array cannot be stored in a container"); }
    if views_grow_shrink(v.ty, content_root(v)) { error_at(token, "a reference into a grow-shrink array cannot be stored in a container"); }
}
fn store_in_array(value: Value, array: Value, scope: ScopeId, token: TokenId) {
    check_stored_view(value, token);
    store_lifetime(value, array.root, token);
    if array.inexact && contains_view(value.ty) {
        // A borrowed field's bound is not an identity guarantee. A reference
        // parameter to an array of the same shape can reach that storage too.
        for s in ctx.symbols {
            if s.kind == 2 && s.decl.past > 0 && ctx.nodes[the_node(s.decl)].tag == N_PARAM && s.ty.past > 0 && scope_contains(s.scope, scope) && ctx.types[the_type(s.ty)].kind == T_REFERENCE && ctx.types[the_type(s.ty)].element == some_type(array.ty) {
                store_lifetime(value, s.root, token);
            }
        }
    }
}
fn check_shrink(root: SymbolId, element: TypeId, scope: ScopeId, token: TokenId, balanced: bool, at_call: bool) {
    let shrunk = some_symbol(root); let shape = some_type(element);
    for s in ctx.symbols {
        if balanced && at_call { continue; }
        if s.kind != 2 || s.state != 2 || s.ty.past == 0 || !scope_contains(s.scope, scope) { continue; }
        let ty = the_type(s.ty);
        let direct_view = (ctx.types[ty].kind == T_SLICE || ctx.types[ty].kind == T_REFERENCE) && ctx.types[ty].element == shape;
        if (direct_view && s.root == shrunk) || (s.held.past > 0 && holds_view_of(ty, shape) && root_depth(s.held) >= root_depth(shrunk)) {
            error_at(token, str("shrink may invalidate '", ctx.tokens[s.token].text, "'; this checker conservatively keeps views live to scope exit"));
        }
    }
    let checking = now.checking_function.past;
    if checking > 0 && ctx.scopes[ctx.symbols[root].scope].function != now.checking_function {
        var e = ctx.specializations[checking - 1].shrinks.past;
        while e > 0 {
            let effect = ctx.shrinks[e - 1];
            if effect.root == root && effect.element == element {
                if !balanced && effect.balanced { ctx.shrinks[e - 1].balanced = false; now.effect_revision++; }
                return;
            }
            e = effect.next.past;
        }
        ctx.shrinks.push(Shrink { root: root, element: element, balanced: balanced, next: ctx.specializations[checking - 1].shrinks });
        ctx.specializations[checking - 1].shrinks.past = ctx.shrinks.len as ShrinkEnd;
        now.effect_revision++;
    }
}
fn shrink_array(array: Value, scope: ScopeId, token: TokenId, balanced: bool) {
    if array.root.past == 0 { error_at(token, "not implemented yet: shrink through an unknown root"); }
    if now.checking_function.past == 0 && ctx.types[array.ty].flags == 3 { error_at(token, "cannot shrink a grow-only array in a global initializer"); }
    let element = the_type(element_type(array.ty));
    check_shrink(the_symbol(array.root), element, scope, token, balanced, false);
    if array.inexact {
        // A merged root is an outlives bound, not a unique storage identity.
        // Keep effects for every compatible owned array inside that bound.
        let limit = ctx.symbols.len;
        for i in limit {
            let id = i as SymbolId;
            if some_symbol(id) != array.root && ctx.symbols[id].kind == 2 && ctx.symbols[id].ty == some_type(array.ty) && root_depth(some_symbol(id)) <= root_depth(array.root) {
                check_shrink(id, element, scope, token, balanced, false);
            }
        }
    }
}
// What a call shrinks, checked against what the caller has in view.
fn check_shrinks(callee: SpecId, call: NodeId, scope: ScopeId) {
    var e = ctx.specializations[callee].shrinks.past;
    while e > 0 {
        let shrink = ctx.shrinks[e - 1];
        if !shrink.balanced && !ctx.nodes[call].standalone { error_at(ctx.nodes[call].token, "not implemented yet: call that shrinks within a larger expression"); }
        check_shrink(shrink.root, shrink.element, scope, ctx.nodes[call].token, shrink.balanced, true);
        e = ctx.shrinks[e - 1].next.past;
    }
}
fn integer_fits(bits: u64, ty: TypeId) -> bool {
    let t = ctx.types[ty];
    if t.flags & INT_UNSIGNED != 0 {
        if t.bytes == 8 { return true; }
        return bits < (1 as u64) << (t.bytes * 8);
    }
    let signed = bits as! i64;
    if t.bytes == 8 { return true; }
    let bound = 1 << (t.bytes * 8 - 1);
    return signed >= -bound && signed < bound;
}
fn fits(v: Value, target: TypeId) -> bool {
    if target == v.ty || ctx.types[v.ty].kind == T_BOTTOM { return true; }
    let b = ctx.types[target];
    if b.kind == T_REFERENCE { return v.place.past > 0 && some_type(decay(v).ty) == b.element && (!v.readonly || b.flags & 1 != 0); }
    return fits_plain(decay(v), target);
}
fn fits_plain(v: Value, target: TypeId) -> bool {
    let a = ctx.types[v.ty]; let b = ctx.types[target];
    if v.ty == target { return true; }
    if a.kind == T_INTEGER && b.kind == T_INTEGER {
        // Only an index of the array is one, and only `as` makes one.
        if b.owner.past > 0 { return a.owner == b.owner && a.part == b.part && a.bytes <= b.bytes && (a.flags == b.flags || b.flags & INT_BOUND != 0); }
        if v.known {
            if a.flags & INT_UNSIGNED == 0 && (v.bits as! i64) < 0 && b.flags & INT_UNSIGNED != 0 { return false; }
            if a.flags & INT_UNSIGNED != 0 && v.bits > 9223372036854775807 && b.flags & INT_UNSIGNED == 0 { return false; }
            return integer_fits(v.bits, target);
        }
        return (a.flags & INT_UNSIGNED == b.flags & INT_UNSIGNED && a.bytes <= b.bytes) || (a.flags & INT_UNSIGNED != 0 && b.flags & INT_UNSIGNED == 0 && a.bytes < b.bytes);
    }
    if a.kind == T_FLOAT && b.kind == T_FLOAT { return a.bytes <= b.bytes || v.known; }
    if (a.kind == T_ARRAY || a.kind == T_SLICE) && (b.kind == T_ARRAY || b.kind == T_SLICE) && a.element == b.element {
        if b.kind == T_SLICE { return !v.readonly || b.flags & 1 != 0; }
        if b.flags == 0 { return a.kind == T_ARRAY && a.flags == 0 && a.count == b.count; }
        return true;
    }
    return false;
}
fn require_fit(n: NodeId, v: Value, target: TypeId) {
    if !fits(v, target) { error_at(ctx.nodes[n].token, str("incompatible types (type ", v.ty, " kind ", ctx.types[v.ty].kind, " width ", ctx.types[v.ty].bytes, " -> ", target, " kind ", ctx.types[target].kind, " width ", ctx.types[target].bytes, ")")); }
    ctx.nodes[n].target = some_type(target);
}
// The operands are operand_of's.
fn merge_numeric(a: Value, b: Value, token: TokenId) -> TypeId {
    if !numeric(a.ty) || !numeric(b.ty) { error_at(token, "numeric operands required"); }
    if a.ty == b.ty { return a.ty; }
    if a.known && !b.known { if !fits(a, b.ty) { error_at(token, "constant operand does not fit the other operand's type"); } return b.ty; }
    if b.known && !a.known { if !fits(b, a.ty) { error_at(token, "constant operand does not fit the other operand's type"); } return a.ty; }
    if fits(a, b.ty) { return b.ty; }
    if fits(b, a.ty) { return a.ty; }
    error_at(token, "numeric operands require an explicit conversion"); return void_type();
}
recursive fn clone_tree(n: NodeId) -> NodeId {
    let original = ctx.nodes[n];
    let id = node(original.tag, original.token);
    ctx.nodes[id] = original; ctx.nodes[id].first = MaybeEdge {}; ctx.nodes[id].last = MaybeEdge {};
    // Only syntax edges are cloned. Tokens and namespace IDs are immutable.
    ctx.nodes[id].a = clone_part(original.a);
    ctx.nodes[id].b = clone_part(original.b);
    ctx.nodes[id].c = clone_part(original.c);
    var e = original.first.past;
    while e > 0 { child(id, clone_tree(ctx.edges[e - 1].value)); e = ctx.edges[e - 1].next.past; }
    return id;
}
recursive fn clone_part(n: MaybeNode) -> MaybeNode {
    if n.past == 0 { return n; }
    return some_node(clone_tree(the_node(n)));
}
fn first_child(n: NodeId) -> MaybeNode {
    let e = ctx.nodes[n].first.past;
    if e == 0 { return MaybeNode {}; }
    return some_node(ctx.edges[e - 1].value);
}
fn second_child(n: NodeId) -> NodeId {
    return ctx.edges[the_edge(ctx.edges[the_edge(ctx.nodes[n].first)].next)].value;
}
fn child_count(n: NodeId) -> i64 {
    var count = 0; var e = ctx.nodes[n].first.past;
    while e > 0 { count++; e = ctx.edges[e - 1].next.past; }
    return count;
}

recursive fn check_expression(n: NodeId, scope: ScopeId, expected: MaybeType) -> Value {
    let x = ctx.nodes[n];
    let tag = x.tag;
    var v = Value {};
    if tag == N_INT { v.ty = default_integer(); v.known = true; v.bits = ctx.tokens[x.token].integer; if v.bits > 9223372036854775807 { v.ty = integer_type(8, true); } }
    else if tag == N_FLOAT { v.ty = float_type(8); v.known = true; }
    else if tag == N_BOOL { v.ty = boolean_type(); v.known = true; if ctx.tokens[x.token].text == "true" { v.bits = 1; } }
    else if tag == N_STRING { v.ty = slice_type(byte_type(), true); v.readonly = true; }
    else if tag == N_NAME {
        let found = lookup(n, scope, 2);
        if found.past == 0 { error_at(x.token, str("unknown variable '", ctx.tokens[x.token].text, "'")); }
        let s = the_symbol(found);
        if ctx.symbols[s].state != 2 { error_at(x.token, "variable read before initialization"); }
        ctx.nodes[n].symbol = found;
        v.ty = symbol_type(s); v.place = found; v.root = found;
        v.held = ctx.symbols[s].held;
        v.fields = ctx.symbols[s].fields;
        if ctx.types[v.ty].kind == T_REFERENCE || ctx.types[v.ty].kind == T_SLICE { v.root = ctx.symbols[s].root; }
        v.readonly = ctx.symbols[s].readonly || ctx.symbols[s].flags & 2 != 0 || (ctx.types[v.ty].kind == T_SLICE && ctx.types[v.ty].flags & 1 != 0) || (ctx.types[v.ty].kind == T_REFERENCE && ctx.types[v.ty].flags & 1 != 0);
        v.growshrink = ctx.symbols[s].growshrink;
        v.inexact = ctx.symbols[s].inexact;
        v.known = false; v.bits = ctx.symbols[s].bits;
    } else if tag == N_UNARY {
        let operand = check_expression(the_node(x.a), scope, MaybeType {});
        let op = ctx.tokens[x.token].text;
        if op == "&" {
            if operand.place.past == 0 { error_at(x.token, "cannot take a reference to a temporary"); }
            v = operand; v.ty = reference_type(decay(operand).ty, operand.readonly);
        } else {
            v = decay(operand);
            if op == "!" { if v.ty != boolean_type() { error_at(x.token, "boolean operand required"); } if v.known { v.bits = 0; if operand.bits == 0 { v.bits = 1; } } }
            else if op == "-" || op == "~" {
                if !numeric(v.ty) { error_at(x.token, "numeric operand required"); }
                v.ty = plain_type(v.ty);
                if op == "-" && ctx.types[v.ty].kind == T_INTEGER && ctx.types[v.ty].flags & 2 != 0 && v.bits != 9223372036854775808 { error_at(x.token, "cannot negate an unsigned value"); }
                if v.known && ctx.types[v.ty].kind == T_INTEGER { if op == "-" { v.bits = 0 - v.bits; v.ty = default_integer(); } else { v.bits = ~v.bits; } }
                v.place = MaybeSymbol {};
            }
        }
    } else if tag == N_BINARY {
        let a = operand_of(check_expression(the_node(x.a), scope, MaybeType {}));
        let b = operand_of(check_expression(the_node(x.b), scope, MaybeType {}));
        let op = ctx.tokens[x.token].text;
        if op == "&&" || op == "||" { require_fit(the_node(x.a), a, boolean_type()); require_fit(the_node(x.b), b, boolean_type()); v.ty = boolean_type(); }
        else if op == "==" || op == "!=" {
            if numeric(a.ty) && numeric(b.ty) { let common = merge_numeric(a, b, x.token); require_fit(the_node(x.a), a, common); require_fit(the_node(x.b), b, common); }
            else if a.ty != b.ty && !(element_type(a.ty).past > 0 && element_type(a.ty) == element_type(b.ty)) { error_at(x.token, "equality operands have different types"); }
            v.ty = boolean_type();
        } else {
            var common = a.ty;
            if op != "<<" && op != ">>" { common = merge_numeric(a, b, x.token); }
            else if ctx.types[a.ty].kind != T_INTEGER || ctx.types[b.ty].kind != T_INTEGER { error_at(x.token, "integer shift operands required"); }
            require_fit(the_node(x.a), a, common);
            if op != "<<" && op != ">>" { require_fit(the_node(x.b), b, common); }
            v.ty = common;
            if op == "<" || op == "<=" || op == ">" || op == ">=" { v.ty = boolean_type(); }
        }
    } else if tag == N_CAST {
        let a = decay(check_expression(the_node(x.a), scope, MaybeType {})); v.ty = resolve_type(the_node(x.b), scope);
        if !numeric(a.ty) || !numeric(v.ty) { error_at(x.token, "casts require numeric types"); }
        if ctx.types[a.ty].kind == T_FLOAT && ctx.types[v.ty].kind == T_INTEGER { error_at(x.token, "not implemented yet: defined wrapping float-to-integer conversion"); }
        if is_index(v.ty) {
            if ctx.types[a.ty].kind != T_INTEGER || x.flags & 1 != 0 { error_at(x.token, "an index type takes an integer, checked"); }
            if ctx.symbols[the_symbol(ctx.types[v.ty].owner)].state != 2 { error_at(x.token, "index conversion reads an uninitialized global"); }
        } else { v.known = a.known; v.bits = a.bits; }
    } else if tag == N_MEMBER {
        let a = decay(check_expression(the_node(x.a), scope, MaybeType {}));
        if element_type(a.ty).past > 0 && (ctx.tokens[x.token].text == "len" || ctx.tokens[x.token].text == "cap") {
            if ctx.tokens[x.token].text == "cap" && (ctx.types[a.ty].kind != T_ARRAY || ctx.types[a.ty].flags != 2) { error_at(x.token, "capacity exists only on limited arrays"); }
            v.ty = default_integer();
        } else {
            if ctx.types[a.ty].kind != T_STRUCT { error_at(x.token, "member access requires a struct"); }
            let found = find_field(a.ty, x.token);
            if found.past == 0 { error_at(x.token, "unknown field"); }
            let f = the_field(found);
            ctx.nodes[n].field = found; v.ty = ctx.fielddefs[f].ty; v.root = a.root; v.place = a.place; v.readonly = a.readonly || ctx.fielddefs[f].flags & 2 != 0;
            v.held = a.held;
            var initializer = a.fields.past;
            while initializer > 0 {
                let field = ctx.edges[initializer - 1].value;
                if ctx.nodes[field].field == found {
                    let stored = value_of(the_node(ctx.nodes[field].a));
                    v.fields = stored.fields;
                    if ctx.types[v.ty].kind == T_REFERENCE || ctx.types[v.ty].kind == T_SLICE { v.root = stored.root; v.held = stored.held; v.growshrink = stored.growshrink; }
                    break;
                }
                initializer = ctx.edges[initializer - 1].next.past;
            }
            if ctx.types[v.ty].kind == T_REFERENCE || ctx.types[v.ty].kind == T_SLICE { if initializer == 0 { v.root = a.held; } v.readonly = ctx.types[v.ty].flags & 1 != 0; v.inexact = true; }
            if ctx.types[v.ty].kind == T_REFERENCE && v.root.past > 0 { v.held = ctx.symbols[the_symbol(v.root)].held; v.fields = ctx.symbols[the_symbol(v.root)].fields; }
        }
    } else if tag == N_INDEX || tag == N_SLICE {
        let a = decay(check_expression(the_node(x.a), scope, MaybeType {})); let held = element_type(a.ty);
        if held.past == 0 { error_at(x.token, "indexing requires an array or slice"); }
        let element = the_type(held);
        if ctx.types[element].size_class != 0 { error_at(x.token, "variable-size elements require sequential iteration"); }
        if x.b.past > 0 { let b = decay(check_expression(the_node(x.b), scope, MaybeType {})); if ctx.types[b.ty].kind != T_INTEGER { error_at(x.token, "index must be an integer"); } }
        if x.c.past > 0 { let c = decay(check_expression(the_node(x.c), scope, MaybeType {})); if ctx.types[c.ty].kind != T_INTEGER { error_at(x.token, "slice bound must be an integer"); } }
        v.ty = element; v.root = a.root; v.place = a.place; v.readonly = a.readonly;
        v.held = a.held;
        v.growshrink = a.growshrink;
        v.inexact = a.inexact;
        if tag == N_INDEX && (ctx.types[element].kind == T_REFERENCE || ctx.types[element].kind == T_SLICE) { v.root = a.held; v.inexact = true; }
        if tag == N_SLICE { v.ty = slice_type(element, a.readonly); v.place = MaybeSymbol {}; }
    } else if tag == N_ARRAY || tag == N_FILL || tag == N_LIMITED { v = check_array(n, scope, expected); }
    else if tag == N_CONSTRUCT { v = check_construct(n, scope); }
    else if tag == N_CALL { v = check_call(n, scope); }
    else if tag == N_BLOCK { v = check_block(n, scope, expected); }
    else if tag == N_IF {
        let c = decay(check_expression(the_node(x.a), scope, MaybeType {})); require_fit(the_node(x.a), c, boolean_type());
        let a = check_expression(the_node(x.b), scope, expected);
        if x.c.past > 0 {
            let b = check_expression(the_node(x.c), scope, expected);
            v = a;
            if ctx.types[a.ty].kind == T_BOTTOM { v = b; }
            else if ctx.types[b.ty].kind != T_BOTTOM && a.ty != b.ty {
                if fits(b, a.ty) { require_fit(the_node(x.c), b, a.ty); }
                else if fits(a, b.ty) { v.ty = b.ty; require_fit(the_node(x.b), a, b.ty); }
                else { error_at(x.token, "branches have incompatible types"); }
            }
            if root_depth(b.root) > root_depth(v.root) { v.root = b.root; }
            if root_depth(b.held) > root_depth(v.held) { v.held = b.held; }
            if b.fields != v.fields { v.fields = MaybeEdge {}; }
            v.readonly = a.readonly || b.readonly;
            v.growshrink = a.growshrink || b.growshrink;
            v.inexact = a.inexact || b.inexact || a.root != b.root;
            v.place = MaybeSymbol {}; v.known = false;
        }
    } else if tag == N_WHILE || tag == N_FOR || tag == N_LOOP || tag == N_EARLY { v = check_loop(n, scope); }
    else if tag == N_RETURN {
        if now.checking_function.past == 0 { error_at(x.token, "return outside a function"); }
        if x.a.past > 0 { error_at(x.token, "not implemented yet: long-distance returns"); }
        let expected_result = ctx.specializations[the_spec(now.checking_function)].result;
        let e = first_child(n);
        if child_count(n) > 1 { error_at(x.token, "not implemented yet: multiple results"); }
        var result = Value {};
        if e.past > 0 { result = check_expression(the_node(e), scope, expected_result); }
        check_return(e, result, the_spec(now.checking_function), x.token);
        v.ty = bottom_type();
    } else if tag == N_BREAK || tag == N_CONTINUE {
        if now.loop_depth == 0 { error_at(x.token, "loop exit outside a loop or block"); }
        if x.first.past > 0 { error_at(x.token, "not implemented yet: value-producing break"); }
        v.ty = bottom_type();
    } else if tag == N_EXPR_STMT { let inner = check_expression(the_node(x.a), scope, MaybeType {}); if ctx.types[inner.ty].kind == T_BOTTOM { v = inner; } }
    else if tag == N_BIND { check_binding(n, scope); }
    else if tag == N_ASSIGN { check_assignment(n, scope); }
    else if tag == N_FUNCTION {
        let s = the_symbol(ctx.nodes[n].symbol);
        ctx.symbols[s].state = 2; ctx.symbols[s].capture_limit = ctx.symbols.len;
    }
    else { error_at(x.token, str("not implemented yet: expression tag ", tag)); }
    let function_body = tag == N_BLOCK && now.checking_function.past > 0 && ctx.specializations[the_spec(now.checking_function)].body == some_node(n);
    if (tag == N_IF || tag == N_BLOCK) && !function_body && v.ty != 0 && ctx.types[v.ty].kind != T_BOTTOM {
        if expected.past > 0 && ctx.types[the_type(expected)].kind == T_REFERENCE {
            require_fit(n, v, the_type(expected)); v.ty = the_type(expected);
        } else {
            v = decay(v);
            if v.place.past > 0 && ctx.types[v.ty].size_class > 0 { error_at(x.token, "nonfixed storage is not copied implicitly by a control expression; use copy or a reference destination"); }
        }
        v.place = MaybeSymbol {};
    }
    if (tag == N_ARRAY || tag == N_FILL || tag == N_CONSTRUCT || tag == N_CALL || tag == N_IF || (tag == N_BLOCK && !function_body)) && (ctx.types[v.ty].kind == T_ARRAY || ctx.types[v.ty].kind == T_STRUCT) && v.place.past == 0 {
        let temporary_scope = scope_new(some_scope(scope), now.checking_function);
        ctx.symbols.push(Symbol { token: x.token, ns: MaybeToken {}, kind: 4, decl: some_node(n), scope: temporary_scope, ty: some_type(v.ty), state: 2 });
        v.root = MaybeSymbol { ctx.symbols.len as SymbolEnd };
        if tag != N_CALL || ctx.nodes[n].builtin == 27 { v.readonly = true; }
    }
    if views_grow_shrink(v.ty, content_root(v)) { v.growshrink = true; }
    return annotate(n, v);
}

recursive fn check_array(n: NodeId, scope: ScopeId, expected: MaybeType) -> Value {
    let x = ctx.nodes[n];
    var element = MaybeType {};
    if expected.past > 0 { element = element_type(the_type(expected)); }
    var count = 0;
    var root = MaybeSymbol {};
    if x.tag == N_LIMITED {
        if element.past == 0 { error_at(x.token, "limited literal needs an element type"); }
        require_fit(the_node(x.a), decay(check_expression(the_node(x.a), scope, MaybeType {})), default_integer());
        return Value { ty: the_type(array_type(the_type(element), 2, -1)) };
    }
    if x.tag == N_FILL {
        let a = decay(check_expression(the_node(x.a), scope, element));
        if element.past == 0 { element = some_type(a.ty); } else { require_fit(the_node(x.a), a, the_type(element)); }
        count = constant_integer(the_node(x.b)) as i64; root = a.root;
    } else {
        var e = x.first.past;
        while e > 0 {
            let item = ctx.edges[e - 1].value; let a = decay(check_expression(item, scope, element));
            if element.past == 0 { element = some_type(a.ty); } else { require_fit(item, a, the_type(element)); }
            let stored = received(a, the_type(element));
            check_stored_view(stored, ctx.nodes[item].token);
            root = innermost(root, content_root(stored));
            count++; e = ctx.edges[e - 1].next.past;
        }
    }
    if element.past == 0 { error_at(x.token, "empty array needs an element type"); }
    var mode = 0; if ctx.types[the_type(element)].size_class > 0 { mode = 1; }
    let ty = array_type(the_type(element), mode, count);
    if ty.past == 0 { error_at(x.token, "invalid array element type"); }
    return Value { ty: the_type(ty), held: root };
}
recursive fn check_construct(n: NodeId, scope: ScopeId) -> Value {
    let name = the_node(ctx.nodes[n].a);
    if ctx.nodes[name].tag != N_NAME { error_at(ctx.nodes[name].token, "not implemented yet: variant constructors"); }
    if lookup(name, scope, 1).past == 0 { error_at(ctx.nodes[name].token, "unknown constructor"); }
    let type_name = node(N_TYPE, ctx.nodes[name].token);
    ctx.nodes[type_name].ns = ctx.nodes[name].ns; ctx.nodes[type_name].flags = ctx.nodes[name].flags;
    ctx.nodes[type_name].first = ctx.nodes[name].first;
    let ty = resolve_type(type_name, scope);
    if ctx.types[ty].kind != T_STRUCT { error_at(ctx.nodes[n].token, "constructor needs a struct type"); }
    var f = ctx.types[ty].first.past; var e = ctx.nodes[n].first.past;
    ctx.nodes[n].first = MaybeEdge {}; ctx.nodes[n].last = MaybeEdge {};
    var root = MaybeSymbol {};
    while f > 0 {
        let field = ctx.fielddefs[f - 1];
        var init = MaybeNode {};
        if e > 0 {
            let written = ctx.edges[e - 1].value;
            if ctx.nodes[written].flags == 0 || same_name(ctx.nodes[written].token, field.token) { init = ctx.nodes[written].a; ctx.nodes[written].field.past = f; e = ctx.edges[e - 1].next.past; }
        }
        var init_scope = scope;
        if init.past == 0 {
            if field.initializer.past == 0 { error_at(ctx.nodes[n].token, str("missing field '", ctx.tokens[field.token].text, "'")); }
            init = clone_part(field.initializer);
            init_scope = ctx.types[ty].scope;
        }
        let added = node(N_INIT, field.token); ctx.nodes[added].a = init; ctx.nodes[added].field.past = f; child(n, added);
        let value = the_node(init);
        let v = check_expression(value, init_scope, some_type(field.ty)); require_fit(value, v, field.ty);
        let stored = received(v, field.ty);
        check_stored_view(stored, ctx.nodes[value].token);
        if contains_view(stored.ty) { root = innermost(root, content_root(stored)); }
        f = field.next.past;
    }
    if e > 0 { error_at(ctx.nodes[ctx.edges[e - 1].value].token, "unknown or out-of-order field initializer"); }
    return Value { ty: ty, held: root, fields: ctx.nodes[n].first };
}
recursive fn check_block(n: NodeId, parent: ScopeId, expected: MaybeType) -> Value {
    let scope = scope_new(some_scope(parent), now.checking_function);
    var declaration = ctx.nodes[n].first.past;
    while declaration > 0 {
        let d = ctx.edges[declaration - 1].value;
        if ctx.nodes[d].tag == N_FUNCTION { ctx.nodes[d].symbol = some_symbol(register_symbol(ctx.nodes[d].token, ctx.nodes[d].ns, 3, some_node(d), scope, 0)); }
        declaration = ctx.edges[declaration - 1].next.past;
    }
    var e = ctx.nodes[n].first.past;
    var terminated = false;
    while e > 0 { let statement = check_expression(ctx.edges[e - 1].value, scope, MaybeType {}); if ctx.types[statement.ty].kind == T_BOTTOM { terminated = true; } e = ctx.edges[e - 1].next.past; }
    var result = Value {};
    if ctx.nodes[n].a.past > 0 { result = check_expression(the_node(ctx.nodes[n].a), scope, expected); }
    else if terminated { result.ty = bottom_type(); }
    let root = content_root(result).past;
    if contains_view(result.ty) && root > 0 && scope_contains(scope, ctx.symbols[root - 1].scope) { error_at(ctx.nodes[n].token, "block result refers to a local or temporary that has ended"); }
    return result;
}
recursive fn check_binding(n: NodeId, scope: ScopeId) {
    if child_count(n) != 1 { error_at(ctx.nodes[n].token, "not implemented yet: multiple bindings"); }
    let name = the_node(first_child(n));
    if scope != 0 { ctx.nodes[name].symbol = some_symbol(register_symbol(ctx.nodes[name].token, ctx.nodes[name].ns, 2, some_node(n), scope, ctx.nodes[n].flags)); }
    let s = the_symbol(ctx.nodes[name].symbol);
    var written = MaybeType {};
    if ctx.nodes[n].a.past > 0 { written = some_type(resolve_type(the_node(ctx.nodes[n].a), scope)); }
    if ctx.nodes[n].b.past == 0 {
        if written.past == 0 { error_at(ctx.nodes[n].token, "uninitialized variable needs a type"); }
        ctx.symbols[s].ty = written; return;
    }
    let init = the_node(first_child(the_node(ctx.nodes[n].b)));
    let raw = check_expression(init, scope, written);
    if ctx.types[raw.ty].kind == T_BOTTOM || raw.ty == 0 { error_at(ctx.nodes[init].token, "initializer has no value"); }
    var v = decay(raw);
    var declared = v.ty;
    if written.past > 0 { declared = the_type(written); }
    else if ctx.nodes[n].flags & 16 != 0 || ((v.place.past > 0 || ctx.types[raw.ty].kind == T_REFERENCE) && ctx.types[v.ty].size_class > 0) || (ctx.nodes[init].tag == N_UNARY && ctx.tokens[ctx.nodes[init].token].text == "&") { declared = reference_type(v.ty, v.readonly); }
    if ctx.types[declared].kind == T_REFERENCE { v = raw; }
    if ctx.types[declared].size_class > 0 && (raw.place.past > 0 || ctx.types[raw.ty].kind == T_REFERENCE) { error_at(ctx.nodes[init].token, "nonfixed storage is not copied implicitly; use copy or bind by reference"); }
    if ctx.types[declared].size_class == SIZE_ROOT && (scope != 0 || ctx.nodes[init].tag != N_CONSTRUCT) { error_at(ctx.nodes[n].token, "not implemented yet: a root struct other than a global made by a literal"); }
    require_fit(init, v, declared);
    ctx.symbols[s].ty = some_type(declared); ctx.symbols[s].state = 2; ctx.symbols[s].root = v.root;
    ctx.symbols[s].held = v.held;
    ctx.symbols[s].fields = raw.fields;
    ctx.symbols[s].growshrink = raw.growshrink;
    ctx.symbols[s].inexact = raw.inexact;
    ctx.symbols[s].readonly = syntax_readonly(ctx.nodes[n].a, scope) || ((ctx.types[declared].kind == T_REFERENCE || ctx.types[declared].kind == T_SLICE) && raw.readonly);
    if ctx.nodes[n].flags & 1 == 0 && ctx.nodes[init].tag == N_MEMBER && ctx.tokens[ctx.nodes[init].token].text == "len" {
        let receiver = the_node(ctx.nodes[init].a);
        let owner = decay(value_of(receiver));
        if owner.root.past > 0 && ctx.types[owner.ty].kind == T_ARRAY && ctx.types[owner.ty].flags == 4 && stable_array_path(receiver) { ctx.symbols[s].length_root = owner.root; ctx.symbols[s].length_type = some_type(owner.ty); }
    }
    if ctx.nodes[n].flags & 1 == 0 && v.known { ctx.symbols[s].known = true; ctx.symbols[s].bits = v.bits; }
    store_lifetime(Value { ty: declared, root: v.root, held: v.held }, some_symbol(s), ctx.nodes[n].token);
}
recursive fn check_assignment(n: NodeId, scope: ScopeId) {
    let x = ctx.nodes[n];
    let target = the_node(x.a);
    let raw = check_expression(target, scope, MaybeType {}); let dest = decay(raw);
    if dest.place.past == 0 { error_at(x.token, "assignment requires a stored value"); }
    let place = the_symbol(dest.place);
    let tag = ctx.nodes[target].tag;
    let direct = tag == N_NAME && ctx.types[raw.ty].kind != T_REFERENCE;
    var slice_slot = direct && ctx.types[raw.ty].kind == T_SLICE;
    if ctx.types[raw.ty].kind == T_SLICE && (tag == N_MEMBER || tag == N_INDEX) { slice_slot = !ctx.nodes[the_node(ctx.nodes[target].a)].readonly; }
    if dest.readonly && !direct && !slice_slot { error_at(x.token, "cannot write through read-only storage"); }
    if direct && ctx.symbols[place].flags & 1 == 0 { error_at(x.token, "cannot reassign a let binding"); }
    if ctx.types[dest.ty].size_class == 1 { error_at(x.token, "cannot replace a variable-size value"); }
    if ctx.tokens[x.token].text == ".=" {
        if ctx.types[raw.ty].kind != T_REFERENCE { error_at(x.token, ".= rebinds references only"); }
        error_at(x.token, "not implemented yet: reference rebinding analysis");
    }
    if ctx.types[dest.ty].size_class >= 2 { error_at(x.token, "not implemented yet: whole resizable assignment analysis"); }
    if is_index(dest.ty) && ctx.tokens[x.token].text != "=" { error_at(x.token, "an index cannot be computed in place; make one with `as`"); }
    if ctx.symbols[place].flags & 32 != 0 { error_at(x.token, "cannot write a by-value iteration binding"); }
    if tag == N_MEMBER && ctx.nodes[target].field.past > 0 && ctx.fielddefs[the_field(ctx.nodes[target].field)].flags & 1 != 0 { error_at(x.token, "cannot reassign a let field"); }
    if x.b.past > 0 {
        let source = the_node(x.b);
        if tag != N_NAME { ctx.nodes[source].standalone = false; }
        let rhs = check_expression(source, scope, some_type(dest.ty));
        if !direct { check_stored_view(received(rhs, dest.ty), x.token); }
        require_fit(source, rhs, dest.ty);
        store_lifetime(received(rhs, dest.ty), if direct { dest.place } else { dest.root }, x.token);
        if direct && ctx.types[dest.ty].kind == T_SLICE && root_depth(rhs.root) >= root_depth(ctx.symbols[place].root) { ctx.symbols[place].root = rhs.root; }
        if direct { ctx.symbols[place].growshrink = ctx.symbols[place].growshrink || rhs.growshrink; }
    } else if ctx.types[dest.ty].kind != T_INTEGER { error_at(x.token, "increment requires an integer"); }
    ctx.symbols[place].known = false;
    // Updating an aggregate invalidates a remembered constructor mapping.
    if ctx.types[dest.ty].kind == T_STRUCT { ctx.symbols[place].fields = MaybeEdge {}; }
}
recursive fn check_loop(n: NodeId, scope: ScopeId) -> Value {
    let x = ctx.nodes[n];
    now.loop_depth++;
    if x.tag == N_WHILE { require_fit(the_node(x.a), decay(check_expression(the_node(x.a), scope, MaybeType {})), boolean_type()); check_expression(the_node(x.b), scope, some_type(void_type())); }
    else if x.tag == N_LOOP || x.tag == N_EARLY { check_expression(the_node(x.a), scope, some_type(void_type())); }
    else {
        let inner = scope_new(some_scope(scope), now.checking_function);
        let name = the_node(x.a); let over = the_node(x.b);
        var binding_type = default_integer();
        var root = MaybeSymbol {};
        if ctx.nodes[over].tag == N_RANGE {
            let a = decay(check_expression(the_node(ctx.nodes[over].a), scope, MaybeType {}));
            let b = decay(check_expression(the_node(ctx.nodes[over].b), scope, MaybeType {}));
            if is_index(a.ty) && is_index(b.ty) { error_at(x.token, "not implemented yet: a range of indices"); }
            binding_type = merge_numeric(operand_of(a), operand_of(b), x.token);
            ctx.nodes[over].ty = some_type(binding_type);
        } else {
            let iterable = decay(check_expression(over, scope, MaybeType {}));
            let element = element_type(iterable.ty); root = iterable.root;
            if element.past == 0 {
                binding_type = iterable.ty;
                if ctx.types[binding_type].kind != T_INTEGER { error_at(x.token, "for requires an integer or array"); }
                if is_index(binding_type) { error_at(x.token, "not implemented yet: a range of indices"); }
            } else {
                binding_type = the_type(element);
                if x.flags & 1 != 0 || ctx.types[binding_type].size_class > 0 { binding_type = reference_type(binding_type, iterable.readonly); }
            }
        }
        let s = register_symbol(ctx.nodes[name].token, MaybeToken {}, 2, some_node(n), inner, if ctx.types[binding_type].kind == T_REFERENCE { 0 } else { 32 });
        ctx.symbols[s].ty = some_type(binding_type); ctx.symbols[s].root = root; ctx.symbols[s].state = 2; ctx.nodes[name].symbol = some_symbol(s);
        let counter = x.first.past;
        if counter > 0 {
            let index = ctx.edges[counter - 1].value; let i = register_symbol(ctx.nodes[index].token, MaybeToken {}, 2, some_node(n), inner, 0);
            ctx.symbols[i].ty = some_type(default_integer()); ctx.symbols[i].state = 2; ctx.nodes[index].symbol = some_symbol(i);
        }
        check_expression(the_node(x.c), inner, some_type(void_type()));
    }
    now.loop_depth--;
    return Value {};
}
fn check_return(n: MaybeNode, raw: Value, spec: SpecId, token: TokenId) {
    var v = raw;
    let place = v.place.past; let own = some_spec(spec);
    let own_local = place > 0 && ctx.scopes[ctx.symbols[place - 1].scope].function == own && ctx.types[symbol_type((place - 1) as SymbolId)].kind != T_REFERENCE;
    if ctx.specializations[spec].result.past == 0 {
        let value = decay(v);
        var inferred = value.ty;
        let explicit_ref = n.past > 0 && ctx.nodes[the_node(n)].tag == N_UNARY && ctx.tokens[ctx.nodes[the_node(n)].token].text == "&";
        if explicit_ref || (ctx.types[value.ty].size_class > 0 && (ctx.types[v.ty].kind == T_REFERENCE || (place > 0 && !own_local))) { inferred = reference_type(value.ty, v.readonly); }
        ctx.specializations[spec].result = some_type(inferred);
    }
    let target = the_type(ctx.specializations[spec].result);
    if ctx.types[target].kind != T_REFERENCE { v = decay(v); }
    if ctx.types[target].size_class > 0 && place > 0 && !own_local { error_at(token, "returning nonfixed storage by value requires an explicit copy"); }
    let decl = the_node(ctx.symbols[ctx.specializations[spec].symbol].decl);
    if ctx.specializations[spec].in_cycle && ctx.nodes[decl].b.past == 0 && ctx.types[target].kind == T_REFERENCE { error_at(token, "a recursive cycle needs an explicit reference result type"); }
    if n.past > 0 { require_fit(the_node(n), v, target); }
    else if target != 0 { error_at(token, "missing return value"); }
    let root = content_root(received(v, target));
    if contains_view(target) && root.past > 0 && ctx.scopes[ctx.symbols[the_symbol(root)].scope].function == own { error_at(token, "returned reference refers to a local"); }
    let bound = ctx.specializations[spec].result_root;
    if contains_view(target) && ctx.specializations[spec].result_used {
        if root_depth(root) > root_depth(bound) || (v.growshrink && !ctx.specializations[spec].result_growshrink) { error_at(token, "return weakens the provenance already used by a recursive call"); }
        if root != bound && v.inexact && place > 0 && ctx.symbols[place - 1].scope != 0 && ctx.scopes[ctx.symbols[place - 1].scope].function != own { error_at(token, "not implemented yet: recursive result gains a captured inexact reference"); }
    }
    // Each return must be safe on its own. A merged result is bounded by
    // the innermost owner, rather than forcing all paths to one arena.
    ctx.specializations[spec].result_root = innermost(bound, root);
    if !ctx.specializations[spec].return_seen { ctx.specializations[spec].result_fields = v.fields; }
    else if ctx.specializations[spec].result_fields != v.fields { ctx.specializations[spec].result_fields = MaybeEdge {}; }
    ctx.specializations[spec].return_seen = true;
    ctx.specializations[spec].result_readonly = ctx.specializations[spec].result_readonly || v.readonly;
    ctx.specializations[spec].result_growshrink = ctx.specializations[spec].result_growshrink || v.growshrink;
    ctx.specializations[spec].result_inexact = ctx.specializations[spec].result_inexact || v.inexact;
}

// The emitter zero-fills default<T>(). Zero need not name an element of
// an index type's array, even when the index is part of a larger value.
recursive fn contains_index(ty: TypeId) -> bool {
    let t = ctx.types[ty];
    if t.kind == T_ARRAY && t.flags == 0 && t.count > 0 { return contains_index(the_type(t.element)); }
    var f = t.first.past;
    while f > 0 {
        if contains_index(ctx.fielddefs[f - 1].ty) { return true; }
        f = ctx.fielddefs[f - 1].next.past;
    }
    return is_index(ty);
}

recursive fn check_call(n: NodeId, scope: ScopeId) -> Value {
    let callee = the_node(ctx.nodes[n].a);
    let token = ctx.nodes[n].token;
    let member = ctx.nodes[callee].tag == N_MEMBER;
    let name = ctx.tokens[ctx.nodes[callee].token].text;
    var receiver = Value {};
    let array_method = member && (name == "push" || name == "append" || name == "resize" || name == "clear" || name == "pop");
    if array_method { receiver = check_expression(the_node(ctx.nodes[callee].a), scope, MaybeType {}); }
    // Builtin arguments are checked with their construction destination.
    if array_method && element_type(receiver.ty).past > 0 {
        let array = decay(receiver); let element = the_type(element_type(array.ty));
        if (name == "resize" || name == "clear" || name == "pop") && !ctx.nodes[n].standalone { error_at(token, "not implemented yet: shrinking within a larger expression"); }
        if array.readonly { error_at(ctx.nodes[callee].token, "cannot mutate a read-only array"); }
        if ctx.types[array.ty].kind != T_ARRAY || ctx.types[array.ty].flags < 2 { error_at(ctx.nodes[callee].token, "operation requires a growable array"); }
        let count = child_count(n);
        if name == "push" {
            if count != 1 { error_at(token, "push takes one element"); }
            let arg = the_node(first_child(n)); let v = check_expression(arg, scope, some_type(element)); require_fit(arg, v, element); store_in_array(received(v, element), array, scope, token);
            ctx.nodes[n].builtin = 10; return Value { ty: reference_type(element, false), root: array.root, place: array.place };
        }
        if name == "append" {
            if count != 1 { error_at(token, "append takes one array or slice"); }
            let arg = the_node(first_child(n)); let v = decay(check_expression(arg, scope, array_type(element, 3, -1)));
            if element_type(v.ty) != some_type(element) { error_at(ctx.nodes[arg].token, "append element type mismatch"); }
            if ctx.types[v.ty].size_class == 2 && v.place.past == 0 { error_at(ctx.nodes[arg].token, "not implemented yet: constructed append result analysis"); }
            store_in_array(Value { ty: element, root: v.held, held: v.held }, array, scope, token); ctx.nodes[n].builtin = 11;
        } else if name == "resize" {
            if count < 1 || count > 2 { error_at(token, "resize takes a length and optional fill"); }
            let length = the_node(first_child(n)); require_fit(length, decay(check_expression(length, scope, MaybeType {})), default_integer());
            var balanced = false;
            if ctx.types[array.ty].flags == 4 && ctx.nodes[length].tag == N_NAME {
                let mark = ctx.symbols[the_symbol(ctx.nodes[length].symbol)];
                balanced = mark.length_root == array.root && mark.length_type == some_type(array.ty) && ctx.scopes[mark.scope].function == now.checking_function && stable_array_path(the_node(ctx.nodes[callee].a));
            }
            shrink_array(array, scope, token, balanced);
            if count == 2 { let fill = second_child(n); require_fit(fill, check_expression(fill, scope, some_type(element)), element); }
            ctx.nodes[n].builtin = 12;
        } else {
            shrink_array(array, scope, token, false);
            if count != 0 { error_at(token, str(name, " takes no arguments")); }
            if name == "pop" { ctx.nodes[n].builtin = 14; return Value { ty: element }; }
            ctx.nodes[n].builtin = 13;
        }
        return Value {};
    }
    if !member && (name == "print" || name == "str" || name == "format") {
        var e = ctx.nodes[n].first.past;
        if name == "format" {
            if e == 0 { error_at(token, "format needs a destination"); }
            let out = decay(check_expression(the_node(first_child(n)), scope, MaybeType {}));
            if element_type(out.ty) != some_type(byte_type()) || out.readonly { error_at(token, "format needs a writable byte builder"); }
            if e > 0 { e = ctx.edges[e - 1].next.past; }
        }
        while e > 0 { check_expression(ctx.edges[e - 1].value, scope, MaybeType {}); e = ctx.edges[e - 1].next.past; }
        if name == "str" { ctx.nodes[n].builtin = 21; return Value { ty: text_type() }; }
        if name == "print" { ctx.nodes[n].builtin = 20; } else { ctx.nodes[n].builtin = 22; }
        return Value {};
    }
    if !member && (name == "assert" || name == "abort" || name == "exit" || name == "copy" || name == "default") {
        if name == "default" {
            let t = first_child(callee); if t.past == 0 { error_at(token, "default requires a type argument"); }
            let ty = resolve_type(the_node(t), scope);
            if contains_index(ty) { error_at(token, "cannot zero-fill an index type"); }
            ctx.nodes[n].builtin = 27; return Value { ty: ty };
        }
        if child_count(n) != 1 { error_at(token, "builtin takes one argument"); }
        let arg = the_node(first_child(n)); let raw = check_expression(arg, scope, MaybeType {}); let v = decay(raw);
        if name == "assert" { require_fit(arg, v, boolean_type()); ctx.nodes[n].builtin = 23; return Value {}; }
        if name == "copy" { if (v.place.past == 0 && ctx.types[raw.ty].kind != T_REFERENCE) || ctx.types[v.ty].kind == T_SLICE { error_at(ctx.nodes[arg].token, "copy requires an owned stored value or its reference"); } ctx.nodes[n].builtin = 26; var result = v; result.place = MaybeSymbol {}; result.readonly = false; return result; }
        if name == "exit" { require_fit(arg, v, default_integer()); ctx.nodes[n].builtin = 25; }
        else { if element_type(v.ty) != some_type(byte_type()) { error_at(token, "abort requires text"); } ctx.nodes[n].builtin = 24; }
        return Value { ty: bottom_type() };
    }
    if member {
        // Lower UFCS once to a normal call. The receiver stays first, so both
        // type checking and generated evaluation keep source argument order.
        let function = node(N_NAME, ctx.nodes[callee].token);
        ctx.nodes[function].ns = ctx.nodes[callee].ns;
        ctx.nodes[function].first = ctx.nodes[callee].first; ctx.nodes[function].last = ctx.nodes[callee].last;
        ctx.edges.push(Edge { value: the_node(ctx.nodes[callee].a), next: ctx.nodes[n].first });
        let edge = MaybeEdge { ctx.edges.len as EdgeEnd };
        ctx.nodes[n].first = edge; if ctx.nodes[n].last.past == 0 { ctx.nodes[n].last = edge; }
        ctx.nodes[n].a = some_node(function);
        if array_method { ctx.nodes[n].flags |= 256; }
        return check_call(n, scope);
    }
    let found = lookup(callee, scope, 3);
    if found.past == 0 { error_at(ctx.nodes[callee].token, str("unknown function '", name, "'")); }
    let s = the_symbol(found);
    if ctx.symbols[s].scope != 0 && ctx.symbols[s].state != 2 { error_at(ctx.nodes[callee].token, "nested function called before its declaration is reached"); }
    let concrete = resolve_overload(s, n, scope);
    let id = check_function(concrete, some_node(n), scope);
    ctx.checked_calls.push(CheckedCall { node: n, scope: scope, callee: id });
    check_shrinks(id, n, scope);
    ctx.nodes[n].callee = some_spec(id);
    let spec = ctx.specializations[id];
    return Value { ty: the_type(spec.result), root: spec.result_root, readonly: spec.result_readonly, growshrink: spec.result_growshrink, inexact: spec.result_inexact, held: spec.result_root, fields: spec.result_fields };
}
recursive fn check_function(symbol: SymbolId, call: MaybeNode, caller_scope: ScopeId) -> SpecId {
    let decl = the_node(ctx.symbols[symbol].decl);
    if ctx.nodes[decl].first.past > 0 { error_at(ctx.nodes[decl].token, "not implemented yet: generic functions"); }
    let params = the_node(ctx.nodes[decl].a);
    // Where there is no call, its flags are of no argument.
    var arguments = MaybeEdge {}; var call_flags = 0;
    if call.past > 0 {
        let c = the_node(call);
        if child_count(params) != child_count(c) { error_at(ctx.nodes[c].token, "argument count mismatch"); }
        arguments = ctx.nodes[c].first; call_flags = ctx.nodes[c].flags;
    }
    var actual = arguments.past;
    var p = ctx.nodes[params].first.past;
    while p > 0 {
        let parameter = ctx.edges[p - 1].value;
        if ctx.nodes[parameter].a.past == 0 { error_at(ctx.nodes[parameter].token, "not implemented yet: inferred parameter types"); }
        let expected = resolve_type(the_node(ctx.nodes[parameter].a), ctx.symbols[symbol].scope);
        if actual > 0 {
            let arg = ctx.edges[actual - 1].value;
            let v = if call_flags & 512 != 0 || (actual == arguments.past && call_flags & 256 != 0) { value_of(arg) } else { check_expression(arg, caller_scope, some_type(expected)) };
            require_fit(arg, v, expected);
            if ctx.types[expected].size_class > 0 && v.place.past > 0 { error_at(ctx.nodes[arg].token, "nonfixed value parameter needs a fresh value or explicit copy"); }
            actual = ctx.edges[actual - 1].next.past;
        }
        p = ctx.edges[p - 1].next.past;
    }
    // A provisional record closes recursion before the body is checked.
    for existing, i in ctx.specializations {
        if existing.symbol == symbol {
            let same_id = i as SpecId;
            var same = true;
            var pe = ctx.nodes[existing.parameters].first.past;
            var ae = arguments.past;
            while pe > 0 && ae > 0 {
                let ps = ctx.symbols[the_symbol(ctx.nodes[ctx.edges[pe - 1].value].symbol)];
                let pt = the_type(ps.ty);
                let av = value_of(ctx.edges[ae - 1].value);
                if ps.growshrink != av.growshrink && !(existing.state == 1 && !av.growshrink) { same = false; }
                if ctx.types[pt].kind == T_REFERENCE || ctx.types[pt].kind == T_SLICE {
                    if ps.root != av.root { same = false; }
                    if ctx.types[pt].flags & 1 == 0 && ps.readonly != av.readonly { same = false; }
                } else if contains_view(pt) && ps.held != av.held {
                    // A holder passed by value can contain longer-lived views
                    // than the body's conservative bound, including literals.
                    // Array references still retain their storage identity.
                    if existing.state != 1 || !root_outlives(av.held, ps.held) { same = false; }
                }
                pe = ctx.edges[pe - 1].next.past; ae = ctx.edges[ae - 1].next.past;
            }
            if existing.state != 1 { if !same { continue; } return same_id; }
            if !same { error_at(ctx.nodes[the_node(call)].token, "not implemented yet: recursive arguments broaden reference provenance"); }
            if ctx.nodes[decl].flags & 1 == 0 { error_at(ctx.nodes[decl].token, "recursive cycle requires recursive fn"); }
            var cycle = now.checking_function.past;
            while cycle > 0 {
                ctx.specializations[cycle - 1].in_cycle = true;
                let member = ctx.specializations[cycle - 1];
                let cycle_decl = the_node(ctx.symbols[member.symbol].decl);
                if ctx.nodes[cycle_decl].b.past == 0 && member.result.past > 0 && ctx.types[the_type(member.result)].kind == T_REFERENCE { error_at(ctx.nodes[cycle_decl].token, "a recursive cycle needs an explicit reference result type"); }
                if cycle - 1 == same_id { break; } cycle = member.caller.past;
            }
            if existing.result.past == 0 { ctx.specializations[same_id].result = some_type(void_type()); }
            if contains_view(the_type(ctx.specializations[same_id].result)) {
                if !existing.return_seen { error_at(ctx.nodes[the_node(call)].token, "not implemented yet: recursive reference result before a checked return"); }
                ctx.specializations[same_id].result_used = true;
            }
            return same_id;
        }
    }
    var result = MaybeType {};
    if ctx.nodes[decl].b.past > 0 {
        let results = the_node(ctx.nodes[decl].b);
        if child_count(results) > 1 { error_at(ctx.nodes[decl].token, "not implemented yet: multiple return values"); }
        result = some_type(resolve_type(the_node(first_child(results)), ctx.symbols[symbol].scope));
    }
    let scope = scope_new(some_scope(ctx.symbols[symbol].scope), MaybeSpec {});
    if ctx.scopes[scope].depth <= ctx.scopes[caller_scope].depth { ctx.scopes[scope].depth = ctx.scopes[caller_scope].depth + 1; }
    let body = clone_part(ctx.nodes[decl].c);
    let specialized_params = clone_tree(params);
    ctx.specializations.push(Specialization { symbol: symbol, body: body, scope: scope, result: result, state: 1, parameters: specialized_params, caller: now.checking_function });
    let id = (ctx.specializations.len - 1) as SpecId;
    ctx.scopes[scope].function = some_spec(id);
    p = ctx.nodes[specialized_params].first.past; actual = arguments.past;
    while p > 0 {
        let param = ctx.edges[p - 1].value;
        let s = register_symbol(ctx.nodes[param].token, MaybeToken {}, 2, some_node(param), scope, ctx.nodes[param].flags);
        let ty = resolve_type(the_node(ctx.nodes[param].a), scope); ctx.symbols[s].ty = some_type(ty); ctx.symbols[s].state = 2;
        ctx.symbols[s].readonly = syntax_readonly(ctx.nodes[param].a, scope);
        if actual > 0 {
            let argument = ctx.nodes[ctx.edges[actual - 1].value];
            ctx.symbols[s].root = argument.root; ctx.symbols[s].held = argument.held; ctx.symbols[s].fields = argument.fields;
            // A by-value holder's fields may differ in another activation.
            if ctx.types[ty].kind != T_REFERENCE && ctx.types[ty].kind != T_SLICE && contains_view(ty) { ctx.symbols[s].fields = MaybeEdge {}; }
            ctx.symbols[s].growshrink = argument.growshrink;
            ctx.symbols[s].inexact = argument.inexact;
            if ctx.types[ty].kind == T_REFERENCE || ctx.types[ty].kind == T_SLICE { ctx.symbols[s].readonly = ctx.symbols[s].readonly || argument.readonly; }
            actual = ctx.edges[actual - 1].next.past;
        }
        ctx.nodes[param].symbol = some_symbol(s); p = ctx.edges[p - 1].next.past;
    }
    if ctx.nodes[decl].flags & 2 == 0 {
        let previous = now.checking_function; let previous_loop = now.loop_depth;
        now.checking_function = some_spec(id); now.loop_depth = 0;
        let content = the_node(body);
        let tail = check_expression(content, scope, result);
        if ctx.types[tail.ty].kind != T_BOTTOM { check_return(ctx.nodes[content].a, tail, id, ctx.nodes[decl].token); }
        now.checking_function = previous; now.loop_depth = previous_loop;
    }
    if ctx.specializations[id].result.past == 0 { ctx.specializations[id].result = some_type(void_type()); }
    ctx.specializations[id].state = 2;
    return id;
}
fn check_program() {
    for n in ctx.declarations { if ctx.nodes[n].tag == N_FUNCTION && ctx.tokens[ctx.nodes[n].token].text == "format" { error_at(ctx.nodes[n].token, "not implemented yet: custom formatting dispatch"); } }
    initialization_order(0 as SourceId);
    for n in ctx.global_order { check_binding(n, global_scope()); }
    var main_symbol = MaybeSymbol {};
    for s, i in ctx.symbols { if s.scope == 0 && s.kind == 3 && s.ns.past == 0 && ctx.tokens[s.token].text == "main" { main_symbol = some_symbol(i as SymbolId); } }
    if main_symbol.past == 0 { write_stderr("error: no root-file main function\n"); exit(1); }
    check_function(the_symbol(main_symbol), MaybeNode {}, global_scope());
    // Fully annotated, non-generic top-level bodies are checked even unused.
    // Generic and nested declarations remain demand-driven.
    let original_symbols = ctx.symbols.len;
    for i in original_symbols {
        let s = ctx.symbols[i];
        if s.scope != 0 || (s.kind != 1 && s.kind != 3) { continue; }
        let n = the_node(s.decl); let d = ctx.nodes[n];
        if d.tag == N_ALIAS { resolve_type(the_node(d.a), global_scope()); }
        if d.tag == N_STRUCT && ctx.nodes[the_node(d.a)].first.past == 0 { struct_type(n, global_scope()); }
        if s.kind == 3 && d.first.past == 0 && d.flags & 2 == 0 {
            var typed = true;
            var e = ctx.nodes[the_node(d.a)].first.past;
            while e > 0 { if ctx.nodes[ctx.edges[e - 1].value].a.past == 0 { typed = false; } e = ctx.edges[e - 1].next.past; }
            if typed { check_function(i as SymbolId, MaybeNode {}, global_scope()); }
        }
    }
    // Replay after bodies have closed, including recursive back edges whose
    // eventual shrink effects were not known on the first traversal.
    var changed = true;
    while changed {
        let before = now.effect_revision;
        for call in ctx.checked_calls {
            now.checking_function = ctx.scopes[call.scope].function;
            check_shrinks(call.callee, call.node, call.scope);
        }
        changed = now.effect_revision != before;
    }
    now.checking_function = MaybeSpec {};
    check_index_types();
    for call in ctx.checked_calls {
        let caller = ctx.scopes[call.scope].function;
        now.visit++;
        if caller.past > 0 && reaches_function(call.callee, the_spec(caller), now.visit) {
            for local in ctx.symbols {
                if local.kind == 2 && local.ty.past > 0 && ctx.scopes[local.scope].function == caller && ctx.types[the_type(local.ty)].size_class > 0 && scope_contains(local.scope, call.scope) { error_at(ctx.nodes[call.node].token, "call into a recursive cycle while nonfixed local is in scope"); }
            }
        }
    }
}
// The field that an index type's array is, or none where it is the global.
fn index_part(t: Type) -> MaybeField {
    if t.part.past == 0 { return MaybeField {}; }
    let found = find_field(symbol_type(the_symbol(t.owner)), the_token(t.part));
    if found.past == 0 { error_at(the_token(t.part), "an index type names a field that is not there"); }
    return found;
}
// An index is checked where it is made, which holds later because the array
// never gets shorter. A shrink is of a root and an element type here, so
// this also rejects shrinking a field beside the named one of its type.
fn check_index_types() {
    for t in ctx.types {
        if t.owner.past == 0 { continue; }
        let token = ctx.symbols[the_symbol(t.owner)].token;
        let part = index_part(t);
        let array = ctx.types[if part.past > 0 { ctx.fielddefs[the_field(part)].ty } else { symbol_type(the_symbol(t.owner)) }];
        if array.kind != T_ARRAY || (array.flags != 0 && array.flags != 3) { error_at(token, "an index type needs a fixed-size or grow-only array"); }
        for s in ctx.shrinks {
            if some_symbol(s.root) == t.owner && some_type(s.element) == array.element { error_at(token, "an index type names an array that is shrunk"); }
        }
    }
}
recursive fn stable_array_path(n: NodeId) -> bool {
    let x = ctx.nodes[n];
    if x.tag == N_NAME { let s = the_symbol(x.symbol); return ctx.types[symbol_type(s)].kind != T_REFERENCE || ctx.symbols[s].flags & 1 == 0; }
    if x.tag == N_MEMBER { return ctx.types[the_type(x.ty)].kind != T_REFERENCE && stable_array_path(the_node(x.a)); }
    return false;
}
recursive fn reaches_function(from: SpecId, target: SpecId, visit: i64) -> bool {
    if from == target { return true; }
    if ctx.specializations[from].visit == visit { return false; }
    ctx.specializations[from].visit = visit;
    let caller = some_spec(from);
    for call in ctx.checked_calls { if ctx.scopes[call.scope].function == caller && reaches_function(call.callee, target, visit) { return true; } }
    return false;
}
recursive fn initialization_order(file: SourceId) {
    if ctx.sources[file].visited { return; }
    ctx.sources[file].visited = true;
    for i in ctx.imports { if i.from == file { initialization_order(i.to); } }
    for n in ctx.declarations {
        if ctx.tokens[ctx.nodes[n].token].file == file && ctx.nodes[n].tag == N_BIND { ctx.global_order.push(n); }
    }
}
