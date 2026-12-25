// Generic function signatures are resolved before body specialization. The
// generated function's lexical scope contains concrete type bindings; clones
// are cached by the template and type arguments, without changing the template.
recursive fn unresolved_type(part: MaybeNode, scope: ScopeId) -> bool {
    if part.past == 0 { return false; }
    let n = the_node(part); let x = ctx.nodes[n];
    if x.tag == N_TYPE && builtin_type(ctx.tokens[x.token].text).past == 0 {
        let s = lookup(n, scope, 1).past;
        if s > 0 && ctx.symbols[s - 1].decl.past == 0 && ctx.symbols[s - 1].ty.past == 0 { return true; }
    }
    if unresolved_type(x.a, scope) || unresolved_type(x.b, scope) { return true; }
    var e = x.first.past;
    while e > 0 { if unresolved_type(some_node(ctx.edges[e - 1].value), scope) { return true; } e = ctx.edges[e - 1].next.past; }
    return false;
}

fn natural_argument_type(value: Value) -> TypeId {
    if value.place.past > 0 && ctx.types[value.ty].size_class > 0 { return reference_type(value.ty, value.readonly); }
    return value.ty;
}
// What a type refers to, if it is a reference, or itself.
fn referent(ty: TypeId) -> TypeId {
    if ctx.types[ty].kind == T_REFERENCE { return the_type(ctx.types[ty].element); }
    return ty;
}

recursive fn infer_type_pattern(pattern: NodeId, actual: TypeId, scope: ScopeId) {
    let p = ctx.nodes[pattern];
    if p.tag == N_TYPE {
        let s = lookup(pattern, scope, 1).past;
        if s == 0 { return; }
        if ctx.symbols[s - 1].decl.past == 0 {
            if ctx.symbols[s - 1].ty.past == 0 { ctx.symbols[s - 1].ty = some_type(actual); }
            return;
        }
        let ty = referent(actual);
        if ctx.types[ty].kind == T_STRUCT && ctx.types[ty].template == ctx.symbols[s - 1].decl {
            var pe = p.first.past; var ae = ctx.types[ty].arguments.past;
            while pe > 0 && ae > 0 {
                infer_type_pattern(ctx.edges[pe - 1].value, ctx.type_edges[ae - 1].value, scope);
                pe = ctx.edges[pe - 1].next.past; ae = ctx.type_edges[ae - 1].next.past;
            }
        }
        return;
    }
    if p.tag == N_TYPE_REF { infer_type_pattern(the_node(p.a), referent(actual), scope); return; }
    if p.tag == N_TYPE_ARRAY || p.tag == N_TYPE_SLICE {
        let element = element_type(actual);
        if element.past > 0 { infer_type_pattern(the_node(p.a), the_type(element), scope); }
    }
}

// The function a call of `symbol` means: itself, or for a generic one its
// instance. None if it cannot be one, which only a probing caller is told.
recursive fn specialize_signature(symbol: SymbolId, call: NodeId, caller_scope: ScopeId, probing: bool) -> MaybeSymbol {
    let original = ctx.symbols[symbol]; let decl = ctx.nodes[the_node(original.decl)];
    let call_token = ctx.nodes[call].token;
    var generic = decl.first.past > 0;
    var p = ctx.nodes[the_node(decl.a)].first.past;
    while p > 0 { if ctx.nodes[ctx.edges[p - 1].value].a.past == 0 { generic = true; } p = ctx.edges[p - 1].next.past; }
    let written = ctx.nodes[the_node(ctx.nodes[call].a)].first;
    if generic && decl.flags & 2 != 0 { error_at(decl.token, "extern functions must be fully typed and non-generic"); }
    if !generic {
        if written.past > 0 { if probing { return MaybeSymbol {}; } error_at(call_token, "non-generic function takes no type arguments"); }
        return some_symbol(symbol);
    }
    if child_count(the_node(decl.a)) != child_count(call) { if probing { return MaybeSymbol {}; } error_at(call_token, "argument count mismatch"); }
    let bindings = scope_new(some_scope(original.scope), ctx.scopes[original.scope].function);
    let first_binding = ctx.symbols.len;
    var g = decl.first.past; var supplied = written.past;
    while g > 0 {
        let parameter = ctx.nodes[ctx.edges[g - 1].value];
        if parameter.a.past > 0 { if probing { return MaybeSymbol {}; } error_at(parameter.token, "not implemented yet: constrained function type parameters"); }
        let s = register_symbol(parameter.token, MaybeToken {}, 1, MaybeNode {}, bindings, 0);
        if supplied > 0 { ctx.symbols[s].ty = some_type(resolve_type(ctx.edges[supplied - 1].value, caller_scope)); supplied = ctx.edges[supplied - 1].next.past; }
        g = ctx.edges[g - 1].next.past;
    }
    if supplied > 0 { if probing { return MaybeSymbol {}; } error_at(call_token, "too many type arguments"); }
    let specialized = clone_tree(the_node(original.decl));
    ctx.nodes[specialized].first = MaybeEdge {}; ctx.nodes[specialized].last = MaybeEdge {};
    let parameters = ctx.nodes[the_node(ctx.nodes[specialized].a)].first;
    p = parameters.past;
    while p > 0 {
        let param = ctx.edges[p - 1].value;
        if ctx.nodes[param].a.past == 0 {
            register_symbol(ctx.nodes[param].token, MaybeToken {}, 1, MaybeNode {}, bindings, 0);
            let pattern = node(N_TYPE, ctx.nodes[param].token); ctx.nodes[param].a = some_node(pattern);
        }
        p = ctx.edges[p - 1].next.past;
    }
    let last_binding = ctx.symbols.len;
    // Read each argument once. Explicitly supplied type arguments can give
    // empty array literals and branch expressions their destination type.
    let arguments = ctx.nodes[call].first; let call_flags = ctx.nodes[call].flags;
    p = parameters.past; var a = arguments.past;
    while p > 0 && a > 0 {
        let param = ctx.nodes[ctx.edges[p - 1].value]; let arg = ctx.edges[a - 1].value;
        var expected = MaybeType {};
        if !unresolved_type(param.a, bindings) { expected = some_type(resolve_type(the_node(param.a), bindings)); }
        if call_flags & 512 == 0 && !(a == arguments.past && call_flags & 256 != 0) { check_expression(arg, caller_scope, expected); }
        p = ctx.edges[p - 1].next.past; a = ctx.edges[a - 1].next.past;
    }
    ctx.nodes[call].flags |= 512;
    // Nonliteral values constrain a shared type before adaptable literals do.
    for pass in 2 {
        p = parameters.past; a = arguments.past;
        while p > 0 && a > 0 {
            let value = value_of(ctx.edges[a - 1].value);
            if (pass == 1) == value.known { infer_type_pattern(the_node(ctx.nodes[ctx.edges[p - 1].value].a), natural_argument_type(value), bindings); }
            p = ctx.edges[p - 1].next.past; a = ctx.edges[a - 1].next.past;
        }
    }
    // The types found are the instance's key, in the bindings' order.
    var key = MaybeTypeEdge {}; var last = 0 as TypeEdgeEnd;
    for i in first_binding..last_binding {
        let s = ctx.symbols[i];
        if s.scope != bindings || s.kind != 1 { continue; }
        if s.ty.past == 0 { if probing { return MaybeSymbol {}; } error_at(call_token, str("cannot infer type parameter '", ctx.tokens[s.token].text, "'")); }
        ctx.type_edges.push(TypeEdge { value: the_type(s.ty) });
        let added = ctx.type_edges.len as TypeEdgeEnd;
        if last > 0 { ctx.type_edges[last - 1].next.past = added; } else { key.past = added; } last = added;
    }
    for instance in ctx.function_instances {
        if instance.template == symbol && same_type_arguments(instance.arguments, key) { return some_symbol(instance.symbol); }
    }
    // Kind 5 is private: name lookup must keep finding the original template,
    // including recursive calls that instantiate another type combination.
    let concrete = register_symbol(original.token, original.ns, 5, some_node(specialized), bindings, original.flags);
    ctx.symbols[concrete].state = 2; ctx.symbols[concrete].capture_limit = original.capture_limit;
    ctx.function_instances.push(FunctionInstance { template: symbol, arguments: key, symbol: concrete });
    return some_symbol(concrete);
}

