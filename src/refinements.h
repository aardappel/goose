// Compile-time-only refinement helpers — compile-time-only helpers.
//
// This header holds the constant evaluator and validator for scalar
// refinement types (`type Month = u8 where self >= 1 && self <= 12;`). The
// predicate language is deliberately small: literals, `self`, unary + - ! ~,
// arithmetic, shifts, bitwise operators, comparisons and &&/||. Anything
// outside it is a compile-time error at the alias. Non-constant values are
// accepted (the refinement is a compile-time contract on constants, not a
// runtime check), so the evaluator returning false for a value simply means
// the predicate could not be decided for it.
#pragma once

namespace goose {

struct RVal {
    enum Kind { RK_INT, RK_FLT, RK_BOOL } kind = RK_INT;
    int64_t i = 0;
    double f = 0;
    bool b = false;
    bool uns = false;
};

inline string RValText(const RVal &v) {
    if (v.kind == RVal::RK_BOOL) return v.b ? "true" : "false";
    if (v.kind == RVal::RK_FLT) return cat(v.f);
    if (v.uns) return cat((uint64_t)v.i);
    return cat(v.i);
}

// Whether n is a predicate the refinement evaluator understands.
// `why` receives a short reason when it is not.
inline bool ValidateRefinement(const Node *n, string &why) {
    if (!n) {
        why = "missing predicate";
        return false;
    }
    if (Is<IntLit>(n) || Is<FltLit>(n) || Is<BoolLit>(n) || Is<SelfRef>(n)) return true;
    if (auto u = Is<Unary>(n)) {
        switch (u->op) {
            case T_PLUS: case T_MINUS: case T_NOT: case T_BITNOT:
                return ValidateRefinement(u->child, why);
            default:
                why = "unsupported unary operator in refinement predicate";
                return false;
        }
    }
    if (auto b = Is<Binary>(n)) {
        switch (b->op) {
            case T_PLUS: case T_MINUS: case T_MUL: case T_DIV: case T_MOD:
            case T_SHL: case T_SHR: case T_BITAND: case T_BITOR: case T_XOR:
            case T_EQ: case T_NEQ: case T_LT: case T_LTEQ: case T_GT: case T_GTEQ:
            case T_ANDAND: case T_OROR:
                return ValidateRefinement(b->left, why) &&
                       ValidateRefinement(b->right, why);
            default:
                why = "unsupported binary operator in refinement predicate";
                return false;
        }
    }
    why = "refinement predicates support only `self`, literals, and arithmetic, "
          "bitwise, comparison, and logical operators";
    return false;
}

// Evaluates a refinement predicate with `self` bound to self. False means the
// expression could not be folded (not that the predicate failed).
inline bool EvalRefinement(const Node *n, const RVal &self, RVal &out) {
    if (!n) return false;
    if (auto il = Is<IntLit>(n)) {
        out = {};
        out.kind = RVal::RK_INT;
        out.i = il->val;
        out.uns = il->uns;
        return true;
    }
    if (auto fl = Is<FltLit>(n)) {
        out = {};
        out.kind = RVal::RK_FLT;
        out.f = fl->val;
        return true;
    }
    if (auto bl = Is<BoolLit>(n)) {
        out = {};
        out.kind = RVal::RK_BOOL;
        out.b = bl->val;
        return true;
    }
    if (Is<SelfRef>(n)) {
        out = self;
        return true;
    }
    if (auto u = Is<Unary>(n)) {
        RVal c;
        if (!EvalRefinement(u->child, self, c)) return false;
        out = c;
        if (u->op == T_PLUS) {
            if (c.kind == RVal::RK_INT || c.kind == RVal::RK_FLT) return true;
            return false;
        }
        if (u->op == T_MINUS) {
            if (c.kind == RVal::RK_INT) {
                out.i = (int64_t)(0 - (uint64_t)c.i);
                return true;
            }
            if (c.kind == RVal::RK_FLT) {
                out.f = -c.f;
                return true;
            }
            return false;
        }
        if (u->op == T_NOT) {
            if (c.kind != RVal::RK_BOOL) return false;
            out.b = !c.b;
            return true;
        }
        if (u->op == T_BITNOT) {
            if (c.kind != RVal::RK_INT) return false;
            out.i = ~c.i;
            return true;
        }
        return false;
    }
    if (auto b = Is<Binary>(n)) {
        RVal l, r;
        // Short-circuit logical operators keep the right side optional.
        if (b->op == T_ANDAND || b->op == T_OROR) {
            if (!EvalRefinement(b->left, self, l) || l.kind != RVal::RK_BOOL) return false;
            if (b->op == T_ANDAND && !l.b) {
                out = {};
                out.kind = RVal::RK_BOOL;
                out.b = false;
                return true;
            }
            if (b->op == T_OROR && l.b) {
                out = {};
                out.kind = RVal::RK_BOOL;
                out.b = true;
                return true;
            }
            if (!EvalRefinement(b->right, self, r) || r.kind != RVal::RK_BOOL) return false;
            out = {};
            out.kind = RVal::RK_BOOL;
            out.b = r.b;
            return true;
        }
        if (!EvalRefinement(b->left, self, l) ||
            !EvalRefinement(b->right, self, r))
            return false;
        if (l.kind == RVal::RK_INT && r.kind == RVal::RK_INT) {
            bool uns = l.uns || r.uns;
            uint64_t lu = (uint64_t)l.i, ru = (uint64_t)r.i;
            auto cmp = [&](uint64_t a, uint64_t b) {
                if (uns) return a < b;
                return (int64_t)a < (int64_t)b;
            };
            out = {};
            out.kind = RVal::RK_BOOL;
            switch (b->op) {
                case T_EQ:  out.b = lu == ru; return true;
                case T_NEQ: out.b = lu != ru; return true;
                case T_LT:  out.b = cmp(lu, ru); return true;
                case T_LTEQ:out.b = uns ? lu <= ru : (int64_t)lu <= (int64_t)ru; return true;
                case T_GT:  out.b = cmp(ru, lu); return true;
                case T_GTEQ:out.b = uns ? lu >= ru : (int64_t)lu >= (int64_t)ru; return true;
                default: break;
            }
            out.kind = RVal::RK_INT;
            out.uns = uns;
            switch (b->op) {
                case T_PLUS:  out.i = (int64_t)(lu + ru); return true;
                case T_MINUS: out.i = (int64_t)(lu - ru); return true;
                case T_MUL:   out.i = (int64_t)(lu * ru); return true;
                case T_DIV:
                    if (!ru) return false;
                    out.i = uns ? (int64_t)(lu / ru) : l.i / r.i;
                    return true;
                case T_MOD:
                    if (!ru) return false;
                    out.i = uns ? (int64_t)(lu % ru) : l.i % r.i;
                    return true;
                case T_SHL:
                    out.i = (int64_t)(lu << (ru & 63));
                    return true;
                case T_SHR:
                    out.i = uns ? (int64_t)(lu >> (ru & 63)) : (l.i >> (ru & 63));
                    return true;
                case T_BITAND: out.i = (int64_t)(lu & ru); return true;
                case T_BITOR:  out.i = (int64_t)(lu | ru); return true;
                case T_XOR:    out.i = (int64_t)(lu ^ ru); return true;
                default: return false;
            }
        }
        if ((l.kind == RVal::RK_FLT || l.kind == RVal::RK_INT) &&
            (r.kind == RVal::RK_FLT || r.kind == RVal::RK_INT)) {
            double lf = l.kind == RVal::RK_FLT ? l.f : (double)l.i;
            double rf = r.kind == RVal::RK_FLT ? r.f : (double)r.i;
            out = {};
            out.kind = RVal::RK_FLT;
            switch (b->op) {
                case T_EQ:   out.kind = RVal::RK_BOOL; out.b = lf == rf; return true;
                case T_NEQ:  out.kind = RVal::RK_BOOL; out.b = lf != rf; return true;
                case T_LT:   out.kind = RVal::RK_BOOL; out.b = lf <  rf; return true;
                case T_LTEQ: out.kind = RVal::RK_BOOL; out.b = lf <= rf; return true;
                case T_GT:   out.kind = RVal::RK_BOOL; out.b = lf >  rf; return true;
                case T_GTEQ: out.kind = RVal::RK_BOOL; out.b = lf >= rf; return true;
                case T_PLUS: out.f = lf + rf; return true;
                case T_MINUS:out.f = lf - rf; return true;
                case T_MUL:  out.f = lf * rf; return true;
                case T_DIV:
                    if (rf == 0) return false;
                    out.f = lf / rf;
                    return true;
                default: return false;
            }
        }
        if (l.kind == RVal::RK_BOOL && r.kind == RVal::RK_BOOL) {
            out = {};
            out.kind = RVal::RK_BOOL;
            if (b->op == T_EQ)  { out.b = l.b == r.b; return true; }
            if (b->op == T_NEQ) { out.b = l.b != r.b; return true; }
            return false;
        }
        return false;
    }
    return false;
}

}  // namespace goose
