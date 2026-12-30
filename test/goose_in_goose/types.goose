// Canonical semantic types and lexical symbols. Syntax type expressions stay
// immutable; nominal declarations are resolved lazily with cycle detection.
const T_VOID = 0;
const T_INTEGER = 1;
const T_FLOAT = 2;
const T_BOOL = 3;
const T_STRUCT = 4;
const T_ARRAY = 5;
const T_SLICE = 6;
const T_REFERENCE = 7;
const T_VARINT = 8;
const T_BOTTOM = 9;

// The flags of an integer type. An index or bound type is one that names an
// array, a global or a field of one, by the global's symbol and the token
// that first named the field.
const INT_UNSIGNED = 2;
const INT_INDEX = 4;
const INT_BOUND = 8;

struct Type {
    kind: i64,
    element: MaybeType = MaybeType {},
    count: i64 = 0,
    flags: i64 = 0,
    decl: MaybeNode = MaybeNode {},
    owner: MaybeSymbol = MaybeSymbol {},
    part: MaybeToken = MaybeToken {},
    bytes: i64 = 0,
    size_class: i64 = 0,
    first: MaybeField = MaybeField {},
    state: i64 = 0,
    template: MaybeNode = MaybeNode {},
    arguments: MaybeTypeEdge = MaybeTypeEdge {},
    scope: ScopeId = 0 as ScopeId,
    view_visit: i64 = 0,
    slots: i64 = 0,
    c_state: i64 = 0,
}
// Size classes are 0 for fixed, 1 for variable, 2 for resizable, and this
// for a root struct. Its resizable fields each have a data stack: `slots` of
// them, numbered in order by the fields' `slot`.
const SIZE_ROOT = 3;
struct Field {
    token: TokenId,
    ty: TypeId,
    initializer: MaybeNode,
    flags: i64,
    slot: i64,
    next: MaybeField = MaybeField {},
}
struct Scope { parent: MaybeScope, function: MaybeSpec, depth: i64 }
struct Symbol {
    token: TokenId,
    ns: MaybeToken,
    kind: i64,
    decl: MaybeNode,
    scope: ScopeId,
    ty: MaybeType = MaybeType {},
    state: i64 = 0,
    flags: i64 = 0,
    root: MaybeSymbol = MaybeSymbol {},
    known: bool = false,
    bits: u64 = 0,
    held: MaybeSymbol = MaybeSymbol {},
    fields: MaybeEdge = MaybeEdge {},
    length_root: MaybeSymbol = MaybeSymbol {},
    length_type: MaybeType = MaybeType {},
    readonly: bool = false,
    growshrink: bool = false,
    inexact: bool = false,
    capture_limit: i64 = -1,
    slot: i64 = -1,
}

// The first scope and the first type, which register_declarations makes.
fn global_scope() -> ScopeId { return 0 as ScopeId; }
fn void_type() -> TypeId { return 0 as TypeId; }

