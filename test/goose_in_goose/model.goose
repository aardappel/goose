// Clean-room compiler model. No compiler sources in src/ are used.
// All long-lived storage is append-only. Indices keep nodes freely mutable
// and let one node occur in several lists.
struct Source {
    path: const u8[:],
    text: const u8[:],
    first: TokenEnd = 0 as TokenEnd,
    limit: TokenEnd = 0 as TokenEnd,
    visited: bool = false,
}

struct Import { from: SourceId, to: SourceId }

struct Token {
    kind: i64,
    text: const u8[:],
    file: SourceId,
    offset: i64,
    line: i64,
    column: i64,
    integer: u64 = 0,
}

// Tags are named constants so debugging a node never requires a payload
// reference into a mutable fixed-mode ADT.
const N_NAME = 1;
const N_INT = 2;
const N_FLOAT = 3;
const N_STRING = 4;
const N_BOOL = 5;
const N_NULL = 6;
const N_UNARY = 7;
const N_BINARY = 8;
const N_CALL = 9;
const N_MEMBER = 10;
const N_INDEX = 11;
const N_SLICE = 12;
const N_CAST = 13;
const N_ARRAY = 14;
const N_FILL = 15;
const N_LIMITED = 16;
const N_CONSTRUCT = 17;
const N_INIT = 18;
const N_BLOCK = 19;
const N_IF = 20;
const N_WHILE = 21;
const N_FOR = 22;
const N_LOOP = 23;
const N_EARLY = 24;
const N_RETURN = 25;
const N_BREAK = 26;
const N_CONTINUE = 27;
const N_MATCH = 29;
const N_ARM = 30;
const N_BIND = 31;
const N_ASSIGN = 32;
const N_FUNCTION = 33;
const N_PARAM = 34;
const N_STRUCT = 35;
const N_ENUM = 36;
const N_VARIANT = 37;
const N_FIELD = 38;
const N_ALIAS = 39;
const N_IMPORT = 40;
const N_TYPE = 41;
const N_TYPE_ARRAY = 42;
const N_TYPE_REF = 43;
const N_TYPE_SLICE = 44;
const N_TYPE_OPTIONAL = 45;
const N_TYPE_MODE = 46;
const N_TYPE_MEMBER = 47;
const N_GENERIC = 48;
const N_FUNVAL = 49;
const N_EXPR_STMT = 50;
const N_RANGE = 51;
const N_PAD = 52;
const N_SELF = 53;
const N_TYPE_INDEX = 54;

// Flags of a struct declaration's node; 1 is a name written with `::`.
const NODE_ROOT = 2;

struct Node {
    tag: i64,
    token: TokenId,
    a: MaybeNode = MaybeNode {},
    b: MaybeNode = MaybeNode {},
    c: MaybeNode = MaybeNode {},
    first: MaybeEdge = MaybeEdge {},
    last: MaybeEdge = MaybeEdge {},
    flags: i64 = 0,
    ns: MaybeToken = MaybeToken {},
    foreign_name: MaybeToken = MaybeToken {},
    ty: MaybeType = MaybeType {},
    target: MaybeType = MaybeType {},
    symbol: MaybeSymbol = MaybeSymbol {},
    field: MaybeField = MaybeField {},
    callee: MaybeSpec = MaybeSpec {},
    builtin: i64 = 0,
    root: MaybeSymbol = MaybeSymbol {},
    place: MaybeSymbol = MaybeSymbol {},
    readonly: bool = false,
    growshrink: bool = false,
    inexact: bool = false,
    known: bool = false,
    bits: u64 = 0,
    held: MaybeSymbol = MaybeSymbol {},
    fields: MaybeEdge = MaybeEdge {},
    standalone: bool = false,
}
// A cell of a list of nodes, and one of a list of type arguments. A field
// or a shrink is in one list only, and holds its own link.
struct Edge { value: NodeId, next: MaybeEdge = MaybeEdge {} }
struct TypeEdge { value: TypeId, next: MaybeTypeEdge = MaybeTypeEdge {} }


fn node(tag: i64, token: TokenId) -> NodeId {
    let id = ctx.nodes.len;
    ctx.nodes.push(Node { tag: tag, token: token, ns: now.current_namespace });
    return id as NodeId;
}
fn child(parent: NodeId, value: NodeId) {
    ctx.edges.push(Edge { value: value });
    let added = MaybeEdge { ctx.edges.len as EdgeEnd };
    let last = ctx.nodes[parent].last.past;
    if last > 0 { ctx.edges[last - 1].next = added; }
    else { ctx.nodes[parent].first = added; }
    ctx.nodes[parent].last = added;
}
fn own_text(s: const u8[:]) -> const u8[:] {
    let begin = ctx.text_storage.len;
    ctx.text_storage.append(s);
    return ctx.text_storage[begin..];
}
fn diagnostic(file: SourceId, line: i64, column: i64, message: const u8[:]) {
    write_stderr(str(ctx.sources[file].path, ":", line, ":", column, ": error: ", message, "\n"));
    exit(1);
}
fn error_at(t: TokenId, message: const u8[:]) {
    diagnostic(ctx.tokens[t].file, ctx.tokens[t].line, ctx.tokens[t].column, message);
}
