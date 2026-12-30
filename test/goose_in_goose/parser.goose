// Recursive descent plus precedence climbing. Recursive activations own only
// fixed-size state; list cells and syntax nodes live in the outside arenas.

fn here() -> TokenId { return now.cursor as TokenId; }
fn behind() -> TokenId { return (now.cursor as i64 - 1) as TokenId; }
fn at(s: const u8[:]) -> bool { ctx.tokens[here()].kind != TK_STRING && ctx.tokens[here()].text == s }
fn ahead(s: const u8[:]) -> bool {
    let next = now.cursor as i64 + 1;
    return next < now.parse_limit && ctx.tokens[next].kind != TK_STRING && ctx.tokens[next].text == s;
}
fn take(s: const u8[:]) -> bool {
    if at(s) { now.cursor++; return true; }
    return false;
}
fn expect(s: const u8[:]) -> TokenId {
    let t = here();
    if !take(s) { error_at(here(), str("expected '", s, "', got '", ctx.tokens[here()].text, "'")); }
    return t;
}
fn reserved(s: const u8[:]) -> bool {
    for word in ["fn", "thread_fn", "recursive", "extern", "struct", "enum", "type", "import", "namespace", "let", "var", "const", "reusable", "if", "else", "while", "for", "in", "loop", "block", "guard", "match", "return", "break", "continue", "true", "false", "null", "self", "as", "pad"] {
        if s == word { return true; }
    }
    return false;
}
fn identifier() -> TokenId {
    let t = here();
    if ctx.tokens[t].kind != TK_NAME || reserved(ctx.tokens[t].text) { error_at(t, "expected identifier"); }
    now.cursor++;
    return t;
}
fn name_node(tag: i64) -> NodeId {
    var explicit = false;
    var ns = now.current_namespace;
    var t = here();
    if take("::") { ns = MaybeToken {}; explicit = true; t = identifier(); }
    else {
        t = identifier();
        if take("::") { ns = some_token(t); t = identifier(); explicit = true; }
    }
    let n = node(tag, t);
    ctx.nodes[n].ns = ns;
    if explicit { ctx.nodes[n].flags = 1; }
    return n;
}

fn close_angle() {
    if take(">") { return; }
    // Split an observed >> in place. The second character remains at cursor.
    if at(">>") {
        ctx.tokens[here()].text = ">";
        ctx.tokens[here()].column++;
        ctx.tokens[here()].offset++;
        return;
    }
    error_at(here(), "expected '>'");
}

