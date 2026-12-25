// C expressions are lowered to temporaries, preserving Goose's left-to-right
// evaluation. Newly generated snippets are owned by the text arena; existing
// views and static literals are borrowed without copying.
fn emit(s: const u8[:]) { ctx.c_output.append(s); }
fn save_text(s: const u8[:]) -> const u8[:] { return own_text(s); }
fn c_type(ty: TypeId) -> const u8[:] {
    let t = ctx.types[ty];
    if t.kind == T_VOID || t.kind == T_BOTTOM { return "void"; }
    if t.kind == T_BOOL { return "uint8_t"; }
    if t.kind == T_INTEGER {
        if t.flags & INT_UNSIGNED != 0 { return save_text(str("uint", t.bytes * 8, "_t")); }
        return save_text(str("int", t.bytes * 8, "_t"));
    }
    if t.kind == T_FLOAT { if t.bytes == 4 { return "float"; } return "double"; }
    if t.kind == T_SLICE { return "gg_slice"; }
    if t.kind == T_ARRAY && t.flags >= 3 { return "gg_header"; }
    if t.kind == T_REFERENCE && ctx.types[the_type(t.element)].size_class == 2 { return "gg_reference"; }
    return save_text(str("gg_type_", ty));
}
fn c_name(symbol: SymbolId) -> const u8[:] { return save_text(str("v", symbol)); }
// The specialization whose activation holds a symbol, or a function's own.
fn symbol_function(symbol: SymbolId) -> MaybeSpec { return ctx.scopes[ctx.symbols[symbol].scope].function; }
fn enclosing_function(spec: MaybeSpec) -> MaybeSpec { return symbol_function(ctx.specializations[the_spec(spec)].symbol); }
fn c_frame(target: MaybeSpec) -> const u8[:] {
    if target == now.c_function { return "(&frame)"; }
    var out: u8[>..] = [];
    out.append("frame.parent");
    var current = enclosing_function(now.c_function);
    while current != target {
        if current.past == 0 { abort("internal error: missing lexical frame"); }
        out.append("->parent");
        current = enclosing_function(current);
    }
    return save_text(out);
}
// Whether a local is built in the storage its function returns.
fn is_returned(symbol: SymbolId) -> bool {
    let owner = symbol_function(symbol).past;
    return owner > 0 && ctx.specializations[owner - 1].returned == some_symbol(symbol);
}
fn c_symbol(symbol: SymbolId) -> const u8[:] {
    if ctx.symbols[symbol].scope == 0 { return save_text(str("gg_globals.", c_name(symbol))); }
    let owner = symbol_function(symbol);
    if is_returned(symbol) { return save_text(str("(*", c_frame(owner), "->result.header)")); }
    return save_text(str(c_frame(owner), "->", c_name(symbol)));
}
fn c_stack(symbol: SymbolId) -> const u8[:] {
    if ctx.symbols[symbol].scope == 0 { return c_global_stack(ctx.symbols[symbol].slot); }
    let owner = symbol_function(symbol);
    if is_returned(symbol) { return save_text(str(c_frame(owner), "->result.stack")); }
    return save_text(str("gg_get_stack(", c_frame(owner), "->base + ", ctx.symbols[symbol].slot, ")"));
}
fn c_global_stack(slot: i64) -> const u8[:] { return save_text(str("gg_get_stack(", slot, ")")); }
// A field of a struct value. A root struct's resizable field has a stack of
// its own, counted from the owner's first.
fn c_field(owner: CValue, f: FieldId) -> CValue {
    let field = ctx.fielddefs[f];
    let code = save_text(str("(", owner.code, ").f", f));
    let stack = if owner.slot >= 0 && ctx.types[field.ty].size_class == 2 { c_global_stack(owner.slot + field.slot) } else { "" };
    return CValue { code: code, ty: field.ty, address: save_text(str("&(", code, ")")), stack: stack };
}
fn temporary_name(id: i64) -> const u8[:] { return save_text(str("t", id)); }
fn temporary(ty: TypeId) -> const u8[:] {
    let name = temporary_name(now.c_temporary); now.c_temporary++;
    format(ctx.c_declarations, "  ", c_type(ty), " ", name, ";\n");
    return name;
}
fn raw_temporary(type_name: const u8[:]) -> const u8[:] {
    let name = temporary_name(now.c_temporary); now.c_temporary++;
    format(ctx.c_declarations, "  ", type_name, " ", name, ";\n");
    return name;
}
fn snapshot(v: CValue) -> CValue {
    if ctx.types[v.ty].kind == T_VOID || ctx.types[v.ty].kind == T_BOTTOM { return v; }
    let name = temporary(v.ty); emit(str("  ", name, " = ", v.code, ";\n"));
    return CValue { code: name, ty: v.ty, address: save_text(str("&", name)), stack: v.stack, slot: v.slot };
}
fn c_decay(v: CValue) -> CValue {
    if ctx.types[v.ty].kind != T_REFERENCE { return v; }
    let ty = the_type(ctx.types[v.ty].element);
    if ctx.types[ty].size_class == 2 { return CValue { code: save_text(str("(*(", v.code, ").header)")), ty: ty, address: save_text(str("(", v.code, ").header")), stack: save_text(str("(", v.code, ").stack")) }; }
    return CValue { code: save_text(str("(*(", v.code, "))")), ty: ty, address: v.code };
}
fn c_view(v: CValue) -> const u8[:] {
    let a = c_decay(v); let t = ctx.types[a.ty];
    if t.kind == T_SLICE { return a.code; }
    if t.kind != T_ARRAY { abort("internal error: array view expected"); }
    if t.flags == 0 { return save_text(str("gg_view((", a.code, ").data, ", t.count, ")")); }
    if t.flags >= 3 { return save_text(str("gg_view((", a.code, ").base, (", a.code, ").len)")); }
    abort("unsupported C array view");
}
fn c_reference(v: CValue) -> const u8[:] {
    if ctx.types[v.ty].kind == T_REFERENCE { return v.code; }
    if ctx.types[v.ty].size_class == 2 { return save_text(str("gg_ref(", v.address, ", ", v.stack, ")")); }
    return v.address;
}
fn c_adapt(v: CValue, target: TypeId) -> const u8[:] {
    if ctx.types[target].kind == T_REFERENCE { return c_reference(v); }
    let a = c_decay(v);
    if ctx.types[target].kind == T_SLICE { return c_view(a); }
    if numeric(target) { return save_text(str("((", c_type(target), ")(", a.code, "))")); }
    return a.code;
}
fn c_literal(s: const u8[:]) -> const u8[:] {
    var result: u8[>..] = [];
    result.push('"');
    for c in s {
        // Three octal digits cannot consume following hexadecimal digits.
        result.push('\\'); result.push('0' + (c >> 6));
        result.push('0' + ((c >> 3) & 7)); result.push('0' + (c & 7));
    }
    result.push('"'); return save_text(result);
}
fn c_array_temp(ty: TypeId) -> CValue {
    let name = temporary(ty); let slot = now.c_slots; now.c_slots++;
    let stack = save_text(str("gg_get_stack(frame.base + ", slot, ")"));
    emit(str("  ", name, ".base = ", stack, "->base + ", stack, "->top; ", name, ".len = 0;\n"));
    return CValue { code: name, ty: ty, address: save_text(str("&", name)), stack: stack };
}

