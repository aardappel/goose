// lsp: fixture for test/lsp_protocol.py: const/let initializer hover values
// (docs/design/language_server.md §6). Lines and columns are 1-based.
fn inline_candidate(x: i64) -> i64 { x * 2 + 1 }
struct Pt { x: i64 }
enum Kind { A }

const HEX = 0xFF;
const CH = 'a';
const MILLION = 1_000_000;
const NEG = -5;
const I64_MIN = -9223372036854775808;
const U64_MAX = 18446744073709551615;
const U8_NOT:  u8  = ~4;
const U64_NOT: u64 = ~4;
const SHL = 1 << 8;
const HEX_ALIAS = HEX;
const A1: i8 = -128;
const A2 = -A1;

const F64 = 1.50;
const F64_HEX = 0x1.8p3;
const F64_PREC = 9007199254740993.0;
const F_FROM_HEX: f64 = 0xFF;
const NEG_ZERO = -0.0;
const INF = 1.0 / 0.0;
const NINF = -1.0 / 0.0;
const NAN_VAL = (0.0 / 0.0) / 0.0;
const F32_P1: f32 = 0.1;
const F32_WIDEN: f64 = F32_P1;
const Q7: f64 = F32_P1 * 3.0;
const F32_OVF: f32 = 1e300;
const F32_UND: f32 = 1e-50;
const F32_PI: f32 = 3.14159265358979323846;
const BIG_I: i64 = 18014401730707455;
const BIG_F32: f32 = BIG_I;
const BIG_F32_LIT: f32 = 18014401730707455;
const BIG_NOT: f32 = ~18014401730707454;
const U64_F32: f32 = 9223372586610720769;

const B = true;
const B_NOT = !B;
const STR_DONT = "don't";
const STR_ALIAS = STR_DONT;
const STR_PNG = "\x89PNG\r\n\x1a\n";
const STR_64 = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
const STR_LONG = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
const UNI_EXACT2 = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaébbb";
const UNI_MID3 = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa€bbb";
const UNI_EXACT4 = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa🦆bbb";
const UNI_MID4 = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa🦆bbb";

const INL = inline_candidate(3);
const P = Pt { x: 1 };
const K = Kind.A;

let LET_PI = 3.141592653589793;
let M_INT = 4;
let UNMUT_G = 12;
const C_UNMUT = UNMUT_G + 3;
fn bump_i(r: i64&) { r = 99; }
fn bump_f(r: f64&) { r = 9.5; }
fn bump_b(r: bool&) { r = false; }

fn early_mut_check() {
    const C_EARLY = M_INT;
    print(C_EARLY);
}

fn gen_const<T>(x: T) {
    const GK = 7;
    print(GK);
    print(x);
}

fn locals_and_mut(x: i64) {
    var rv: i64[>..] = [];
    rv.push(x);
    let rt_let = 42;
    var mut_var = 42;
    mut_var = 43;
    const L_RT = x + 1;
    const L_RT_LEN = rv.len;
    const LX, LY = 1, "s";
    const L1 = 10;
    const L2 = L1 + 1;
    const for <V> in [1, 2] {
        const CFV = V * 10;
        const CF_SAME = 42;
        print(CFV);
        print(CF_SAME);
    }
    const for <CS> in ["alpha", "beta"] {
        const CF = CS;
        print(CF);
    }
    bump_i(M_INT);
    const C_M_ADD = M_INT + 1;
    const C_M_FLT: f64 = M_INT;
    let mf_a = 1.5;
    bump_f(mf_a);
    let mf_b = mf_a;
    const C_MF_CHAIN = mf_b;
    let mb = true;
    bump_b(mb);
    const C_M_BOOL = !mb;
    print(LET_PI);
    print(rt_let);
    print(mut_var);
    print(HEX);
    print(HEX_ALIAS);
    print(A1);
    print(A2);
    print(F32_P1);
    print(Q7);
    print(STR_DONT);
    print(INL);
    print(L1);
    print(L2);
    print(C_M_ADD);
    print(C_MF_CHAIN);
    print(C_M_BOOL);
    print(L_RT);
    print(L_RT_LEN);
    print(LX);
    print(LY);
    print(CH);
    print(MILLION);
    print(NEG);
    print(I64_MIN);
    print(U64_MAX);
    print(U8_NOT);
    print(U64_NOT);
    print(SHL);
    print(F64);
    print(F64_HEX);
    print(F64_PREC);
    print(F_FROM_HEX);
    print(NEG_ZERO);
    print(INF);
    print(NINF);
    print(NAN_VAL);
    print(F32_WIDEN);
    print(F32_OVF);
    print(F32_UND);
    print(F32_PI);
    print(BIG_F32);
    print(BIG_F32_LIT);
    print(BIG_NOT);
    print(U64_F32);
    print(B);
    print(B_NOT);
    print(STR_ALIAS);
    print(STR_PNG);
    print(STR_64);
    print(STR_LONG);
    print(UNI_EXACT2);
    print(UNI_MID3);
    print(UNI_EXACT4);
    print(UNI_MID4);
    print(P);
    print(K);
    print(C_UNMUT);
    print(C_M_FLT);
}

