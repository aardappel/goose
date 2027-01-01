// runtime-debug: parse_flt is pure and stackless, so it can run inside par for
// including inputs that hit big-integer round_exact and 768-digit sticky truncation.
import std;

fn main() {
    let inputs: const u8[:][8] = [
        "0.0",
        "-0.0",
        "123.456",
        "1.7976931348623157e308",
        "2.2250738585072011e-308",
        "2.4703282292062328e-324",
        "9007199254740993.00000000000000000001",
        "not-a-float",
    ];
    let expected: f64[8] = [
        0.0,
        -0.0,
        123.456,
        1.7976931348623157e308,
        2.2250738585072011e-308,
        5e-324,
        9007199254740994.0,
        0.0,
    ];
    let expect_ok: bool[8] = [true, true, true, true, true, true, true, false];

    var vals: f64[256]  = [0.0; 256];
    var oks:  bool[256] = [false; 256];

    par for i in 256 {
        let s = inputs[i % 8];
        let v, ok = parse_flt(s);
        vals[i] = v;
        oks[i] = ok;
    }

    for i in 256 {
        let k = i % 8;
        assert(oks[i] == expect_ok[k]);
        assert(vals[i] == expected[k]);
        if expected[k] == 0.0 && expect_ok[k] {
            assert((1.0 / vals[i] < 0.0) == (1.0 / expected[k] < 0.0));
        }
    }

    // Verify >768-digit sticky truncation in round_exact still breaks halfway ties upward.
    var long_tie: u8[>..] = [];
    long_tie.append("9007199254740993.");
    for _ in 800 { long_tie.push('0'); }
    long_tie.push('1');

    var tie_vals: f64[16]  = [0.0; 16];
    var tie_oks:  bool[16] = [false; 16];
    let tie_slice: const u8[:] = long_tie;
    par for i in 16 {
        let v, ok = parse_flt(tie_slice);
        tie_vals[i] = v;
        tie_oks[i] = ok;
    }
    for i in 16 {
        assert(tie_oks[i] && tie_vals[i] == 9007199254740994.0);
    }

    // Worst-case limb count: subnormal halfway tie with >768 significant digits.
    var sub_tie: u8[>..] = [];
    sub_tie.append("2.4703282292062327208828439643411068618252990130716238221279284125033775363510437593264991818081799618989828234772285886546332835517796989819938739800539093906315035659515570226392290858392449105184435931802849936536152500319370457678249219365623669863658480757001585769269903706311928279558551332927834338409351978015531246597263579574622766465272827220056374006485499977096599470454020828166226237857393450736339007967761930577506740176324673600968951340535537458516661134223766678604162159680461914467291840300530057530849048765391711386591646239524912623653881879636239373280423891018672348497668235089863388587925628302755995657524455507255189313690836254779186948667994968324049705821028513185451396213837722826145437693412532098591327667236328125");
    for _ in 50 { sub_tie.push('0'); }
    sub_tie.push('1');
    sub_tie.append("e-324");

    var sub_vals: f64[16]  = [0.0; 16];
    var sub_oks:  bool[16] = [false; 16];
    let sub_slice: const u8[:] = sub_tie;
    par for i in 16 {
        let v, ok = parse_flt(sub_slice);
        sub_vals[i] = v;
        sub_oks[i] = ok;
    }
    for i in 16 {
        assert(sub_oks[i] && sub_vals[i] == 5e-324);
    }

    print("parse_flt par for ok");
}
