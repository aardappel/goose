// Bind const-for uses before namespace type resolution. Binding identities
// survive cloning; shadowing is decided at the definition, never at a call.
#pragma once

namespace goose {

struct ExpansionBinder {
    struct Binding {
        string_view name;
        int id;
        bool accessor;
        bool type;
        bool forwardfn = false;
        int fndepth = 0;
    };
    vector<Binding> bindings;
    int next = 0;
    int fndepth = 0;

    Binding Find(string_view name, bool type = false) {
        for (auto i = bindings.rbegin(); i != bindings.rend(); ++i) {
            if (i->forwardfn && i->fndepth >= fndepth) continue;
            if (i->name == name && (!type || i->type)) return *i;
        }
        return { name, 0, false, false };
    }
    // Runtime variables/functions hide expression and accessor uses, but
    // do not hide type parameters in type positions (as for normal generics).
    void Hide(string_view name, bool type = false) { bindings.push_back({ name, 0, false, type }); }
    struct Scope {
        ExpansionBinder &b;
        size_t base;
        Scope(ExpansionBinder &b) : b(b), base(b.bindings.size()) {}
        ~Scope() { b.bindings.resize(base); }
    };

    void Type(TypeExpr *t) {
        if (!t) return;
        switch (t->kind) {
            case TY_UNRESOLVED: case TY_GENERIC: {
                auto b = Find(t->named->name, true);
                if (b.id) {
                    t->kind = TY_GENERIC;
                    t->named->expansionbinding = b.id;
                }
                for (auto a : t->named->args) Type(a);
                break;
            }
            case TY_ARRAY:
                Type(t->arr->sub);
                Walk(t->arr->sizeexpr);
                // A nearer const-for binding owns this extent, not an
                // enclosing integer generic parameter with the same name.
                if (auto id = Is<Ident>(t->arr->sizeexpr); id && id->expansionbinding) {
                    id->generic_extent = false;
                    t->arr->sizeparam = {};
                }
                break;
            case TY_SLICE: Type(t->sub); break;
            case TY_REF: Type(t->ref->sub); break;
            case TY_VARIANT: Type(t->var->adt); break;
            case TY_FN:
                for (auto a : t->fn->args) Type(a);
                for (auto r : t->fn->rets) Type(r);
                break;
            default: break;
        }
    }
    void Inits(vector<FieldInit> &inits) {
        for (auto &fi : inits) {
            auto b = Find(fi.name);
            if (b.accessor) fi.expansionbinding = b.id;
            Walk(fi.val);
        }
    }
    // A pattern's names bind as uses do: a variants<E> binding names its
    // variant there (cloning substitutes the variant's name).
    void Arms(vector<MatchArm> &arms) {
        for (auto &a : arms) {
            if (a.expansion) { Walk(a.expansion); continue; }
            for (auto &p : a.pat.items) { Walk(p.lo); Walk(p.hi); }
            Scope scope(*this);
            Hide(a.pat.binder); Walk(a.body);
        }
    }
    void Function(SFunction *sf) {
        Scope scope(*this);
        Hide(sf->name);
        for (auto &g : sf->generics) Hide(g.name, true);
        for (auto &g : sf->generics) Type(g.bound);
        // Parameters hide enclosing expansion bindings throughout the signature.
        for (auto &p : sf->params) Hide(p.name);
        fndepth++;
        for (auto &p : sf->params) { Type(p.type); Walk(p.defaultval); }
        for (auto t : sf->rets) Type(t);
        Walk(sf->body);
        for (auto &r : sf->retnames) Hide(r.name);
        Walk(sf->promise);
        fndepth--;
    }
    void Walk(Node *n) {
        if (!n) return;
        if (auto cf = Is<ConstFor>(n)) {
            for (auto t : cf->types) Type(t);
            for (auto c : cf->constants) Walk(c);
            Scope scope(*this);
            for (size_t i = 0; i < cf->names.size(); i++) {
                auto id = ++next;
                cf->bindings.push_back(id);
                bindings.push_back({ cf->names[i], id, cf->source == ES_FIELDS && i == 1, true });
            }
            Walk(cf->body);
            Inits(cf->inits);
            Arms(cf->arms);
            return;
        }
        if (auto ci = Is<ConstIf>(n)) {
            // Conditions bind in the enclosing scope; each body is a scope
            // of its own (the Block case).
            for (auto &br : ci->branches) {
                Walk(br.cond);
                Walk(br.body);
                Inits(br.inits);
                Arms(br.arms);
            }
            return;
        }
        if (auto q = Is<ConstQuery>(n)) {
            // has_default<A> names an accessor binding; any other name stays
            // unbound, which the check diagnoses.
            if (q->query == Q_HAS_DEFAULT) {
                auto b = Find(q->name);
                if (b.accessor) n->expansionbinding = b.id;
            }
            for (auto t : q->types) Type(t);
            return;
        }
        if (auto b = Is<Block>(n)) {
            Scope scope(*this);
            // Nested function bodies see every sibling function declared in
            // enclosing blocks, even ones written after them (§7.5).
            for (auto st : b->stmts)
                if (auto fd = Is<FnDecl>(st))
                    bindings.push_back({ fd->sf->name, 0, false, false, true, fndepth });
            for (auto st : b->stmts) {
                if (auto vd = Is<VarDecl>(st); vd && vd->inits.size() == vd->names.size() &&
                    vd->names.size() > 1) {
                    Type(vd->type);
                    for (size_t i = 0; i < vd->names.size(); i++) {
                        Walk(vd->inits[i]);
                        Hide(vd->names[i]);
                    }
                    continue;
                }
                Walk(st);
                if (auto vd = Is<VarDecl>(st)) for (auto name : vd->names) Hide(name);
                if (auto fd = Is<FnDecl>(st)) Hide(fd->sf->name);
            }
            Walk(b->tail);
            return;
        }
        if (auto fd = Is<FnDecl>(n)) { Function(fd->sf); return; }
        if (auto fv = Is<FunVal>(n)) {
            Scope scope(*this);
            if (!fv->explicit_params) Hide("it");
            for (auto &p : fv->params) Hide(p.name);
            for (auto &p : fv->params) Type(p.type);
            Walk(fv->body);
            return;
        }
        if (auto fl = Is<ForLoop>(n)) {
            Type(fl->vartype); Type(fl->idxtype); Walk(fl->iter);
            Scope scope(*this);
            Hide(fl->var); Hide(fl->idxvar); Walk(fl->body);
            return;
        }
        if (auto m = Is<MatchExpr>(n)) {
            Walk(m->scrutinee);
            Arms(m->arms);
            return;
        }
        if (auto id = Is<Ident>(n)) n->expansionbinding = Find(id->name).id;
        if (auto d = Is<Dot>(n)) {
            if (d->enumtype) { Type(d->enumtype); return; }
            auto b = Find(d->name);
            if (b.accessor) n->expansionbinding = b.id;
        }
        if (auto sl = Is<StructLit>(n)) { Type(sl->type); Inits(sl->inits); return; }
        if (auto vd = Is<VarDecl>(n)) Type(vd->type);
        if (auto c = Is<Call>(n)) for (auto t : c->tyargs) Type(t);
        if (auto c = Is<AsCast>(n)) Type(c->type);
        if (auto sd = Is<StructDecl>(n)) {
            for (auto &f : sd->st->fields) { Type(f.type); Walk(f.defaultval); }
        }
        if (auto ed = Is<EnumDecl>(n)) {
            for (auto &v : ed->en->variants)
                for (auto &f : v.fields) { Type(f.type); Walk(f.defaultval); }
        }
        if (auto ad = Is<AliasDecl>(n)) Type(ad->al->type);
        n->Children([&](Node *ch) { Walk(ch); });
    }
};

inline void BindExpansionNames(Ast &ast) {
    ExpansionBinder binder;
    for (auto n : ast.topdecls) binder.Walk(n);
}

} // namespace goose