const STR_ESC = "a\tb\\c\"d\0e";
const ARR_C: const u8[2] = "hi";

fn gen_diff<T>(x: T) {
    const GD: T = 1;
    print(GD);
    print(x);
}

fn byte_array_mut() {
    let arr: u8[2] = "hi";
    arr[0] = 'x';
    const S_FROM_ARR: const u8[:] = arr;
    let grow: u8[>..] = "hi";
    grow.push('!');
    print(arr);
    print(S_FROM_ARR);
    print(grow);
    print(STR_ESC);
    print(ARR_C);
}

fn main() {
    early_mut_check();
    gen_const(1);
    gen_const("hi");
    gen_diff(1);
    gen_diff(1.0);
    byte_array_mut();
    locals_and_mut(1);
}

// lsp: hover 7:7 "const HEX: const i64 = 0xFF // 255\n```"
// lsp: hover 8:7 "const CH: const i64 = 'a' // 97\n```"
// lsp: hover 9:7 "const MILLION: const i64 = 1_000_000\n```"
// lsp: hover 10:7 "const NEG: const i64 = -5\n```"
// lsp: hover 11:7 "const I64_MIN: const i64 = -9223372036854775808\n```"
// lsp: hover 12:7 "const U64_MAX: const u64 = 18446744073709551615\n```"
// lsp: hover 13:7 "const U8_NOT: const u8 = 251\n```"
// lsp: hover 14:7 "const U64_NOT: const u64 = 18446744073709551611\n```"
// lsp: hover 15:7 "const SHL: const i64 = 256\n```"
// lsp: hover 16:7 "const HEX_ALIAS: const i64 = 255\n```"
// lsp: hover 17:7 "const A1: const i8 = -128\n```"
// lsp: hover 18:7 "const A2: const i8\n```"
// lsp: hover 20:7 "const F64: const f64 = 1.5\n```"
// lsp: hover 21:7 "const F64_HEX: const f64 = 12.0\n```"
// lsp: hover 22:7 "const F64_PREC: const f64 = 9007199254740992.0\n```"
// lsp: hover 23:7 "const F_FROM_HEX: const f64 = 255.0\n```"
// lsp: hover 24:7 "const NEG_ZERO: const f64 = -0.0\n```"
// lsp: hover 25:7 "const INF: const f64 = inf\n```"
// lsp: hover 26:7 "const NINF: const f64 = -inf\n```"
// lsp: hover 27:7 "const NAN_VAL: const f64 = nan\n```"
// lsp: hover 28:7 "const F32_P1: const f32 = 0.1\n```"
// lsp: hover 29:7 "const F32_WIDEN: const f64\n```"
// lsp: hover 30:7 "const Q7: const f64\n```"
// lsp: hover 31:7 "const F32_OVF: const f32 = inf\n```"
// lsp: hover 32:7 "const F32_UND: const f32 = 0.0\n```"
// lsp: hover 33:7 "const F32_PI: const f32 = 3.1415927\n```"
// lsp: hover 35:7 "const BIG_F32: const f32\n```"
// lsp: hover 36:7 "const BIG_F32_LIT: const f32 = 1.80144e+16\n```"
// lsp: hover 37:7 "const BIG_NOT: const f32 = -1.80144e+16\n```"
// lsp: hover 38:7 "const U64_F32: const f32 = 9.223373e+18\n```"
// lsp: hover 40:7 "const B: const bool = true\n```"
// lsp: hover 41:7 "const B_NOT: const bool = false\n```"
// lsp: hover 42:7 "const STR_DONT: const u8[:] = \"don't\"\n```"
// lsp: hover 43:7 "const STR_ALIAS: const u8[:] = \"don't\"\n```"
// lsp: hover 44:7 "const STR_PNG: const u8[:] = \"\\x89PNG\\r\\n\\x1a\\n\"\n```"
// lsp: hover 45:7 "const STR_64: const u8[:] = \"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\"\n```"
// lsp: hover 46:7 "const STR_LONG: const u8[:] = \"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa...\"\n```"
// lsp: hover 47:7 "const UNI_EXACT2: const u8[:] = \"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaé...\"\n```"
// lsp: hover 48:7 "const UNI_MID3: const u8[:] = \"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa...\"\n```"
// lsp: hover 49:7 "const UNI_EXACT4: const u8[:] = \"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa🦆...\"\n```"
// lsp: hover 50:7 "const UNI_MID4: const u8[:] = \"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa...\"\n```"
// lsp: hover 52:7 "const INL: const i64\n```"
// lsp: hover 53:7 "const P: const Pt\n```"
// lsp: hover 54:7 "const K: const Kind\n```"
// lsp: hover 56:5 "let LET_PI: f64 = 3.141592653589793\n```"
// lsp: hover 57:5 "let M_INT: i64\n```"
// lsp: hover 58:5 "let UNMUT_G: i64 = 12\n```"
// lsp: hover 59:7 "const C_UNMUT: const i64 = 15\n```"
// lsp: hover 65:11 "const C_EARLY: const i64\n```"
// lsp: hover 70:11 "const GK: const i64 = 7\n```"
// lsp: hover 71:11 "const GK: const i64 = 7\n```"
// lsp: hover 78:9 "let rt_let: i64 = 42\n```"
// lsp: hover 79:9 "var mut_var: i64\n```"
// lsp: hover 81:11 "const L_RT: const i64\n```"
// lsp: hover 82:11 "const L_RT_LEN: const i64\n```"
// lsp: hover 83:11 "const LX: const i64 = 1\n```"
// lsp: hover 83:15 "const LY: const u8[:] = \"s\"\n```"
// lsp: hover 84:11 "const L1: const i64 = 10\n```"
// lsp: hover 85:11 "const L2: const i64\n```"
// lsp: hover 87:15 "const CFV: const i64\n```"
// lsp: hover 88:15 "const CF_SAME: const i64 = 42\n```"
// lsp: hover 89:15 "const CFV: const i64\n```"
// lsp: hover 90:15 "const CF_SAME: const i64 = 42\n```"
// lsp: hover 93:15 "const CF: const u8[:]\n```"
// lsp: hover 94:15 "const CF: const u8[:]\n```"
// lsp: hover 97:11 "const C_M_ADD: const i64\n```"
// lsp: hover 98:11 "const C_M_FLT: const f64\n```"
// lsp: hover 102:11 "const C_MF_CHAIN: const f64\n```"
// lsp: hover 105:11 "const C_M_BOOL: const bool\n```"
// lsp: hover 106:11 "let LET_PI: f64 = 3.141592653589793\n```"
// lsp: hover 109:11 "const HEX: const i64 = 0xFF // 255\n```"
// lsp: hover 110:11 "const HEX_ALIAS: const i64 = 255\n```"
// lsp: hover 111:11 "const A1: const i8 = -128\n```"
// lsp: hover 112:11 "const A2: const i8\n```"
// lsp: hover 113:11 "const F32_P1: const f32 = 0.1\n```"
// lsp: hover 114:11 "const Q7: const f64\n```"
// lsp: hover 115:11 "const STR_DONT: const u8[:] = \"don't\"\n```"
// lsp: hover 116:11 "const INL: const i64\n```"
// lsp: hover 117:11 "const L1: const i64 = 10\n```"
// lsp: hover 118:11 "const L2: const i64\n```"
// lsp: hover 119:11 "const C_M_ADD: const i64\n```"
// lsp: hover 120:11 "const C_MF_CHAIN: const f64\n```"
// lsp: hover 121:11 "const C_M_BOOL: const bool\n```"
// lsp: hover 124:11 "const LX: const i64 = 1\n```"
// lsp: hover 125:11 "const LY: const u8[:] = \"s\"\n```"
// lsp: hover 166:7 "const STR_ESC: const u8[:] = \"a\\tb\\\\c\\\"d\\0e\"\n```"
// lsp: hover 167:7 "const ARR_C: const u8[2] = \"hi\"\n```"
// lsp: hover 170:11 "const GD: const i64\n```"
// lsp: hover 171:11 "const GD: const i64\n```"
// lsp: hover 176:9 "let arr: u8[2]\n```"
// lsp: hover 178:11 "const S_FROM_ARR: const u8[:]\n```"
// lsp: hover 179:9 "let grow: u8[>..]\n```"