recursive fn emit_type(ty: TypeId) {
    if ctx.types[ty].c_state != 0 { return; }
    ctx.types[ty].c_state = 1;
    let t = ctx.types[ty];
    if t.kind == T_STRUCT {
        emit(str("typedef struct gg_type_", ty, " gg_type_", ty, ";\n"));
        var f = t.first.past;
        while f > 0 { emit_type(ctx.fielddefs[f - 1].ty); f = ctx.fielddefs[f - 1].next.past; }
        emit(str("#pragma pack(push, 1)\nstruct gg_type_", ty, " {\n"));
        f = t.first.past;
        if f == 0 { emit("unsigned char empty;\n"); }
        while f > 0 { emit(str("  ", c_type(ctx.fielddefs[f - 1].ty), " f", f - 1, ";\n")); f = ctx.fielddefs[f - 1].next.past; }
        emit("};\n#pragma pack(pop)\n");
    } else if t.kind == T_ARRAY && t.flags == 0 {
        let element = the_type(t.element);
        emit_type(element);
        var extent = t.count; if extent == 0 { extent = 1; }
        emit(str("#pragma pack(push, 1)\ntypedef struct { ", c_type(element), " data[", extent, "]; } ", c_type(ty), ";\n#pragma pack(pop)\n"));
    } else if t.kind == T_REFERENCE && ctx.types[the_type(t.element)].size_class != 2 {
        let element = the_type(t.element);
        if ctx.types[element].size_class == SIZE_ROOT { error_at(ctx.nodes[the_node(ctx.types[element].decl)].token, "not implemented yet: a reference to a root struct"); }
        emit_type(element); emit(str("typedef ", c_type(element), " *", c_type(ty), ";\n"));
    } else if t.kind == T_VARINT || (t.kind == T_ARRAY && (t.flags == 1 || t.flags == 2)) { abort("not implemented yet: packed variable/limited C layout"); }
}
// The length of the array an index or bound type names.
fn c_named_length(ty: TypeId) -> const u8[:] {
    var array = symbol_value(the_symbol(ctx.types[ty].owner));
    let part = index_part(ctx.types[ty]);
    if part.past > 0 { array = c_field(array, the_field(part)); }
    return save_text(str("(", c_view(array), ").len"));
}

fn c_binary(op: const u8[:], a: CValue, b: CValue, result: TypeId) -> const u8[:] {
    let t = ctx.types[a.ty];
    if op == "==" || op == "!=" {
        if element_type(a.ty).past > 0 { return save_text(str(if op == "!=" { "!" } else { "" }, "gg_equal_elements_", the_type(element_type(a.ty)), "(", c_view(a), ", ", c_view(b), ")")); }
        if t.kind == T_STRUCT { return save_text(str(if op == "!=" { "!" } else { "" }, "gg_eq_", a.ty, "(", a.code, ",", b.code, ")")); }
    }
    if t.kind == T_INTEGER {
        if op == "/" || op == "%" {
            let name = if t.flags & INT_UNSIGNED != 0 { if op == "/" { "gg_udiv" } else { "gg_umod" } } else { if op == "/" { "gg_div" } else { "gg_mod" } };
            return save_text(str("((", c_type(result), ")", name, "(", a.code, ", ", b.code, "))"));
        }
        if op == "+" || op == "-" || op == "*" || op == "<<" {
            if op == "<<" { return save_text(str("((", c_type(result), ")((uint64_t)(", a.code, ") << ((uint64_t)(", b.code, ") & ", t.bytes * 8 - 1, ")))")); }
            return save_text(str("((", c_type(result), ")((uint64_t)(", a.code, ") ", op, " (uint64_t)(", b.code, ")))"));
        }
        if op == ">>" { return save_text(str("((", a.code, ") >> ((uint64_t)(", b.code, ") & ", t.bytes * 8 - 1, "))")); }
    }
    if t.kind == T_FLOAT && op == "%" { return save_text(str("fmod(", a.code, ", ", b.code, ")")); }
    return save_text(str("((", a.code, ") ", op, " (", b.code, "))"));
}