fn same_name(a: TokenId, b: TokenId) -> bool { return ctx.tokens[a].text == ctx.tokens[b].text; }
fn same_namespace(a: MaybeToken, b: MaybeToken) -> bool {
    let left = a.past; let right = b.past;
    if left == 0 || right == 0 { return left == right; }
    return ctx.tokens[left - 1].text == ctx.tokens[right - 1].text;
}
fn intern_type(t: Type) -> TypeId {
    for existing, i in ctx.types {
        if existing.kind == t.kind && existing.element == t.element && existing.count == t.count && existing.flags == t.flags && existing.decl == t.decl && existing.owner == t.owner && existing.part == t.part { return i as TypeId; }
    }
    let id = ctx.types.len; ctx.types.push(t); return id as TypeId;
}
fn integer_type(bytes: i64, unsigned: bool) -> TypeId {
    var flags = 0; if unsigned { flags = INT_UNSIGNED; }
    return intern_type(Type { kind: T_INTEGER, count: bytes, flags: flags, bytes: bytes });
}
fn is_index(ty: TypeId) -> bool { return ctx.types[ty].kind == T_INTEGER && ctx.types[ty].flags & (INT_INDEX | INT_BOUND) != 0; }
// What a value of an index or bound type is to an operator.
fn plain_type(ty: TypeId) -> TypeId {
    if is_index(ty) { return integer_type(ctx.types[ty].bytes, true); }
    return ty;
}
fn slice_type(element: TypeId, readonly: bool) -> TypeId {
    var flags = 0; if readonly { flags = 1; }
    return intern_type(Type { kind: T_SLICE, element: some_type(element), flags: flags, bytes: 16 });
}
fn reference_type(element: TypeId, readonly: bool) -> TypeId {
    var flags = 0; if readonly { flags = 1; }
    var bytes = 8; if ctx.types[element].size_class == 2 { bytes = 16; }
    return intern_type(Type { kind: T_REFERENCE, element: some_type(element), flags: flags, bytes: bytes });
}
// None where an array of the mode cannot hold the element.
fn array_type(element: TypeId, mode: i64, count: i64) -> MaybeType {
    var size_class = 0;
    var bytes = ctx.types[element].bytes * count;
    if mode == 1 || (mode == 2 && count < 0) { size_class = 1; bytes = -1; }
    if mode >= 3 { size_class = 2; bytes = -1; }
    if mode == 2 && count >= 0 {
        var prefix = 1;
        if count > 255 { prefix = 2; }
        if count > 65535 { prefix = 4; }
        if count > 4294967295 { prefix = 8; }
        bytes += prefix;
    }
    if (mode == 0 || mode == 2 || mode == 4) && ctx.types[element].size_class != 0 { return MaybeType {}; }
    if ctx.types[element].size_class >= 2 { return MaybeType {}; }
    return some_type(intern_type(Type { kind: T_ARRAY, element: some_type(element), count: count, flags: mode, bytes: bytes, size_class: size_class }));
}
fn byte_type() -> TypeId { return integer_type(1, true); }
fn boolean_type() -> TypeId { return intern_type(Type { kind: T_BOOL, bytes: 1 }); }
fn float_type(bytes: i64) -> TypeId { return intern_type(Type { kind: T_FLOAT, count: bytes, bytes: bytes }); }
fn bottom_type() -> TypeId { return intern_type(Type { kind: T_BOTTOM }); }
fn text_type() -> TypeId { return the_type(array_type(byte_type(), 3, -1)); }
fn builtin_type(name: const u8[:]) -> MaybeType {
    if name == "i8" { return some_type(integer_type(1, false)); }
    if name == "i16" { return some_type(integer_type(2, false)); }
    if name == "i32" { return some_type(integer_type(4, false)); }
    if name == "i64" { return some_type(integer_type(8, false)); }
    if name == "u8" { return some_type(integer_type(1, true)); }
    if name == "u16" { return some_type(integer_type(2, true)); }
    if name == "u32" { return some_type(integer_type(4, true)); }
    if name == "u64" { return some_type(integer_type(8, true)); }
    if name == "f32" { return some_type(float_type(4)); }
    if name == "f64" { return some_type(float_type(8)); }
    if name == "bool" { return some_type(boolean_type()); }
    if name == "varint" { return some_type(intern_type(Type { kind: T_VARINT, bytes: -1, size_class: 1 })); }
    return MaybeType {};
}
fn scope_new(parent: MaybeScope, function: MaybeSpec) -> ScopeId {
    let id = ctx.scopes.len;
    let outer = parent.past;
    var depth = 0; if outer > 0 { depth = ctx.scopes[outer - 1].depth + 1; }
    ctx.scopes.push(Scope { parent: parent, function: function, depth: depth });
    return id as ScopeId;
}
fn find_symbol(token: TokenId, ns: MaybeToken, scope: ScopeId, kind: i64) -> MaybeSymbol {
    var i = ctx.symbols.len;
    while i > 0 {
        i--;
        let s = ctx.symbols[i];
        if s.scope == scope && (kind == 0 || s.kind == kind) && same_name(s.token, token) && (scope != 0 || same_namespace(s.ns, ns)) { return some_symbol(i as SymbolId); }
    }
    return MaybeSymbol {};
}
fn lookup(n: NodeId, scope: ScopeId, kind: i64) -> MaybeSymbol {
    let x = ctx.nodes[n];
    if x.flags & 1 == 0 {
        let owner = ctx.scopes[scope].function;
        var s = scope;
        while s > 0 {
            let id = find_symbol(x.token, MaybeToken {}, s, kind);
            if id.past > 0 {
                var visible = true;
                if kind == 2 && owner.past > 0 && ctx.scopes[ctx.symbols[the_symbol(id)].scope].function != owner {
                    let limit = ctx.symbols[ctx.specializations[the_spec(owner)].symbol].capture_limit;
                    if limit >= 0 && id.past > limit { visible = false; }
                }
                if visible { return id; }
            }
            s = the_scope(ctx.scopes[s].parent);
        }
    }
    let id = find_symbol(x.token, x.ns, global_scope(), kind);
    if id.past > 0 { return id; }
    if x.flags & 1 == 0 && x.ns.past > 0 { return find_symbol(x.token, MaybeToken {}, global_scope(), kind); }
    return MaybeSymbol {};
}
fn register_symbol(token: TokenId, ns: MaybeToken, kind: i64, decl: MaybeNode, scope: ScopeId, flags: i64) -> SymbolId {
    let previous = find_symbol(token, ns, scope, kind).past;
    if previous > 0 && !(kind == 3 && ctx.symbols[previous - 1].kind == 3) { error_at(token, "name already declared in this scope"); }
    let id = ctx.symbols.len;
    ctx.symbols.push(Symbol { token: token, ns: ns, kind: kind, decl: decl, scope: scope, flags: flags });
    return id as SymbolId;
}
fn register_declarations() {
    scope_new(MaybeScope {}, MaybeSpec {});
    intern_type(Type { kind: T_VOID });
    for n in ctx.declarations {
        let x = ctx.nodes[n];
        if x.tag == N_STRUCT || x.tag == N_ENUM || x.tag == N_ALIAS { register_symbol(x.token, x.ns, 1, some_node(n), global_scope(), 0); }
        if x.tag == N_FUNCTION {
            if !(ctx.tokens[x.token].file != 0 && ctx.tokens[x.token].text == "main" && x.ns.past == 0) { register_symbol(x.token, x.ns, 3, some_node(n), global_scope(), 0); }
        }
        if x.tag == N_BIND {
            var e = x.first.past;
            while e > 0 {
                let name = ctx.edges[e - 1].value;
                ctx.nodes[name].symbol = some_symbol(register_symbol(ctx.nodes[name].token, ctx.nodes[name].ns, 2, some_node(n), global_scope(), x.flags));
                e = ctx.edges[e - 1].next.past;
            }
        }
    }
}