fn index_type_syntax(base: NodeId) -> NodeId {
    let n = node(N_TYPE_INDEX, here());
    ctx.nodes[n].flags = if at("in") { INT_INDEX } else { INT_BOUND };
    now.cursor++;
    ctx.nodes[n].a = some_node(base); ctx.nodes[n].b = some_node(name_node(N_NAME));
    if take(".") { ctx.nodes[n].c = some_node(node(N_NAME, identifier())); }
    return n;
}
recursive fn parse_type() -> NodeId {
    let qualified = take("const");
    var applied = false;
    var n = if take("(") { let inner = parse_type(); expect(")"); inner }
    else if take("fn") {
        let function = node(N_TYPE, behind());
        if take("(") {
            if !at(")") {
                loop { child(function, parse_type()); if !take(",") || at(")") { break; } }
            }
            expect(")");
            if take("->") {
                let r = node(N_BLOCK, here());
                ctx.nodes[function].b = some_node(r);
                if take("(") {
                    loop { child(r, parse_type()); if !take(",") || at(")") { break; } }
                    expect(")");
                } else { child(r, parse_type()); }
            }
        }
        function
    } else {
        let named = name_node(N_TYPE);
        let spelling = ctx.tokens[ctx.nodes[named].token].text;
        let unsigned = spelling == "u8" || spelling == "u16" || spelling == "u32" || spelling == "u64";
        // An index or bound type takes no postfix.
        if unsigned && (at("in") || at("upto")) { return index_type_syntax(named); }
        let primitive = spelling == "bool" || spelling == "varint" || spelling == "i8" || spelling == "i16" || spelling == "i32" || spelling == "i64" || unsigned || spelling == "f32" || spelling == "f64";
        if !primitive && take("<") { parse_type_args(named); }
        named
    };
    loop {
        let t = here();
        var outer = n;
        if take("[") {
            if take(":") { outer = node(N_TYPE_SLICE, t); }
            else {
                outer = node(N_TYPE_ARRAY, t);
                if at("]") { ctx.nodes[outer].flags = 1; }
                else if take(">") {
                    expect(".."); ctx.nodes[outer].flags = 3;
                    if take("<") { ctx.nodes[outer].flags = 4; }
                } else if take("..") {
                    ctx.nodes[outer].flags = 2;
                    if !at("]") { ctx.nodes[outer].b = some_node(expression(0, true, false)); }
                } else if (at("u8") || at("u16") || at("u32") || at("u64") || at("varint")) && ahead("]") {
                    ctx.nodes[outer].flags = 1;
                    ctx.nodes[outer].b = some_node(node(N_TYPE, identifier()));
                } else {
                    if (at("i8") || at("i16") || at("i32") || at("i64")) && ahead("]") { error_at(here(), "array length storage must be unsigned"); }
                    ctx.nodes[outer].b = some_node(expression(0, true, false));
                }
            }
            expect("]");
        } else if take("&") {
            outer = node(N_TYPE_REF, t);
            if take("<") {
                ctx.nodes[outer].b = some_node(node(N_TYPE, identifier()));
                if take("in") { ctx.nodes[outer].c = some_node(name_node(N_NAME)); }
                close_angle();
            }
        } else if take("?") {
            if ctx.nodes[n].tag == N_TYPE_OPTIONAL { error_at(t, "type is already optional"); }
            outer = node(N_TYPE_OPTIONAL, t);
        }
        else if take("..") { outer = node(N_TYPE_MODE, t); }
        else if take(".") { outer = node(N_TYPE_MEMBER, identifier()); }
        else { break; }
        ctx.nodes[outer].a = some_node(n);
        n = outer;
        if qualified && !applied && (ctx.nodes[n].tag == N_TYPE_REF || ctx.nodes[n].tag == N_TYPE_SLICE) {
            ctx.nodes[n].flags |= 16; applied = true;
        }
    }
    if qualified && !applied { ctx.nodes[n].flags |= 16; }
    return n;
}
recursive fn parse_type_args(n: NodeId) {
    if at(">") || at(">>") { error_at(here(), "empty type argument list"); }
    loop { child(n, parse_type()); if !take(",") || at(">") || at(">>") { break; } }
    close_angle();
}
fn generic_ahead() -> bool {
    if !at("<") { return false; }
    let limit = now.parse_limit;
    var p = now.cursor as i64;
    var depth = 0;
    var brackets = 0;
    while p < limit {
        let s = ctx.tokens[p].text;
        if s == "[" { brackets++; }
        if s == "]" { brackets--; }
        if brackets == 0 {
            if s == "<" { depth++; }
            if s == ">" { depth--; }
            if s == ">>" { depth -= 2; }
        }
        if depth <= 0 {
            if p + 1 >= limit { return false; }
            let after = ctx.tokens[p + 1].text;
            if after == "(" || after == "{" { return true; }
            return after == "." && p + 3 < limit && ctx.tokens[p + 2].kind == TK_NAME && ctx.tokens[p + 3].text == "{";
        }
        if s == ";" || s == "=" || s == "}" { return false; }
        p++;
    }
    return false;
}
fn precedence(s: const u8[:]) -> i64 {
    if s == "||" { return 1; }
    if s == "&&" { return 2; }
    if s == "==" || s == "!=" || s == ".==" || s == ".!=" { return 3; }
    if s == "<" || s == "<=" || s == ">" || s == ">=" { return 4; }
    if s == "|" { return 5; }
    if s == "^" { return 6; }
    if s == "&" { return 7; }
    if s == "<<" || s == ">>" { return 8; }
    if s == "+" || s == "-" { return 9; }
    if s == "*" || s == "/" || s == "%" { return 10; }
    return 0;
}
fn ended(n: NodeId) -> bool {
    let t = ctx.nodes[n].tag;
    return t == N_BLOCK || t == N_IF || t == N_WHILE || t == N_FOR || t == N_LOOP || t == N_EARLY || t == N_MATCH || t == N_FUNCTION || t == N_FUNVAL || (t == N_CALL && ctx.nodes[n].flags & 128 != 0);
}