fn no_c_value() -> CValue { return CValue { code: "", ty: void_type() }; }
fn symbol_value(symbol: SymbolId) -> CValue {
    let ty = symbol_type(symbol); let name = c_symbol(symbol);
    let size_class = ctx.types[ty].size_class;
    return CValue { code: name, ty: ty, address: save_text(str("&(", name, ")")), stack: if size_class == 2 { c_stack(symbol) } else { "" }, slot: if size_class == SIZE_ROOT { ctx.symbols[symbol].slot } else { -1 } };
}
// The type an operand is computed in: the one it was fitted to, or its own.
fn operand_type(n: NodeId) -> TypeId {
    if ctx.nodes[n].target.past > 0 { return the_type(ctx.nodes[n].target); }
    return decay(value_of(n)).ty;
}
// The storage of a type, as a value of it.
fn c_stored(name: const u8[:], ty: TypeId) -> CValue { return CValue { code: name, ty: ty, address: save_text(str("&", name)) }; }
fn converted(v: CValue, target: TypeId) -> CValue {
    return CValue { code: c_adapt(v, target), ty: target, address: v.address, stack: v.stack };
}
fn c_render(out: CValue, v: CValue) {
    let a = c_decay(v); let t = ctx.types[a.ty]; let dst = c_reference(out);
    if t.kind == T_INTEGER { emit(str("  ", if t.flags & INT_UNSIGNED != 0 { "gg_unsigned" } else { "gg_integer" }, "(", dst, ", ", a.code, ");\n")); }
    else if t.kind == T_FLOAT { emit(str("  gg_float(", dst, ", ", a.code, ");\n")); }
    else if t.kind == T_BOOL { emit(str("  gg_bool(", dst, ", ", a.code, ");\n")); }
    else if element_type(a.ty) == some_type(byte_type()) { emit(str("  gg_text(", dst, ", ", c_view(a), ");\n")); }
    else { emit(str("  gg_render_", a.ty, "(", dst, ",", a.code, ");\n")); }
}
recursive fn c_expression(n: NodeId) -> CValue {
    let x = ctx.nodes[n];
    let tag = x.tag;
    if tag == N_NAME { return symbol_value(the_symbol(x.symbol)); }
    let ty = the_type(x.ty);
    if tag == N_INT || tag == N_BOOL {
        return CValue { code: save_text(str("((", c_type(ty), ")UINT64_C(", x.bits, "))")), ty: ty };
    }
    // Keep the validated spelling and let the C library round it exactly.
    // This also handles overflow literals without an invalid C constant.
    if tag == N_FLOAT { return CValue { code: save_text(str("strtod(\"", ctx.tokens[x.token].text, "\", NULL)")), ty: ty }; }
    if tag == N_STRING { return CValue { code: save_text(str("gg_view((void *)", c_literal(ctx.tokens[x.token].text), ", ", ctx.tokens[x.token].text.len, ")")), ty: ty }; }
    if tag == N_UNARY {
        let a = c_expression(the_node(x.a)); let op = ctx.tokens[x.token].text;
        if op == "&" { return CValue { code: c_reference(a), ty: ty, address: "", stack: a.stack }; }
        if op == "(" { return a; }
        let v = snapshot(c_decay(a));
        if op == "-" && ctx.types[v.ty].kind == T_INTEGER { return CValue { code: save_text(str("((", c_type(ty), ")((uint64_t)0 - (uint64_t)(", v.code, ")))")), ty: ty }; }
        return CValue { code: save_text(str("(", op, "(", v.code, "))")), ty: ty };
    }
    if tag == N_BINARY {
        let op = ctx.tokens[x.token].text;
        let a = snapshot(converted(c_expression(the_node(x.a)), operand_type(the_node(x.a))));
        if op == "&&" || op == "||" {
            let result = temporary(ty); emit(str("  ", result, " = ", a.code, ";\n  if (", if op == "||" { "!" } else { "" }, result, ") {\n"));
            let b = c_decay(c_expression(the_node(x.b))); emit(str("  ", result, " = ", b.code, ";\n  }\n"));
            return c_stored(result, ty);
        }
        let b = snapshot(converted(c_expression(the_node(x.b)), operand_type(the_node(x.b))));
        return CValue { code: c_binary(op, a, b, ty), ty: ty };
    }
    if tag == N_CAST {
        let v = c_expression(the_node(x.a));
        if !is_index(ty) { return converted(v, ty); }
        // Checked here, once, whatever the value's uses. A negative value
        // is out of range as it is in an index expression.
        let past = if ctx.types[ty].flags & INT_BOUND != 0 { " + 1" } else { "" };
        return snapshot(CValue { code: save_text(str("((", c_type(ty), ")gg_index(", snapshot(c_decay(v)).code, ", ", c_named_length(ty), past, "))")), ty: ty });
    }
    if tag == N_MEMBER {
        let a = c_decay(c_expression(the_node(x.a)));
        if element_type(a.ty).past > 0 {
            return CValue { code: save_text(str("(", c_view(a), ").len")), ty: ty };
        }
        return c_field(a, the_field(x.field));
    }
    if tag == N_INDEX || tag == N_SLICE {
        let a = c_expression(the_node(x.a));
        let view = raw_temporary("gg_slice"); emit(str("  ", view, " = ", c_view(a), ";\n"));
        var lo = CValue { code: "0", ty: default_integer() };
        if x.b.past > 0 { lo = snapshot(c_decay(c_expression(the_node(x.b)))); }
        let lower = if x.flags & 1 != 0 { save_text(str(view, ".len - ", lo.code)) } else { lo.code };
        let elem = the_type(element_type(a.ty));
        if tag == N_INDEX {
            let pointer = save_text(str("((", c_type(elem), " *)", view, ".data) + gg_index(", lower, ", ", view, ".len)"));
            let sampled = raw_temporary(save_text(str(c_type(elem), " *"))); emit(str("  ", sampled, " = ", pointer, ";\n"));
            return CValue { code: save_text(str("(*", sampled, ")")), ty: ty, address: sampled };
        }
        var hi = CValue { code: save_text(str(view, ".len")), ty: default_integer() };
        if x.c.past > 0 { hi = snapshot(c_decay(c_expression(the_node(x.c)))); }
        let upper = if x.flags & 2 != 0 { save_text(str(view, ".len - ", hi.code)) } else { hi.code };
        return CValue { code: save_text(str("gg_sub(", view, ", ", lower, ", ", upper, ", sizeof(", c_type(elem), "))")), ty: ty };
    }
    if tag == N_CALL { return c_call(n, no_c_value()); }
    if tag == N_ARRAY || tag == N_FILL || tag == N_CONSTRUCT {
        let name = temporary(ty);
        let dest = c_stored(name, ty);
        c_into(n, dest); return dest;
    }
    if tag == N_IF || tag == N_BLOCK {
        if ty == 0 || ctx.types[ty].kind == T_BOTTOM { c_into(n, no_c_value()); return no_c_value(); }
        if ctx.types[ty].size_class > 0 { let dest = c_array_temp(ty); c_into(n, dest); return dest; }
        let name = temporary(ty);
        let dest = c_stored(name, ty);
        c_into(n, dest); return dest;
    }
    c_statement(n); return no_c_value();
}
// Makes the array that is alone on its stack an empty one.
fn c_open_array(array: CValue) {
    emit(str("  ", array.stack, "->top = 0;\n  ", array.code, ".base = ", array.stack, "->base; ", array.code, ".len = 0;\n"));
}
recursive fn c_into(n: NodeId, dest: CValue) {
    let x = ctx.nodes[n];
    if x.tag == N_IF {
        let condition = snapshot(c_decay(c_expression(the_node(x.a)))); emit(str("  if (", condition.code, ") {\n"));
        c_into(the_node(x.b), dest); emit("  }");
        if x.c.past > 0 { emit(" else {\n"); c_into(the_node(x.c), dest); emit("  }"); }
        emit("\n"); return;
    }
    if x.tag == N_BLOCK {
        emit("  {\n"); var e = x.first.past;
        while e > 0 { c_statement(ctx.edges[e - 1].value); e = ctx.edges[e - 1].next.past; }
        if x.a.past > 0 { c_into(the_node(x.a), dest); }
        emit("  }\n"); return;
    }
    if x.tag == N_CALL && dest.ty != 0 && ctx.types[the_type(x.ty)].size_class == 2 { c_call(n, dest); return; }
    if x.tag == N_CONSTRUCT {
        var e = x.first.past;
        while e > 0 {
            let init = ctx.nodes[ctx.edges[e - 1].value];
            let field = c_field(dest, the_field(init.field));
            if field.stack.len > 0 { c_open_array(field); }
            c_into(the_node(init.a), field);
            e = ctx.edges[e - 1].next.past;
        }
        return;
    }
    if x.tag == N_ARRAY || x.tag == N_FILL {
        let elem = the_type(element_type(dest.ty)); let count = ctx.types[the_type(x.ty)].count;
        if ctx.types[dest.ty].size_class == 2 {
            if x.tag == N_FILL {
                let value = snapshot(converted(c_expression(the_node(x.a)), elem));
                let index = raw_temporary("int64_t");
                emit(str("  for (", index, "=0; ", index, "<", count, "; ", index, "++) gg_append(", c_reference(dest), ", &", value.code, ", 1, sizeof(", c_type(elem), "));\n"));
            } else {
                var e = x.first.past;
                while e > 0 { let value = snapshot(converted(c_expression(ctx.edges[e - 1].value), elem)); emit(str("  gg_append(", c_reference(dest), ", &", value.code, ", 1, sizeof(", c_type(elem), "));\n")); e = ctx.edges[e - 1].next.past; }
            }
        } else {
            if x.tag == N_FILL {
                let value = snapshot(converted(c_expression(the_node(x.a)), elem)); let i = raw_temporary("int64_t");
                emit(str("  for (", i, "=0; ", i, "<", count, "; ", i, "++) (", dest.code, ").data[", i, "] = ", value.code, ";\n"));
            } else {
                var e = x.first.past; var i = 0;
                while e > 0 { let field = save_text(str("(", dest.code, ").data[", i, "]")); let address = save_text(str("&", field)); c_into(ctx.edges[e - 1].value, CValue { code: field, ty: elem, address: address }); i++; e = ctx.edges[e - 1].next.past; }
            }
        }
        return;
    }
    let v = c_expression(n);
    if dest.ty == 0 || ctx.types[v.ty].kind == T_BOTTOM { if v.code.len > 0 { emit(str("  (void)(", v.code, ");\n")); } return; }
    if ctx.types[dest.ty].size_class == 2 {
        if x.tag == N_NAME && is_returned(the_symbol(x.symbol)) { return; }
        let view = c_view(v); emit(str("  gg_append(", c_reference(dest), ", (", view, ").data, (", view, ").len, sizeof(", c_type(the_type(element_type(dest.ty))), "));\n"));
    } else { emit(str("  ", dest.code, " = ", c_adapt(v, dest.ty), ";\n")); }
}

