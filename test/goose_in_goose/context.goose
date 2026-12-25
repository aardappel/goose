// A process runs one compilation. Its tables are the fields of one global
// owner, so that an id can have the index type of its table: it is checked
// where it is made, and not where it is used. No table an id names shrinks.
root struct Compiler {
    sources: Source[>..] = [],
    text_storage: u8[>..] = [],
    tokens: Token[>..] = [],
    nodes: Node[>..] = [],
    edges: Edge[>..] = [],
    declarations: NodeId[>..] = [],
    imports: Import[>..] = [],
    types: Type[>..] = [],
    type_edges: TypeEdge[>..] = [],
    fielddefs: Field[>..] = [],
    scopes: Scope[>..] = [],
    symbols: Symbol[>..] = [],
    function_instances: FunctionInstance[>..] = [],
    specializations: Specialization[>..] = [],
    checked_calls: CheckedCall[>..] = [],
    shrinks: Shrink[>..] = [],
    global_order: NodeId[>..] = [],
    c_output: u8[>..] = [],
    c_declarations: u8[>..] = [],
    c_final: u8[>..] = [],
    c_controls: Control[>..<] = [],
    c_arguments: (const u8[:])[>..<] = [],
}
var ctx = Compiler {};

type SourceId = u32 in ctx.sources;
type TokenId = u32 in ctx.tokens;
type NodeId = u32 in ctx.nodes;
type EdgeId = u32 in ctx.edges;
type TypeId = u32 in ctx.types;
type FieldId = u32 in ctx.fielddefs;
type ScopeId = u32 in ctx.scopes;
type SymbolId = u32 in ctx.symbols;
type SpecId = u32 in ctx.specializations;

// An id that may be absent. No value of an index type can say so, as each
// is an element's, and an element cannot hold an id of its own table before
// the table has one. `past` is one past the element, and 0 for none: where
// it is a local known to be above 0, `past - 1` indexes without a check.
// The struct keeps an id from converting to a `past`, which would take
// element n for element n - 1. An optional index type (`u32 in? ctx.nodes`)
// is this without the struct, but this compiler does not compile one.
type TokenEnd = u32 upto ctx.tokens;
type NodeEnd = u32 upto ctx.nodes;
type EdgeEnd = u32 upto ctx.edges;
type TypeEnd = u32 upto ctx.types;
type TypeEdgeEnd = u32 upto ctx.type_edges;
type FieldEnd = u32 upto ctx.fielddefs;
type ScopeEnd = u32 upto ctx.scopes;
type SymbolEnd = u32 upto ctx.symbols;
type SpecEnd = u32 upto ctx.specializations;
type ShrinkEnd = u32 upto ctx.shrinks;
struct MaybeToken { past: TokenEnd = 0 as TokenEnd }
struct MaybeNode { past: NodeEnd = 0 as NodeEnd }
struct MaybeEdge { past: EdgeEnd = 0 as EdgeEnd }
struct MaybeType { past: TypeEnd = 0 as TypeEnd }
struct MaybeTypeEdge { past: TypeEdgeEnd = 0 as TypeEdgeEnd }
struct MaybeField { past: FieldEnd = 0 as FieldEnd }
struct MaybeScope { past: ScopeEnd = 0 as ScopeEnd }
struct MaybeSymbol { past: SymbolEnd = 0 as SymbolEnd }
struct MaybeSpec { past: SpecEnd = 0 as SpecEnd }
struct MaybeShrink { past: ShrinkEnd = 0 as ShrinkEnd }

fn some_token(id: TokenId) -> MaybeToken { return MaybeToken { (id + 1) as TokenEnd }; }
fn some_node(id: NodeId) -> MaybeNode { return MaybeNode { (id + 1) as NodeEnd }; }
fn some_type(id: TypeId) -> MaybeType { return MaybeType { (id + 1) as TypeEnd }; }
fn some_scope(id: ScopeId) -> MaybeScope { return MaybeScope { (id + 1) as ScopeEnd }; }
fn some_symbol(id: SymbolId) -> MaybeSymbol { return MaybeSymbol { (id + 1) as SymbolEnd }; }
fn some_spec(id: SpecId) -> MaybeSpec { return MaybeSpec { (id + 1) as SpecEnd }; }

// The id that is known to be there, for the kind of node or the pass it is
// read in. These are checked: none is 0, and 0 - 1 is no index.
fn the_token(m: MaybeToken) -> TokenId { return (m.past - 1) as TokenId; }
fn the_node(m: MaybeNode) -> NodeId { return (m.past - 1) as NodeId; }
fn the_edge(m: MaybeEdge) -> EdgeId { return (m.past - 1) as EdgeId; }
fn the_type(m: MaybeType) -> TypeId { return (m.past - 1) as TypeId; }
fn the_field(m: MaybeField) -> FieldId { return (m.past - 1) as FieldId; }
fn the_scope(m: MaybeScope) -> ScopeId { return (m.past - 1) as ScopeId; }
fn the_symbol(m: MaybeSymbol) -> SymbolId { return (m.past - 1) as SymbolId; }
fn the_spec(m: MaybeSpec) -> SpecId { return (m.past - 1) as SpecId; }

struct CValue {
    code: const u8[:],
    ty: TypeId,
    address: const u8[:] = "",
    stack: const u8[:] = "",
    slot: i64 = -1,
}
struct Control { again: i64, done: i64 }
struct FunctionInstance { template: SymbolId, arguments: MaybeTypeEdge, symbol: SymbolId }

// Where the passes are. These are apart from the tables because an id's
// type is only of use once its table is there.
struct Progress {
    current_namespace: MaybeToken = MaybeToken {},
    cursor: u32 = 0,
    parse_limit: TokenEnd = 0 as TokenEnd,
    parse_depth: i64 = 0,
    effect_revision: i64 = 0,
    visit: i64 = 0,
    checking_function: MaybeSpec = MaybeSpec {},
    loop_depth: i64 = 0,
    c_temporary: i64 = 0,
    c_function: MaybeSpec = MaybeSpec {},
    c_result: i64 = 0,
    c_slots: i64 = 0,
    c_global_slots: i64 = 0,
    c_label: i64 = 0,
}
var now = Progress {};