fn overload_member(candidate: SymbolId, selected: SymbolId) -> bool {
    let a = ctx.symbols[candidate]; let b = ctx.symbols[selected];
    return a.kind == 3 && a.scope == b.scope && same_name(a.token, b.token) && (a.scope != 0 || same_namespace(a.ns, b.ns));
}
recursive fn resolve_overload(selected: SymbolId, call: NodeId, scope: ScopeId) -> SymbolId {
    let limit = ctx.symbols.len;
    var count = 0;
    for i in limit { if overload_member(i as SymbolId, selected) { count++; } }
    if count == 1 { return the_symbol(specialize_signature(selected, call, scope, false)); }
    let arguments = ctx.nodes[call].first; let call_flags = ctx.nodes[call].flags;
    var e = arguments.past;
    while e > 0 {
        if call_flags & 512 == 0 && !(e == arguments.past && call_flags & 256 != 0) { check_expression(ctx.edges[e - 1].value, scope, MaybeType {}); }
        e = ctx.edges[e - 1].next.past;
    }
    ctx.nodes[call].flags |= 512;
    var best = MaybeSymbol {}; var best_tier = 3; var ambiguous = false;
    for i in limit {
        let candidate = i as SymbolId;
        if !overload_member(candidate, selected) { continue; }
        let original = ctx.nodes[the_node(ctx.symbols[candidate].decl)];
        if child_count(the_node(original.a)) != child_count(call) { continue; }
        let found = specialize_signature(candidate, call, scope, true);
        if found.past == 0 { continue; }
        let concrete = the_symbol(found);
        let decl = ctx.nodes[the_node(ctx.symbols[concrete].decl)];
        var tier = 0; if concrete != candidate { tier = 1; }
        var matches = true;
        var p = ctx.nodes[the_node(decl.a)].first.past; e = arguments.past;
        while p > 0 && e > 0 {
            let actual = value_of(ctx.edges[e - 1].value);
            let expected = resolve_type(the_node(ctx.nodes[ctx.edges[p - 1].value].a), ctx.symbols[concrete].scope);
            if !fits(actual, expected) { matches = false; }
            else {
                let want = ctx.types[expected];
                let exact = actual.ty == expected || (want.kind == T_REFERENCE && some_type(decay(actual).ty) == want.element && actual.place.past > 0);
                if !exact { tier = 2; }
            }
            p = ctx.edges[p - 1].next.past; e = ctx.edges[e - 1].next.past;
        }
        if matches {
            if tier < best_tier { best = found; best_tier = tier; ambiguous = false; }
            else if tier == best_tier { ambiguous = true; }
        }
    }
    if best.past == 0 { error_at(ctx.nodes[call].token, "no overload matches the arguments"); }
    if ambiguous { error_at(ctx.nodes[call].token, "ambiguous overload: several candidates have the same matching tier"); }
    return the_symbol(best);
}
