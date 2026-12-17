// Views of a Source's text still used while a Destination's text is cleared,
// both reached through one struct of references: the two are different
// arrays (§5.1, §9.2, #464). Each function is a case of its own, which main
// runs in order; "As other_type" names shrink_through_struct_other_type.
root struct Source { text: u8[>..] }
root struct Destination { text: u8[>..] }
struct View { src: Source&, dst: Destination& }

// in_body: As other_type, with transfer clearing the Destination's text
// itself while s views the Source's (§5.1, #464).
fn in_body_transfer(v: View&) -> u8 {
    let s = v.src.text[..];
    v.dst.text.clear();
    return s[0];
}

fn in_body() {
    var source = Source { text: [1] };
    var dest = Destination { text: [2] };
    var v = View { src: source, dst: dest };
    print(in_body_transfer(v), " ", dest.text.len);
}

// whole_assign: As in_body, with a whole assignment of the Destination's
// text, which starts by freeing its old contents (§4.4, §5.1, #464).
fn whole_assign_transfer(v: View&) -> u8 {
    let s = v.src.text[..];
    v.dst.text = [9, 9];
    return s[0];
}

fn whole_assign() {
    var source = Source { text: [1] };
    var dest = Destination { text: [2] };
    var v = View { src: source, dst: dest };
    print(whole_assign_transfer(v), " ", dest.text.len);
}

// callee_field: As in_body, with the clear in a callee taking v.dst (§5.1,
// #464).
fn callee_field_clear_dst(d: Destination&) {
    d.text.clear();
}

fn callee_field_transfer(v: View&) -> u8 {
    let s = v.src.text[..];
    callee_field_clear_dst(v.dst);
    return s[0];
}

fn callee_field() {
    var source = Source { text: [1] };
    var dest = Destination { text: [2] };
    var v = View { src: source, dst: dest };
    print(callee_field_transfer(v), " ", dest.text.len);
}

// callee_view: As in_body, with the clear in a callee taking v (§5.1, #464).
fn callee_view_clear_dst(v: View&) {
    v.dst.text.clear();
}

fn callee_view_transfer(v: View&) -> u8 {
    let s = v.src.text[..];
    callee_view_clear_dst(v);
    return s[0];
}

fn callee_view() {
    var source = Source { text: [1] };
    var dest = Destination { text: [2] };
    var v = View { src: source, dst: dest };
    print(callee_view_transfer(v), " ", dest.text.len);
}

// held_operand: first's first argument, a view of the Source's text, is
// evaluated before the second clears the Destination's text (§5.1, #464).
fn held_operand_first(s: const u8[:], n: i64) -> u8 {
    return s[0];
}

fn held_operand_clear_dst(d: Destination&) -> i64 {
    d.text.clear();
    return 0;
}

fn held_operand_transfer(v: View&) -> u8 {
    return held_operand_first(v.src.text[..], held_operand_clear_dst(v.dst));
}

fn held_operand() {
    var source = Source { text: [1] };
    var dest = Destination { text: [2] };
    var v = View { src: source, dst: dest };
    print(held_operand_transfer(v), " ", dest.text.len);
}

// merged_local: r is a view of the Source's text or of own, a local array.
// Neither is the Destination's text, which the clear frees (§5.1, §9.2, #464).
fn merged_local_transfer(v: View&) -> u8 {
    var own: u8[>..] = [5];
    let r = if v.src.text.len > 1 { v.src.text[..] } else { own[..] };
    v.dst.text.clear();
    return r[0];
}

fn merged_local() {
    var source = Source { text: [1] };
    var dest = Destination { text: [2] };
    var v = View { src: source, dst: dest };
    print(merged_local_transfer(v), " ", dest.text.len);
}

// merged_null: r refers to an element of the Source's text, or is null.
// Neither is in the Destination's text, which the clear frees (§3.9, §5.1, §9.2,
// #464).
fn merged_null_transfer(v: View&) -> u8 {
    let r: const u8&? = if v.src.text.len > 0 { v.src.text[0] } else { null };
    v.dst.text.clear();
    if r { return r; }
    return 0;
}

fn merged_null() {
    var source = Source { text: [1] };
    var dest = Destination { text: [2] };
    var v = View { src: source, dst: dest };
    print(merged_null_transfer(v), " ", dest.text.len);
}

// merged_other_fields: r is a view of the Source's left or of its right.
// Neither is the Destination's text, which the clear frees (§5.1, §9.2, #464).
root struct Sides { left: u8[>..], right: u8[>..] }
struct SidesView { src: Sides&, dst: Destination& }

fn merged_other_fields_transfer(v: SidesView&) -> u8 {
    let r = if v.src.left.len > 1 { v.src.left[..] } else { v.src.right[..] };
    v.dst.text.clear();
    return r[0];
}

fn merged_other_fields() {
    var source = Sides { left: [1], right: [3] };
    var dest = Destination { text: [2] };
    var v = SidesView { src: source, dst: dest };
    print(merged_other_fields_transfer(v), " ", dest.text.len);
}

// shared_helper: tail is called with a view of the Source's text and with one
// of the Destination's. a is judged by its own call's argument, so it views the
// Source's text, and the clear frees the Destination's (§5.1, §9.2, #464).
fn shared_helper_tail(s: const u8[:]) -> const u8[:] {
    return s[1..];
}