recursive fn expression(minimum: i64, constructs: bool, statement: bool) -> NodeId {
    now.parse_depth++;
    if now.parse_depth > 256 { error_at(here(), "syntax nesting exceeds 256 levels"); }
    var left = primary(constructs);
    loop {
        if statement && ended(left) { break; }
        let t = here();
        if take("(") {
            let n = node(N_CALL, t);
            ctx.nodes[n].a = some_node(left);
            if !at(")") {
                loop { child(n, expression(0, true, false)); if !take(",") || at(")") { break; } }
            }
            expect(")");
            left = n;
            if constructs && at("{") { child(n, function_value()); ctx.nodes[n].flags |= 128; }
        } else if take(".") {
            let n = node(N_MEMBER, identifier()); ctx.nodes[n].a = some_node(left); left = n;
        } else if take("[") {
            let n = node(N_INDEX, t);
            ctx.nodes[n].a = some_node(left);
            if take("^") { ctx.nodes[n].flags |= 1; }
            if !at("..") { ctx.nodes[n].b = some_node(expression(0, true, false)); }
            if take("..") {
                ctx.nodes[n].tag = N_SLICE;
                if take("^") { ctx.nodes[n].flags |= 2; }
                if !at("]") { ctx.nodes[n].c = some_node(expression(0, true, false)); }
            }
            expect("]"); left = n;
        } else if take("as") {
            let n = node(N_CAST, t);
            ctx.nodes[n].a = some_node(left);
            if take("!") { ctx.nodes[n].flags = 1; }
            ctx.nodes[n].b = some_node(parse_type()); left = n;
        } else if (ctx.nodes[left].tag == N_NAME || ctx.nodes[left].tag == N_MEMBER) && generic_ahead() {
            expect("<"); parse_type_args(left);
        } else if constructs && at("{") && (ctx.nodes[left].tag == N_NAME || ctx.nodes[left].tag == N_MEMBER) {
            let n = node(N_CONSTRUCT, expect("{")); ctx.nodes[n].a = some_node(left);
            var style = 0;
            if !at("}") {
                loop {
                    let item = node(N_INIT, here());
                    if ctx.tokens[here()].kind == TK_NAME && ahead(":") {
                        if style == 2 { error_at(here(), "cannot mix named and positional fields"); }
                        style = 1; ctx.nodes[item].flags = 1; identifier(); expect(":");
                    } else {
                        if style == 1 { error_at(here(), "cannot mix named and positional fields"); }
                        style = 2;
                    }
                    ctx.nodes[item].a = some_node(expression(0, true, false)); child(n, item);
                    if !take(",") || at("}") { break; }
                }
            }
            expect("}"); left = n;
        } else {
            let rank = precedence(ctx.tokens[here()].text);
            if rank == 0 || rank < minimum { break; }
            now.cursor++;
            let right = expression(rank + 1, constructs, false);
            let n = node(N_BINARY, t); ctx.nodes[n].a = some_node(left); ctx.nodes[n].b = some_node(right); left = n;
        }
    }
    now.parse_depth--;
    return left;
}
recursive fn primary(constructs: bool) -> NodeId {
    let t = here();
    let k = ctx.tokens[t].kind;
    if take("-") || take("!") || take("~") || take("&") {
        let n = node(N_UNARY, t); ctx.nodes[n].a = some_node(expression(11, constructs, false)); return n;
    }
    if take("(") {
        // A grouping node prevents a block-ended operand from ending its
        // surrounding statement: (if c { 1 } else { 2 }) + 3.
        let n = node(N_UNARY, t); ctx.nodes[n].a = some_node(expression(0, true, false)); expect(")"); return n;
    }
    if at("{") { return parse_block(); }
    if take("if") {
        let n = node(N_IF, t); ctx.nodes[n].a = some_node(expression(0, false, false)); ctx.nodes[n].b = some_node(parse_block());
        if take("else") { if at("if") { ctx.nodes[n].c = some_node(primary(false)); } else { ctx.nodes[n].c = some_node(parse_block()); } }
        return n;
    }
    if take("while") {
        let n = node(N_WHILE, t); ctx.nodes[n].a = some_node(expression(0, false, false)); ctx.nodes[n].b = some_node(parse_block()); return n;
    }
    if take("loop") || take("block") {
        var tag = N_LOOP; if ctx.tokens[t].text == "block" { tag = N_EARLY; }
        let n = node(tag, t); ctx.nodes[n].a = some_node(parse_block()); return n;
    }
    if take("for") {
        let n = node(N_FOR, t);
        if take("&") { ctx.nodes[n].flags = 1; }
        ctx.nodes[n].a = some_node(node(N_NAME, identifier()));
        if take(",") { child(n, node(N_NAME, identifier())); }
        expect("in"); ctx.nodes[n].b = some_node(expression(0, false, false));
        if take("..") {
            let r = node(N_RANGE, behind()); ctx.nodes[r].a = ctx.nodes[n].b; ctx.nodes[r].b = some_node(expression(0, false, false)); ctx.nodes[n].b = some_node(r);
        }
        ctx.nodes[n].c = some_node(parse_block()); return n;
    }
    if take("return") || take("break") || take("continue") {
        var tag = N_RETURN;
        if ctx.tokens[t].text == "break" { tag = N_BREAK; }
        if ctx.tokens[t].text == "continue" { tag = N_CONTINUE; }
        let n = node(tag, t);
        if tag != N_CONTINUE && !at(";") && !at("}") && !at("from") {
            loop { child(n, expression(0, true, false)); if !take(",") { break; } }
        }
        if tag == N_RETURN && take("from") { ctx.nodes[n].a = some_node(name_node(N_NAME)); }
        return n;
    }
    if take("match") {
        let n = node(N_MATCH, t); ctx.nodes[n].a = some_node(expression(0, false, false)); expect("{");
        while !at("}") {
            let arm = node(N_ARM, here());
            if ctx.tokens[here()].kind == TK_NAME {
                ctx.nodes[arm].a = some_node(name_node(N_NAME));
                if take("&") { ctx.nodes[arm].flags = 1; }
                if !at("=>") { ctx.nodes[arm].b = some_node(node(N_NAME, identifier())); }
            } else {
                ctx.nodes[arm].a = some_node(expression(5, false, false));
                if take("..") {
                    let r = node(N_RANGE, behind()); ctx.nodes[r].a = ctx.nodes[arm].a; ctx.nodes[r].b = some_node(expression(5, false, false)); ctx.nodes[arm].a = some_node(r);
                }
            }
            expect("=>"); ctx.nodes[arm].c = some_node(expression(0, true, false)); child(n, arm);
            if !take(",") { break; }
        }
        expect("}"); return n;
    }
    if take("[") {
        let n = node(N_ARRAY, t);
        if take("..") { ctx.nodes[n].tag = N_LIMITED; ctx.nodes[n].a = some_node(expression(0, true, false)); }
        else if !at("]") {
            let first = expression(0, true, false);
            if take(";") { ctx.nodes[n].tag = N_FILL; ctx.nodes[n].a = some_node(first); ctx.nodes[n].b = some_node(expression(0, true, false)); }
            else {
                child(n, first);
                while take(",") && !at("]") { child(n, expression(0, true, false)); }
            }
        }
        expect("]"); return n;
    }
    if take("true") || take("false") { return node(N_BOOL, t); }
    if take("null") { return node(N_NULL, t); }
    if take("self") { return node(N_SELF, t); }
    if k == TK_INT { now.cursor++; return node(N_INT, t); }
    if k == TK_FLOAT { now.cursor++; return node(N_FLOAT, t); }
    if k == TK_STRING { now.cursor++; return node(N_STRING, t); }
    if k == TK_NAME || at("::") { return name_node(N_NAME); }
    error_at(t, "expected expression");
    return primary(constructs);
}