recursive fn c_call(n: NodeId, destination: CValue) -> CValue {
    let x = ctx.nodes[n];
    let callee = ctx.nodes[the_node(x.a)];
    let builtin = x.builtin; let ty = the_type(x.ty);
    if builtin >= 10 && builtin <= 14 {
        let original = c_expression(the_node(callee.a));
        let receiver = snapshot(CValue { code: c_reference(original), ty: reference_type(decay(value_of(the_node(callee.a))).ty, false) });
        let array = c_decay(receiver); let element = the_type(element_type(array.ty));
        let ref = c_reference(array);
        let arg = first_child(n);
        if builtin == 10 {
            let v = snapshot(converted(c_expression(the_node(arg)), element));
            emit(str("  gg_append(", ref, ", &", v.code, ", 1, sizeof(", c_type(element), "));\n"));
            return CValue { code: save_text(str("((", c_type(element), " *)(", array.code, ").base) + (", array.code, ").len - 1")), ty: ty };
        }
        if builtin == 11 {
            let v = snapshot(c_expression(the_node(arg))); let view = c_view(v);
            emit(str("  gg_append(", ref, ", (", view, ").data, (", view, ").len, sizeof(", c_type(element), "));\n"));
        } else if builtin == 12 {
            let count = snapshot(c_decay(c_expression(the_node(arg))));
            if child_count(n) == 2 { let fill = snapshot(converted(c_expression(second_child(n)), element)); emit(str("  gg_resize(", ref, ", ", count.code, ", sizeof(", c_type(element), "), &", fill.code, ");\n")); }
            else { emit(str("  gg_resize(", ref, ", ", count.code, ", sizeof(", c_type(element), "), NULL);\n")); }
        } else if builtin == 13 { emit(str("  gg_resize(", ref, ", 0, sizeof(", c_type(element), "), NULL);\n")); }
        else {
            let result = temporary(element);
            emit(str("  ", result, " = ((", c_type(element), " *)(", array.code, ").base)[gg_index((", array.code, ").len-1, (", array.code, ").len)];\n  gg_resize(", ref, ", (", array.code, ").len-1, sizeof(", c_type(element), "), NULL);\n"));
            return CValue { code: result, ty: element, address: save_text(str("&", result)) };
        }
        return no_c_value();
    }
    if builtin == 20 || builtin == 21 || builtin == 22 {
        var out = destination; var e = x.first.past;
        if builtin == 22 && e > 0 { out = c_expression(ctx.edges[e - 1].value); e = ctx.edges[e - 1].next.past; }
        else if out.ty == 0 { out = c_array_temp(text_type()); }
        while e > 0 { c_render(out, c_expression(ctx.edges[e - 1].value)); e = ctx.edges[e - 1].next.past; }
        if builtin == 20 { emit(str("  gg_append(", c_reference(out), ", \"\\n\", 1, 1);\n  gg_write(stdout, ", c_view(out), ");\n")); return no_c_value(); }
        if builtin == 22 { return no_c_value(); }
        return out;
    }
    if builtin == 27 {
        let name = temporary(ty); emit(str("  memset(&", name, ", 0, sizeof(", name, "));\n"));
        return CValue { code: name, ty: ty, address: save_text(str("&", name)) };
    }
    if builtin >= 23 && builtin <= 26 {
        let arg = c_decay(c_expression(the_node(first_child(n))));
        if builtin == 26 {
            if ctx.types[arg.ty].size_class == 2 {
                var dest = destination; if dest.ty == 0 { dest = c_array_temp(arg.ty); }
                let view = c_view(arg);
                emit(str("  gg_append(", c_reference(dest), ", (", view, ").data, (", view, ").len, sizeof(", c_type(the_type(element_type(arg.ty))), "));\n"));
                return dest;
            }
            return snapshot(arg);
        }
        if builtin == 23 { emit(str("  if (!(", arg.code, ")) gg_fail(\"assertion failed\");\n")); }
        if builtin == 24 { emit(str("  gg_write(stderr, ", c_view(arg), "); gg_fail(\"abort\");\n")); }
        if builtin == 25 { emit(str("  exit((int)(", arg.code, "));\n")); }
        return no_c_value();
    }
    let id = the_spec(x.callee);
    let spec = ctx.specializations[id]; let decl = ctx.nodes[the_node(ctx.symbols[spec.symbol].decl)];
    let result = the_type(spec.result); let size_class = ctx.types[result].size_class;
    // Borrow once: the watermark and restore share a stable reference path.
    let arguments = ctx.c_arguments;
    let argument_mark = arguments.len;
    var e = x.first.past; var p = ctx.nodes[spec.parameters].first.past;
    while e > 0 && p > 0 {
        let expected = symbol_type(the_symbol(ctx.nodes[ctx.edges[p - 1].value].symbol));
        let value = snapshot(converted(c_expression(ctx.edges[e - 1].value), expected));
        arguments.push(value.code);
        e = ctx.edges[e - 1].next.past; p = ctx.edges[p - 1].next.past;
    }
    var dest = destination;
    if size_class > 0 && dest.ty == 0 { dest = c_array_temp(result); }
    let ret = if result != 0 && size_class == 0 { temporary(result) } else { "" };
    emit("  "); if ret.len > 0 { emit(str(ret, " = ")); }
    if decl.flags & 2 != 0 { emit(ctx.tokens[the_token(if decl.foreign_name.past > 0 { decl.foreign_name } else { some_token(decl.token) })].text); }
    else { emit(str("gg_function_", id)); }
    emit("(");
    var comma = false;
    for i in argument_mark..arguments.len {
        if comma { emit(", "); } comma = true;
        emit(arguments[i]);
    }
    arguments.resize(argument_mark);
    if decl.flags & 2 == 0 {
        let parent = symbol_function(spec.symbol);
        if parent.past > 0 { if comma { emit(", "); } emit(c_frame(parent)); comma = true; }
        if size_class > 0 { if comma { emit(", "); } emit(c_reference(dest)); comma = true; }
        if comma { emit(", "); } emit(str("frame.base + ", now.c_slots));
    }
    emit(");\n");
    if size_class > 0 { return dest; }
    return c_stored(ret, result);
}