recursive fn constant_integer(n: NodeId) -> u64 {
    let x = ctx.nodes[n];
    if x.tag == N_INT { return ctx.tokens[x.token].integer; }
    if x.tag == N_NAME {
        let s = lookup(n, global_scope(), 2).past;
        if s > 0 && ctx.symbols[s - 1].flags & 1 == 0 {
            if ctx.symbols[s - 1].state == 3 { error_at(x.token, "cyclic constant initializer"); }
            ctx.symbols[s - 1].state = 3;
            let values = ctx.nodes[the_node(ctx.symbols[s - 1].decl)].b;
            if values.past > 0 {
                let first = ctx.nodes[the_node(values)].first.past;
                if first > 0 {
                    let result = constant_integer(ctx.edges[first - 1].value);
                    ctx.symbols[s - 1].state = 0; return result;
                }
            }
        }
    }
    let op = ctx.tokens[x.token].text;
    if x.tag == N_UNARY {
        let v = constant_integer(the_node(x.a));
        if op == "(" { return v; }
        if op == "-" { return 0 - v; }
        if op == "~" { return ~v; }
    }
    if x.tag == N_BINARY {
        let a = constant_integer(the_node(x.a)); let b = constant_integer(the_node(x.b));
        if op == "+" { return a + b; }
        if op == "-" { return a - b; }
        if op == "*" { return a * b; }
        if op == "/" || op == "%" {
            if b == 0 { error_at(x.token, "zero divisor in constant"); }
            if a == 9223372036854775808 && b == 18446744073709551615 { error_at(x.token, "constant division overflow"); }
            if op == "/" { return a / b; } return a % b;
        }
        if op == "<<" { return a << b; }
        if op == ">>" { return a >> b; }
        if op == "&" { return a & b; }
        if op == "|" { return a | b; }
        if op == "^" { return a ^ b; }
    }
    error_at(x.token, "expected integer constant expression");
    return 0;
}

