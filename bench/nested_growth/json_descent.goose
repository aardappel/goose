// What the recursive descent parsers read the text with: a cursor in it, and
// the tokens at the cursor.

import json;
import json_input;

var pos = 0;

fn next_byte() -> u8 {
    pos = json::skip_space(text, pos);
    if pos < text.len { return text[pos]; }
    return 0;
}

fn eat(c: u8) -> bool {
    if next_byte() != c { return false; }
    pos++;
    return true;
}

// Each reads what it names, and leaves the parse with false where the text
// has something else.
fn string() -> const u8[:] {
    guard next_byte() == '"' else { return false from parse; }
    let start = pos + 1;
    let end, escaped = json::scan_string(text, start);
    guard end >= 0 && !escaped else { return false from parse; }
    pos = end + 1;
    return text[start..end];
}

fn literal(w: const u8[:]) {
    guard pos + w.len <= text.len && text[pos..pos + w.len] == w else { return false from parse; }
    pos += w.len;
}

fn key() -> const u8[:] {
    let k = string();
    guard eat(':') else { return false from parse; }
    return k;
}

fn number() -> json::Number {
    let n = json::scan_number(text, pos);
    guard n.end > pos else { return false from parse; }
    pos = n.end;
    return n;
}