recursive fn function_value() -> NodeId {
    let n = node(N_FUNVAL, expect("{"));
    let params = node(N_BLOCK, here()); ctx.nodes[n].a = some_node(params);
    let limit = now.parse_limit;
    var p = now.cursor as i64;
    while p < limit && ctx.tokens[p].text != "=>" && ctx.tokens[p].text != ";" && ctx.tokens[p].text != "}" && ctx.tokens[p].text != "{" { p++; }
    if p < limit && ctx.tokens[p].text == "=>" {
        loop {
            let param = node(N_PARAM, here());
            if take("var") { ctx.nodes[param].flags = 1; }
            ctx.nodes[param].token = identifier();
            if take(":") { ctx.nodes[param].a = some_node(parse_type()); }
            child(params, param);
            if !take(",") { break; }
        }
        expect("=>");
    }
    ctx.nodes[n].b = some_node(block_contents(ctx.nodes[n].token));
    return n;
}
fn assignment_op(s: const u8[:]) -> bool {
    for op in ["=", ".=", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<=", ">>=", "++", "--"] { if s == op { return true; } }
    return false;
}
recursive fn binding() -> NodeId {
    let n = node(N_BIND, here());
    if take("reusable") { ctx.nodes[n].flags |= 4; if take("[") { expect("]"); ctx.nodes[n].flags |= 8; } }
    if take("var") { ctx.nodes[n].flags |= 1; }
    else if take("const") { ctx.nodes[n].flags |= 2; }
    else { expect("let"); }
    loop { child(n, name_node(N_NAME)); if !take(",") { break; } }
    if take(":") { ctx.nodes[n].a = some_node(parse_type()); }
    if take("=") || take(".=") {
        if ctx.tokens[behind()].text == ".=" { ctx.nodes[n].flags |= 16; }
        let values = node(N_BLOCK, here()); ctx.nodes[n].b = some_node(values);
        loop { let value = expression(0, true, false); ctx.nodes[value].standalone = true; child(values, value); if !take(",") { break; } }
    }
    expect(";"); return n;
}
recursive fn block_contents(t: TokenId) -> NodeId {
    let n = node(N_BLOCK, t);
    while !at("}") {
        if take(";") { continue; }
        if at("let") || at("var") || at("const") || at("reusable") { child(n, binding()); continue; }
        if at("fn") || at("recursive") { child(n, function_decl(true)); continue; }
        if at("guard") { guard_statement(n); return n; }
        let e = expression(0, true, true);
        if assignment_op(ctx.tokens[here()].text) {
            let a = node(N_ASSIGN, here()); now.cursor++; ctx.nodes[a].a = some_node(e);
            if ctx.tokens[ctx.nodes[a].token].text != "++" && ctx.tokens[ctx.nodes[a].token].text != "--" { ctx.nodes[a].b = some_node(expression(0, true, false)); ctx.nodes[the_node(ctx.nodes[a].b)].standalone = true; }
            expect(";"); child(n, a);
        } else if take(";") { let s = node(N_EXPR_STMT, ctx.nodes[e].token); ctx.nodes[s].a = some_node(e); ctx.nodes[e].standalone = true; child(n, s); }
        else if at("}") { ctx.nodes[n].a = some_node(e); break; }
        else if ended(e) { child(n, e); }
        else { error_at(here(), "expected ';' after statement"); }
    }
    expect("}"); return n;
}
recursive fn parse_block() -> NodeId { let t = expect("{"); return block_contents(t); }
// `guard c; rest` is `if c { rest }` and `guard c else { s } rest` is
// `if c { rest } else { s }`, rest being the rest of block n, '}' included:
// the if stands where the guard did, as n's value where rest has one.
recursive fn guard_statement(n: NodeId) {
    let g = node(N_IF, here()); now.cursor++;
    ctx.nodes[g].a = some_node(expression(0, false, false));
    if take("else") { ctx.nodes[g].c = some_node(parse_block()); } else { expect(";"); }
    let rest = block_contents(ctx.nodes[g].token);
    ctx.nodes[g].b = some_node(rest);
    if ctx.nodes[rest].a.past > 0 { ctx.nodes[n].a = some_node(g); } else { child(n, g); }
}

recursive fn generics(n: NodeId) {
    if !take("<") { return; }
    loop {
        let g = node(N_GENERIC, identifier());
        if take(":") { ctx.nodes[g].a = some_node(parse_type()); }
        child(n, g);
        if !take(",") || at(">") || at(">>") { break; }
    }
    close_angle();
}
recursive fn function_decl(nested: bool) -> NodeId {
    var flags = 0;
    var foreign_name = MaybeToken {};
    if take("extern") { flags |= 2; if ctx.tokens[here()].kind == TK_STRING { foreign_name = some_token(here()); now.cursor++; } }
    if take("recursive") { flags |= 1; }
    if take("thread_fn") { flags |= 4; } else { expect("fn"); }
    let n = name_node(N_FUNCTION);
    if nested && ctx.nodes[n].flags & 1 != 0 { error_at(ctx.nodes[n].token, "a nested function cannot name a namespace"); }
    ctx.nodes[n].flags = flags; ctx.nodes[n].foreign_name = foreign_name;
    let old_namespace = now.current_namespace; now.current_namespace = ctx.nodes[n].ns;
    generics(n);
    let params = node(N_BLOCK, expect("(")); ctx.nodes[n].a = some_node(params);
    if !at(")") {
        loop {
            var mutable = false; if take("var") { mutable = true; }
            let p = node(N_PARAM, identifier());
            if mutable { ctx.nodes[p].flags = 1; }
            if take(":") { ctx.nodes[p].a = some_node(parse_type()); }
            child(params, p);
            if !take(",") || at(")") { break; }
        }
    }
    expect(")");
    if take("->") {
        let results = node(N_BLOCK, here()); ctx.nodes[n].b = some_node(results);
        loop { child(results, parse_type()); if !take(",") { break; } }
    }
    if flags & 2 != 0 {
        if take("=") && ctx.tokens[here()].kind == TK_STRING { ctx.nodes[n].foreign_name = some_token(here()); now.cursor++; }
        expect(";");
    } else { ctx.nodes[n].c = some_node(parse_block()); }
    now.current_namespace = old_namespace;
    return n;
}
recursive fn fields(n: NodeId) {
    expect("{");
    while !at("}") {
        if take("pad") {
            let p = node(N_PAD, behind());
            if ctx.tokens[here()].kind == TK_INT { ctx.nodes[p].a = some_node(node(N_INT, here())); now.cursor++; }
            child(n, p);
        } else {
            var flags = 0;
            if take("let") { flags = 1; } else if take("const") { flags = 2; }
            let f = node(N_FIELD, identifier()); ctx.nodes[f].flags = flags;
            expect(":"); ctx.nodes[f].a = some_node(parse_type());
            if take("=") { ctx.nodes[f].b = some_node(expression(0, true, false)); }
            child(n, f);
        }
        if !take(",") { break; }
    }
    expect("}");
}
fn parse(file: SourceId) {
    now.cursor = ctx.sources[file].first; now.parse_limit = ctx.sources[file].limit; now.current_namespace = MaybeToken {};
    var had_namespace = false;
    var had_declaration = false;
    while ctx.tokens[here()].kind != TK_END {
        if take(";") { continue; }
        if take("namespace") {
            if had_namespace || had_declaration { error_at(here(), "namespace must precede declarations and occur once"); }
            now.current_namespace = some_token(identifier()); had_namespace = true; expect(";"); continue;
        }
        if take("import") {
            let n = node(N_IMPORT, behind());
            if take(".") { ctx.nodes[n].flags = 1; }
            loop { child(n, node(N_NAME, identifier())); if !take(".") { break; } }
            expect(";"); ctx.declarations.push(n); continue;
        }
        had_declaration = true;
        if at("fn") || at("recursive") || at("thread_fn") || at("extern") { ctx.declarations.push(function_decl(false)); }
        else if at("struct") || at("enum") || (at("root") && ahead("struct")) {
            let root = take("root");
            var tag = N_ENUM; if !take("enum") { expect("struct"); tag = N_STRUCT; }
            let n = name_node(tag); if root { ctx.nodes[n].flags |= NODE_ROOT; }
            let old = now.current_namespace; now.current_namespace = ctx.nodes[n].ns;
            let gen = node(N_BLOCK, here()); ctx.nodes[n].a = some_node(gen); generics(gen);
            if tag == N_STRUCT { fields(n); }
            else {
                expect("{");
                while !at("}") {
                    let v = node(N_VARIANT, identifier());
                    if at("{") { fields(v); }
                    child(n, v);
                    if !take(",") { break; }
                }
                expect("}");
            }
            now.current_namespace = old; ctx.declarations.push(n);
        } else if take("type") {
            let n = name_node(N_ALIAS); expect("="); ctx.nodes[n].a = some_node(parse_type()); expect(";"); ctx.declarations.push(n);
        } else if at("let") || at("var") || at("const") || at("reusable") {
            let n = binding();
            if ctx.nodes[n].b.past == 0 { error_at(ctx.nodes[n].token, "global declarations require an initializer"); }
            ctx.declarations.push(n);
        }
        else { error_at(here(), "expected top-level declaration"); }
    }
}