recursive fn c_statement(n: NodeId) {
    let x = ctx.nodes[n];
    if x.tag == N_FUNCTION { return; }
    if x.tag == N_BIND {
        let symbol = the_symbol(ctx.nodes[the_node(first_child(n))].symbol);
        let dest = symbol_value(symbol);
        if ctx.types[dest.ty].size_class == 2 && !is_returned(symbol) { c_open_array(dest); }
        if x.b.past > 0 { c_into(the_node(first_child(the_node(x.b))), dest); }
        return;
    }
    if x.tag == N_RETURN {
        let first = first_child(n); if first.past > 0 { c_into(the_node(first), c_result()); }
        emit("  goto gg_done;\n"); return;
    }
    if x.tag == N_BREAK || x.tag == N_CONTINUE {
        var control = ctx.c_controls.len - 1;
        if x.tag == N_CONTINUE { while control >= 0 && ctx.c_controls[control].again < 0 { control--; } }
        if control < 0 { abort("internal error: no loop target"); }
        let label = if x.tag == N_CONTINUE { ctx.c_controls[control].again } else { ctx.c_controls[control].done };
        emit(str("  goto label", label, ";\n")); return;
    }
    if x.tag == N_ASSIGN {
        let raw = c_expression(the_node(x.a)); let dest = c_decay(raw); let op = ctx.tokens[x.token].text;
        if op == "=" { c_into(the_node(x.b), dest); return; }
        if op == ".=" { let rhs = c_expression(the_node(x.b)); emit(str("  ", raw.code, " = ", c_reference(rhs), ";\n")); return; }
        let old = snapshot(dest);
        var right = CValue { code: "1", ty: dest.ty };
        if x.b.past > 0 { right = snapshot(converted(c_expression(the_node(x.b)), dest.ty)); }
        let operation = if op == "++" { "+" } else if op == "--" { "-" } else { op[..op.len - 1] };
        emit(str("  ", dest.code, " = ", c_binary(operation, old, right, dest.ty), ";\n")); return;
    }
    if x.tag == N_WHILE || x.tag == N_LOOP || x.tag == N_EARLY || x.tag == N_FOR {
        let controls = ctx.c_controls;
        let control_mark = controls.len;
        let start = now.c_label; let advance = now.c_label + 1; let done = now.c_label + 2; now.c_label += 3;
        controls.push(Control { again: if x.tag == N_EARLY { -1 } else { advance }, done: done });
        if x.tag == N_FOR {
            let index = raw_temporary("int64_t");
            var iterable = no_c_value(); var upper = no_c_value();
            let range = ctx.nodes[the_node(x.b)].tag == N_RANGE;
            if range {
                let lo = snapshot(c_decay(c_expression(the_node(ctx.nodes[the_node(x.b)].a)))); upper = snapshot(c_decay(c_expression(the_node(ctx.nodes[the_node(x.b)].b))));
                emit(str("  ", index, " = ", lo.code, ";\n"));
            } else {
                iterable = c_decay(c_expression(the_node(x.b)));
                if ctx.types[iterable.ty].kind == T_INTEGER { upper = snapshot(iterable); }
                emit(str("  ", index, " = 0;\n"));
            }
            emit(str("label", start, ":;\n"));
            let symbol = the_symbol(ctx.nodes[the_node(x.a)].symbol);
            if upper.ty != 0 {
                emit(str("  if (", index, " >= ", upper.code, ") goto label", done, ";\n  ", c_symbol(symbol), " = ", index, ";\n"));
            } else {
                let view = c_view(iterable); let elem = the_type(element_type(iterable.ty));
                emit(str("  if (", index, " >= (", view, ").len) goto label", done, ";\n  ", c_symbol(symbol), " = "));
                if x.flags & 1 != 0 || ctx.types[elem].size_class > 0 { emit("&"); }
                emit(str("((", c_type(elem), " *)(", view, ").data)[", index, "];\n"));
            }
            let counter = first_child(n);
            if counter.past > 0 { emit(str("  ", c_symbol(the_symbol(ctx.nodes[the_node(counter)].symbol)), " = ", index, ";\n")); }
            c_statement(the_node(x.c));
            emit(str("label", advance, ":;\n  ", index, "++; goto label", start, ";\n"));
        } else if x.tag == N_EARLY { c_statement(the_node(x.a)); }
        else {
            emit(str("label", advance, ":;\n"));
            if x.tag == N_WHILE { let condition = c_decay(c_expression(the_node(x.a))); emit(str("  if (!(", condition.code, ")) goto label", done, ";\n")); c_statement(the_node(x.b)); }
            else { c_statement(the_node(x.a)); }
            emit(str("  goto label", advance, ";\n"));
        }
        emit(str("label", done, ":;\n")); controls.resize(control_mark); return;
    }
    if x.tag == N_EXPR_STMT { c_into(the_node(x.a), no_c_value()); return; }
    c_into(n, no_c_value());
}
// The one local that all of a body's returns name, whose storage can then be
// the result's. `clash` where a return names something else, or another.
struct Returned { symbol: MaybeSymbol = MaybeSymbol {}, clash: bool = false }
fn returned_both(a: Returned, b: Returned) -> Returned {
    if a.clash || b.clash || (a.symbol.past > 0 && b.symbol.past > 0 && a.symbol != b.symbol) { return Returned { clash: true }; }
    if b.symbol.past > 0 { return b; }
    return a;
}
recursive fn returned_local(part: MaybeNode, spec: SpecId) -> Returned {
    if part.past == 0 { return Returned {}; }
    let n = the_node(part); let x = ctx.nodes[n];
    if x.tag == N_FUNCTION { return Returned {}; }
    if x.tag == N_RETURN {
        let arg = first_child(n);
        if arg.past == 0 || ctx.nodes[the_node(arg)].tag != N_NAME { return Returned { clash: true }; }
        let symbol = ctx.nodes[the_node(arg)].symbol;
        if symbol_function(the_symbol(symbol)) != some_spec(spec) { return Returned { clash: true }; }
        return Returned { symbol: symbol };
    }
    var result = Returned {};
    for sub in [x.a, x.b, x.c] { result = returned_both(result, returned_local(sub, spec)); }
    var e = x.first.past;
    while e > 0 {
        result = returned_both(result, returned_local(some_node(ctx.edges[e - 1].value), spec));
        e = ctx.edges[e - 1].next.past;
    }
    return result;
}
fn c_signature(id: SpecId) {
    let spec = ctx.specializations[id]; let result = the_type(spec.result);
    emit(str("static ", if ctx.types[result].size_class > 0 { "void" } else { c_type(result) }, " gg_function_", id, "("));
    var e = ctx.nodes[spec.parameters].first.past; var comma = false;
    while e > 0 {
        let symbol = the_symbol(ctx.nodes[ctx.edges[e - 1].value].symbol);
        if comma { emit(", "); } comma = true;
        emit(str(c_type(symbol_type(symbol)), " p", symbol)); e = ctx.edges[e - 1].next.past;
    }
    let parent = symbol_function(spec.symbol).past;
    if parent > 0 { if comma { emit(", "); } emit(str("struct gg_frame_", parent - 1, " *parent")); comma = true; }
    if ctx.types[result].size_class > 0 { if comma { emit(", "); } emit("gg_reference result"); comma = true; }
    if comma { emit(", "); } emit("int64_t base)");
}
fn c_frames() {
    emit("static struct {\n  unsigned char dummy;\n");
    for s, i in ctx.symbols { if s.kind == 2 && s.scope == 0 { emit(str("  ", c_type(the_type(s.ty)), " ", c_name(i as SymbolId), ";\n")); } }
    emit("} gg_globals;\n");
    for spec, i in ctx.specializations {
        let id = i as SpecId;
        if ctx.nodes[the_node(ctx.symbols[spec.symbol].decl)].flags & 2 != 0 { continue; }
        let parent = symbol_function(spec.symbol).past;
        emit(str("struct gg_frame_", id, " {\n  int64_t base;\n"));
        if parent > 0 { emit(str("  struct gg_frame_", parent - 1, " *parent;\n")); }
        if ctx.types[the_type(spec.result)].size_class > 0 { emit("  gg_reference result;\n"); }
        let own = some_spec(id);
        for s, j in ctx.symbols {
            if s.kind != 2 || s.scope == 0 || ctx.scopes[s.scope].function != own { continue; }
            let symbol = j as SymbolId;
            if spec.returned != some_symbol(symbol) { emit(str("  ", c_type(the_type(s.ty)), " ", c_name(symbol), ";\n")); }
        }
        emit("};\n"); c_signature(id); emit(";\n");
    }
}
fn prepare_emission() {
    // Rendering itself uses byte types; close that dependency before emitting
    // the helper prototypes rather than discovering it in their bodies.
    byte_type();
    for spec, i in ctx.specializations {
        if ctx.types[the_type(spec.result)].size_class > 0 { ctx.specializations[i].returned = returned_local(spec.body, i as SpecId).symbol; }
    }
    for s, i in ctx.symbols {
        if s.kind != 2 || s.ty.past == 0 { continue; }
        if s.scope != 0 && ctx.scopes[s.scope].function.past == 0 { error_at(s.token, "not implemented yet: a local in a global's initializer"); }
        let t = ctx.types[the_type(s.ty)];
        if s.scope == 0 {
            let slots = if t.size_class == 2 { 1 } else { t.slots };
            if slots > 0 { ctx.symbols[i].slot = now.c_global_slots; now.c_global_slots += slots; }
        } else if t.size_class == 2 {
            let owner = the_spec(ctx.scopes[s.scope].function);
            if !is_returned(i as SymbolId) { ctx.symbols[i].slot = ctx.specializations[owner].c_slots; ctx.specializations[owner].c_slots++; }
        }
    }
}
// Where the function that is being emitted puts its result: the caller's
// storage, or for a fixed one a temporary of its own.
fn c_result() -> CValue {
    let function = now.c_function.past;
    if function > 0 {
        let ty = the_type(ctx.specializations[function - 1].result);
        if ctx.types[ty].size_class > 0 { return CValue { code: "(*result.header)", ty: ty, address: "result.header", stack: "result.stack" }; }
        if ty != 0 { return c_stored(temporary_name(now.c_result), ty); }
    }
    return no_c_value();
}
fn emit_function(id: SpecId) {
    let spec = ctx.specializations[id]; let decl = ctx.nodes[the_node(ctx.symbols[spec.symbol].decl)];
    let result = the_type(spec.result);
    if decl.flags & 2 != 0 { return; }
    now.c_function = some_spec(id); now.c_slots = spec.c_slots;
    let declaration_start = ctx.c_declarations.len;
    let signature_start = ctx.c_output.len;
    c_signature(id); emit(" {\n");
    ctx.c_final.append(ctx.c_output[signature_start..]);
    format(ctx.c_final, "  struct gg_frame_", id, " frame;\n");
    let body_start = ctx.c_output.len;
    emit("  frame.base = base;\n");
    if symbol_function(spec.symbol).past > 0 { emit("  frame.parent = parent;\n"); }
    if ctx.types[result].size_class > 0 { emit("  frame.result = result;\n"); }
    else if result != 0 { now.c_result = now.c_temporary; temporary(result); }
    var e = ctx.nodes[spec.parameters].first.past;
    while e > 0 { let symbol = the_symbol(ctx.nodes[ctx.edges[e - 1].value].symbol); emit(str("  ", c_symbol(symbol), " = p", symbol, ";\n")); e = ctx.edges[e - 1].next.past; }
    c_into(the_node(spec.body), c_result());
    emit("gg_done:;\n");
    if now.c_slots > 0 {
        let k = raw_temporary("int64_t"); emit(str("  for (", k, " = 0; ", k, " < ", now.c_slots, "; ", k, "++) gg_stacks[base + ", k, "].top = 0;\n"));
    }
    if result != 0 && ctx.types[result].size_class == 0 { emit(str("  return ", c_result().code, ";\n")); }
    emit("}\n");
    ctx.c_final.append(ctx.c_declarations[declaration_start..]); ctx.c_final.append(ctx.c_output[body_start..]);
}
fn generate_c() {
    prepare_emission();
    ctx.c_final.append(runtime_source()); ctx.c_final.push('\n');
    let type_start = ctx.c_output.len;
    for t, i in ctx.types { emit_type(i as TypeId); }
    c_format_helpers(); c_frames(); ctx.c_final.append(ctx.c_output[type_start..]);
    for spec, i in ctx.specializations { emit_function(i as SpecId); }
    now.c_function = MaybeSpec {}; now.c_slots = 0;
    let declaration_start = ctx.c_declarations.len; let body_start = ctx.c_output.len;
    emit(str("  struct { int64_t base; } frame;\n  frame.base = ", now.c_global_slots, ";\n  gg_argc = argc; gg_argv = argv;\n"));
    for n in ctx.global_order { c_statement(n); }
    var main_id = -1;
    for spec, i in ctx.specializations {
        let symbol = ctx.symbols[spec.symbol]; if symbol.ns.past == 0 && symbol.scope == 0 && ctx.tokens[symbol.token].text == "main" { main_id = i; }
    }
    emit(str("  gg_function_", main_id, "(frame.base + ", now.c_slots, ");\n  return 0;\n}\n"));
    ctx.c_final.append("static int gg_program(int argc, char **argv) {\n");
    ctx.c_final.append(ctx.c_declarations[declaration_start..]); ctx.c_final.append(ctx.c_output[body_start..]);
    ctx.c_final.append("int main(int argc, char **argv) {\n#ifdef _MSC_VER\n  __try { return gg_program(argc, argv); }\n  __except (GetExceptionCode() == EXCEPTION_STACK_OVERFLOW ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {\n    _resetstkoflw(); gg_fail(\"native call stack overflow\"); return 1;\n  }\n#else\n  return gg_program(argc, argv);\n#endif\n}\n");
}