fn shared_helper_transfer(v: View&) -> u8 {
    let a = shared_helper_tail(v.src.text[..]);
    let b = shared_helper_tail(v.dst.text[..]);
    print(b.len);
    v.dst.text.clear();
    return a[0];
}

fn shared_helper() {
    var source = Source { text: [1, 2] };
    var dest = Destination { text: [3, 4] };
    var v = View { src: source, dst: dest };
    print(shared_helper_transfer(v), " ", dest.text.len);
}

// shared_clear: clear_it is called with the Destination's text and later with
// the Source's. Each call's shrink is judged by its own argument, so the first
// frees the Destination's text while s views the Source's, and the second comes
// after s's last use (§5.1, §9.2, #464).
fn shared_clear_clear_it(arr: u8[>..]&) {
    arr.clear();
}

fn shared_clear_transfer(v: View&) -> u8 {
    let s = v.src.text[..];
    shared_clear_clear_it(v.dst.text);
    let r = s[0];
    shared_clear_clear_it(v.src.text);
    return r;
}

fn shared_clear() {
    var source = Source { text: [1] };
    var dest = Destination { text: [2] };
    var v = View { src: source, dst: dest };
    print(shared_clear_transfer(v), " ", dest.text.len, " ", source.text.len);
}

// nested: As other_type, through a struct holding a reference to the struct
// of references (§5.1, #464).
struct Outer { v: View& }

fn nested_clear_len(dst: Destination&, s: const u8[:]) -> i64 {
    dst.text.clear();
    return s.len;
}

fn nested_transfer(o: Outer&) -> i64 {
    return nested_clear_len(o.v.dst, o.v.src.text[..]);
}

fn nested() {
    var source = Source { text: [1] };
    var dest = Destination { text: [2] };
    var v = View { src: source, dst: dest };
    var o = Outer { v: v };
    print(nested_transfer(o), " ", dest.text.len);
}

// element_ref: As other_type, with a reference to an element of the Source's
// text (§5.1, §9.2, #464).
fn element_ref_clear_get(dst: Destination&, r: u8&) -> u8 {
    dst.text.clear();
    return r;
}

fn element_ref_transfer(v: View&) -> u8 {
    return element_ref_clear_get(v.dst, v.src.text[0]);
}

fn element_ref() {
    var source = Source { text: [1] };
    var dest = Destination { text: [2] };
    var v = View { src: source, dst: dest };
    print(element_ref_transfer(v), " ", dest.text.len);
}

// field_result: As other_type, with the view of the Source's text returned by
// a function: every return of src_text lies in that field (§5.1, §9.2, #464).
fn field_result_clear_len(dst: Destination&, s: const u8[:]) -> i64 {
    dst.text.clear();
    return s.len;
}

fn field_result_src_text(v: View&) -> const u8[:] {
    return v.src.text[..];
}

fn field_result_transfer(v: View&) -> i64 {
    return field_result_clear_len(v.dst, field_result_src_text(v));
}

fn field_result() {
    var source = Source { text: [1] };
    var dest = Destination { text: [2] };
    var v = View { src: source, dst: dest };
    print(field_result_transfer(v), " ", dest.text.len);
}

// by_value: As other_type, with the struct of references passed by value
// (§5.1, #464).
fn by_value_clear_len(dst: Destination&, s: const u8[:]) -> i64 {
    dst.text.clear();
    return s.len;
}

fn by_value_transfer(v: View) -> i64 {
    return by_value_clear_len(v.dst, v.src.text[..]);
}

fn by_value() {
    var source = Source { text: [1] };
    var dest = Destination { text: [2] };
    print(by_value_transfer(View { src: source, dst: dest }), " ", dest.text.len);
}

// merged_field: As other_type, with the view chosen between two Sources'
// texts: each branch lies in a Source's text (§5.1, §9.2, #464).
struct TwoView { a: Source&, b: Source&, dst: Destination& }

fn merged_field_clear_len(dst: Destination&, s: const u8[:]) -> i64 {
    dst.text.clear();
    return s.len;
}

fn merged_field_transfer(v: TwoView&) -> i64 {
    return merged_field_clear_len(v.dst, if v.a.text.len > 0 { v.a.text[..] } else { v.b.text[..] });
}

fn merged_field() {
    var a = Source { text: [1] };
    var b = Source { text: [2, 3] };
    var dest = Destination { text: [4] };
    var v = TwoView { a: a, b: b, dst: dest };
    print(merged_field_transfer(v), " ", dest.text.len);
}

// output_buffer: As in_body, with an output buffer as well. out may refer to
// the array the clear frees, but whichever array that is, it lies in a
// Destination's text, and s views a Source's (§5.1, §9.2, #464).
fn output_buffer_transfer(v: View&, out: u8[>..]&) -> i64 {
    let s = v.src.text[..];
    v.dst.text.clear();
    out.append(s);
    return s.len;
}

fn output_buffer() {
    var source = Source { text: [1, 2] };
    var dest = Destination { text: [3] };
    var out: u8[>..] = [];
    var v = View { src: source, dst: dest };
    print(output_buffer_transfer(v, out), " ", out.len, " ", dest.text.len);
}

fn main() {
    in_body();
    whole_assign();
    callee_field();
    callee_view();
    held_operand();
    merged_local();
    merged_null();
    merged_other_fields();
    shared_helper();
    shared_clear();
    nested();
    element_ref();
    field_result();
    by_value();
    merged_field();
    output_buffer();
}