// The type of `uN in a` or `uN upto a`. The array may be a field of a global
// whose own type is being resolved, so it is known by name until its length
// is read, and is checked once all types are (check_index_types).
fn index_type(n: NodeId) -> TypeId {
    let syntax = ctx.nodes[n];
    let integer = the_type(builtin_type(ctx.tokens[ctx.nodes[the_node(syntax.a)].token].text));
    let base = ctx.types[integer];
    let owner = lookup(the_node(syntax.b), global_scope(), 2);
    if owner.past == 0 { error_at(syntax.token, "an index type names a global array"); }
    var part = MaybeToken {};
    if syntax.c.past > 0 {
        part = some_token(ctx.nodes[the_node(syntax.c)].token);
        for t in ctx.types {
            if t.owner == owner && t.part.past > 0 && same_namespace(t.part, part) { part = t.part; break; }
        }
    }
    return intern_type(Type { kind: T_INTEGER, count: base.count, flags: INT_UNSIGNED | syntax.flags, owner: owner, part: part, bytes: base.bytes });
}
recursive fn resolve_type(n: NodeId, scope: ScopeId) -> TypeId {
    return resolve_type_at(n, scope, false);
}
recursive fn resolve_type_at(n: NodeId, scope: ScopeId, reference_target: bool) -> TypeId {
    let syntax = ctx.nodes[n];
    var resolved = MaybeType {};
    if syntax.tag == N_TYPE {
        resolved = builtin_type(ctx.tokens[syntax.token].text);
        if resolved.past == 0 {
            let found = lookup(n, scope, 1);
            if found.past == 0 { error_at(syntax.token, str("unknown type '", ctx.tokens[syntax.token].text, "'")); }
            let s = the_symbol(found);
            if ctx.symbols[s].decl.past == 0 {
                if ctx.symbols[s].ty.past == 0 { error_at(syntax.token, "cannot infer type parameter"); }
                if syntax.first.past > 0 { error_at(syntax.token, "a type parameter takes no type arguments"); }
                return the_type(ctx.symbols[s].ty);
            }
            let d = the_node(ctx.symbols[s].decl);
            if ctx.nodes[d].tag == N_ALIAS {
                if ctx.symbols[s].state == 1 { error_at(syntax.token, "cyclic type alias"); }
                if syntax.first.past > 0 { error_at(syntax.token, "a type alias takes no type arguments"); }
                ctx.symbols[s].state = 1; resolved = some_type(resolve_type_at(the_node(ctx.nodes[d].a), ctx.symbols[s].scope, reference_target)); ctx.symbols[s].state = 2;
            } else {
                if ctx.nodes[d].tag == N_ENUM { error_at(syntax.token, "not implemented yet: enum type checking"); }
                resolved = some_type(instantiate_struct(d, syntax.first, scope, reference_target));
            }
        }
    } else if syntax.tag == N_TYPE_INDEX { resolved = some_type(index_type(n)); }
    else if syntax.tag == N_TYPE_ARRAY {
        if syntax.flags & 15 == 1 || syntax.flags & 15 == 2 { error_at(syntax.token, "not implemented yet: variable and limited array storage"); }
        let element = resolve_type(the_node(syntax.a), scope);
        var count = -1;
        if syntax.b.past > 0 && ctx.nodes[the_node(syntax.b)].tag != N_TYPE {
            let value = constant_integer(the_node(syntax.b));
            if value > 281474976710656 { error_at(syntax.token, "array size is negative or exceeds the 48-bit limit"); }
            count = value as i64;
        }
        resolved = array_type(element, syntax.flags & 15, count);
        if resolved.past == 0 { error_at(syntax.token, "array element size class is not permitted"); }
    } else if syntax.tag == N_TYPE_SLICE {
        resolved = some_type(slice_type(resolve_type(the_node(syntax.a), scope), syntax.flags & 16 != 0));
    } else if syntax.tag == N_TYPE_REF || syntax.tag == N_TYPE_OPTIONAL {
        let element = resolve_type_at(the_node(syntax.a), scope, true);
        resolved = some_type(reference_type(element, syntax.flags & 16 != 0));
        if syntax.b.past > 0 || syntax.tag == N_TYPE_OPTIONAL { error_at(syntax.token, "not implemented yet: relative and optional references"); }
    } else { error_at(syntax.token, "not implemented yet: this type form"); }
    ctx.nodes[n].ty = resolved;
    return the_type(resolved);
}
fn same_type_arguments(a: MaybeTypeEdge, b: MaybeTypeEdge) -> bool {
    var left = a.past; var right = b.past;
    while left > 0 && right > 0 {
        if ctx.type_edges[left - 1].value != ctx.type_edges[right - 1].value { return false; }
        left = ctx.type_edges[left - 1].next.past; right = ctx.type_edges[right - 1].next.past;
    }
    return left == right;
}
recursive fn instantiate_struct(decl: NodeId, written: MaybeEdge, caller_scope: ScopeId, reference_target: bool) -> TypeId {
    let first_param = ctx.nodes[the_node(ctx.nodes[decl].a)].first.past;
    var param = first_param;
    var supplied = written.past;
    if param == 0 {
        if supplied > 0 { error_at(ctx.nodes[decl].token, "non-generic struct takes no type arguments"); }
        let ty = intern_type(Type { kind: T_STRUCT, decl: some_node(decl) });
        if reference_target && ctx.types[ty].state == 1 { return ty; }
        return struct_type(decl, global_scope());
    }
    var types = MaybeTypeEdge {}; var last = 0 as TypeEdgeEnd;
    while param > 0 && supplied > 0 {
        if ctx.nodes[ctx.edges[param - 1].value].a.past > 0 { error_at(ctx.nodes[decl].token, "not implemented yet: constrained type parameters"); }
        let ty = resolve_type(ctx.edges[supplied - 1].value, caller_scope);
        ctx.type_edges.push(TypeEdge { value: ty });
        let added = ctx.type_edges.len as TypeEdgeEnd;
        if last > 0 { ctx.type_edges[last - 1].next.past = added; } else { types.past = added; } last = added;
        param = ctx.edges[param - 1].next.past; supplied = ctx.edges[supplied - 1].next.past;
    }
    if param > 0 || supplied > 0 { error_at(ctx.nodes[decl].token, "generic struct requires its type arguments"); }
    for t, i in ctx.types {
        if t.kind == T_STRUCT && t.template == some_node(decl) && same_type_arguments(t.arguments, types) {
            if t.state == 1 && !reference_target { error_at(ctx.nodes[decl].token, "struct contains itself by value"); }
            return i as TypeId;
        }
    }
    let bindings = scope_new(some_scope(global_scope()), MaybeSpec {});
    param = first_param; var argument = types.past;
    while param > 0 && argument > 0 {
        let symbol = register_symbol(ctx.nodes[ctx.edges[param - 1].value].token, MaybeToken {}, 1, MaybeNode {}, bindings, 0);
        ctx.symbols[symbol].ty = some_type(ctx.type_edges[argument - 1].value); ctx.symbols[symbol].state = 2;
        param = ctx.edges[param - 1].next.past; argument = ctx.type_edges[argument - 1].next.past;
    }
    let specialized = clone_tree(decl);
    let ty = intern_type(Type { kind: T_STRUCT, decl: some_node(specialized) });
    ctx.types[ty].template = some_node(decl); ctx.types[ty].arguments = types; ctx.types[ty].scope = bindings;
    return struct_type(specialized, bindings);
}
// Const on an owned value qualifies its contents. Its var binding can still
// be replaced as a whole. References and slices also carry type qualifiers.
recursive fn syntax_readonly(written: MaybeNode, scope: ScopeId) -> bool {
    if written.past == 0 { return false; }
    let n = the_node(written);
    let syntax = ctx.nodes[n];
    if syntax.flags & 16 != 0 { return true; }
    if syntax.tag == N_TYPE && builtin_type(ctx.tokens[syntax.token].text).past == 0 {
        let s = lookup(n, scope, 1).past;
        if s > 0 && ctx.symbols[s - 1].decl.past > 0 {
            let decl = ctx.nodes[the_node(ctx.symbols[s - 1].decl)];
            if decl.tag == N_ALIAS { return syntax_readonly(decl.a, scope); }
        }
    }
    return false;
}
recursive fn struct_type(decl: NodeId, scope: ScopeId) -> TypeId {
    let id = intern_type(Type { kind: T_STRUCT, decl: some_node(decl) });
    if ctx.types[id].state == 2 { return id; }
    if ctx.types[id].state == 1 { error_at(ctx.nodes[decl].token, "struct contains itself by value"); }
    ctx.types[id].state = 1;
    let root = ctx.nodes[decl].flags & NODE_ROOT != 0;
    var offset = 0;
    var slots = 0;
    var e = ctx.nodes[decl].first.past;
    var last = 0 as FieldEnd;
    while e > 0 {
        let field = ctx.nodes[ctx.edges[e - 1].value];
        if field.tag == N_PAD { error_at(field.token, "not implemented yet: explicit padding"); }
        let ft = resolve_type(the_node(field.a), scope);
        let size_class = ctx.types[ft].size_class;
        if size_class > 0 && !(root && size_class == 2) { error_at(field.token, "not implemented yet: nonfixed struct fields"); }
        ctx.fielddefs.push(Field { token: field.token, ty: ft, initializer: field.b, flags: field.flags, slot: slots });
        if size_class == 2 { slots++; }
        let added = ctx.fielddefs.len as FieldEnd;
        if last > 0 { ctx.fielddefs[last - 1].next.past = added; } else { ctx.types[id].first.past = added; }
        last = added;
        offset += ctx.types[ft].bytes;
        e = ctx.edges[e - 1].next.past;
    }
    if offset == 0 { offset = 1; }
    if root { offset = -1; ctx.types[id].size_class = SIZE_ROOT; ctx.types[id].slots = slots; }
    ctx.types[id].bytes = offset; ctx.types[id].state = 2;
    return id;
}
fn find_field(ty: TypeId, token: TokenId) -> MaybeField {
    var f = ctx.types[ty].first.past;
    while f > 0 { if same_name(ctx.fielddefs[f - 1].token, token) { return MaybeField { f }; } f = ctx.fielddefs[f - 1].next.past; }
    return MaybeField {};
}
// What an array or slice, or a reference to one, holds. None for others.
fn element_type(ty: TypeId) -> MaybeType {
    if ctx.types[ty].kind == T_REFERENCE { return element_type_plain(the_type(ctx.types[ty].element)); }
    return element_type_plain(ty);
}
fn element_type_plain(ty: TypeId) -> MaybeType {
    if ctx.types[ty].kind == T_ARRAY || ctx.types[ty].kind == T_SLICE { return ctx.types[ty].element; }
    return MaybeType {};
}
