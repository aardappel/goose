// Goose compiler — the GLSL lexer the language server uses to color the
// source strings an embed_shader call writes in the program. It is only a
// lexer: keywords, types, builtins, identifiers, numbers, comments, strings,
// preprocessor lines and operators. It does not resolve declarations, parts
// or includes; those are the checker's business.
#pragma once

namespace goose {

enum ShaderTokenKind {
    SH_KEYWORD, SH_TYPE, SH_TYPE_BUILTIN, SH_FUNCTION, SH_FUNCTION_BUILTIN, SH_VARIABLE,
    SH_PROPERTY, SH_NUMBER, SH_COMMENT, SH_STRING, SH_PREPROC, SH_MACRO, SH_OPERATOR,
    SH_PUNCT, SH_IDENT
};

struct ShaderToken {
    size_t start = 0, end = 0;
    ShaderTokenKind kind = SH_IDENT;
};

template<size_t N>
inline bool ShaderWordIn(string_view word, const string_view (&words)[N]) {
    for (auto w : words)
        if (w == word) return true;
    return false;
}

inline bool ShaderKeyword(string_view word) {
    static const string_view words[] = {
        "attribute", "break", "buffer", "case", "centroid", "coherent", "const", "continue",
        "default", "defined", "discard", "do", "else", "false", "flat", "for", "highp", "if",
        "in", "inout", "invariant", "layout", "lowp", "mediump", "noperspective", "out",
        "patch", "precise", "precision", "readonly", "restrict", "return", "sample", "shared",
        "smooth", "struct", "subroutine", "switch", "true", "uniform", "varying", "volatile",
        "while", "writeonly"
    };
    return ShaderWordIn(word, words);
}

inline bool ShaderTypeIntroducer(string_view word) {
    static const string_view words[] = {
        "attribute", "buffer", "centroid", "coherent", "const", "flat", "in", "inout",
        "noperspective", "out", "patch", "readonly", "restrict", "sample", "shared", "smooth",
        "struct", "uniform", "varying", "volatile", "writeonly"
    };
    return ShaderWordIn(word, words);
}

inline bool ShaderBuiltinType(string_view word) {
    static const string_view words[] = {
        "void", "bool", "int", "uint", "float", "double",
        "vec2", "vec3", "vec4", "ivec2", "ivec3", "ivec4", "uvec2", "uvec3", "uvec4",
        "bvec2", "bvec3", "bvec4", "dvec2", "dvec3", "dvec4",
        "mat2", "mat3", "mat4", "mat2x2", "mat2x3", "mat2x4", "mat3x2", "mat3x3", "mat3x4",
        "mat4x2", "mat4x3", "mat4x4", "dmat2", "dmat3", "dmat4",
        "dmat2x2", "dmat2x3", "dmat2x4", "dmat3x2", "dmat3x3", "dmat3x4",
        "dmat4x2", "dmat4x3", "dmat4x4",
        "sampler1D", "sampler2D", "sampler3D", "samplerCube", "sampler1DShadow",
        "sampler2DShadow", "samplerCubeShadow", "sampler1DArray", "sampler2DArray",
        "sampler1DArrayShadow", "sampler2DArrayShadow", "sampler2DRect", "sampler2DRectShadow",
        "samplerBuffer", "sampler2DMS", "sampler2DMSArray",
        "isampler1D", "isampler2D", "isampler3D", "isamplerCube", "isampler1DArray",
        "isampler2DArray", "isampler2DRect", "isamplerBuffer", "isampler2DMS",
        "isampler2DMSArray",
        "usampler1D", "usampler2D", "usampler3D", "usamplerCube", "usampler1DArray",
        "usampler2DArray", "usampler2DRect", "usamplerBuffer", "usampler2DMS",
        "usampler2DMSArray",
        "image1D", "image2D", "image3D", "imageCube", "image1DArray", "image2DArray",
        "imageBuffer", "image2DRect", "image2DMS", "image2DMSArray",
        "iimage1D", "iimage2D", "iimage3D", "iimageCube", "iimage1DArray", "iimage2DArray",
        "iimageBuffer", "iimage2DRect", "iimage2DMS", "iimage2DMSArray",
        "uimage1D", "uimage2D", "uimage3D", "uimageCube", "uimage1DArray", "uimage2DArray",
        "uimageBuffer", "uimage2DRect", "uimage2DMS", "uimage2DMSArray",
        "atomic_uint"
    };
    return ShaderWordIn(word, words);
}

inline bool ShaderBuiltinFunction(string_view word) {
    static const string_view words[] = {
        "abs", "acos", "acosh", "all", "any", "asin", "asinh", "atan", "atanh", "atomicAdd",
        "atomicAnd", "atomicCompSwap", "atomicCounter", "atomicCounterAdd", "atomicCounterAnd",
        "atomicCounterCompSwap", "atomicCounterDecrement", "atomicCounterExchange",
        "atomicCounterIncrement", "atomicCounterMax", "atomicCounterMin", "atomicCounterOr",
        "atomicCounterXor", "atomicExchange", "atomicMax", "atomicMin", "atomicOr", "atomicXor",
        "barrier", "bitCount", "bitfieldExtract", "bitfieldInsert", "bitfieldReverse", "ceil",
        "clamp", "cos", "cosh", "cross", "dFdx", "dFdxCoarse", "dFdxFine", "dFdy", "dFdyCoarse",
        "dFdyFine", "degrees", "determinant", "distance", "dot", "equal", "exp", "exp2",
        "faceforward", "findLSB", "findMSB", "floatBitsToInt", "floatBitsToUint", "floor",
        "fma", "fract", "frexp", "fwidth", "fwidthCoarse", "fwidthFine",
        "greaterThan", "greaterThanEqual", "groupMemoryBarrier", "imageAtomicAdd",
        "imageAtomicAnd", "imageAtomicCompSwap", "imageAtomicExchange", "imageAtomicMax",
        "imageAtomicMin", "imageAtomicOr", "imageAtomicXor", "imageLoad", "imageSize",
        "imageStore", "imulExtended", "intBitsToFloat", "interpolateAtCentroid",
        "interpolateAtOffset", "interpolateAtSample", "inverse", "inversesqrt", "isinf", "isnan",
        "ldexp", "length", "lessThan", "lessThanEqual", "log", "log2", "matrixCompMult", "max",
        "memoryBarrier", "memoryBarrierAtomicCounter", "memoryBarrierBuffer",
        "memoryBarrierImage", "memoryBarrierShared", "min", "mix", "mod", "modf", "normalize",
        "not", "notEqual", "outerProduct", "packDouble2x32", "packHalf2x16", "packSnorm2x16",
        "packSnorm4x8", "packUnorm2x16", "packUnorm4x8", "pow", "radians", "reflect", "refract",
        "round", "roundEven", "sign", "sin", "sinh", "smoothstep", "sqrt", "step", "tan",
        "tanh", "texelFetch", "texelFetchOffset", "texture", "texture1D", "texture1DProj",
        "texture2D", "texture2DArray", "texture2DArrayLod", "texture2DArrayProj",
        "texture2DGrad", "texture2DLod", "texture2DProj", "texture2DProjLod", "texture3D",
        "texture3DLod", "texture3DProj", "texture3DProjLod", "textureCube", "textureCubeLod",
        "textureGather", "textureGatherOffset", "textureGrad", "textureGradOffset", "textureLod",
        "textureLodOffset", "textureOffset", "textureProj", "textureProjGrad",
        "textureProjGradOffset", "textureProjLod", "textureProjLodOffset", "textureProjOffset",
        "textureQueryLevels", "textureQueryLod", "textureSize", "transpose", "trunc",
        "uaddCarry", "uintBitsToFloat", "umulExtended", "unpackDouble2x32", "unpackHalf2x16",
        "unpackSnorm2x16", "unpackSnorm4x8", "unpackUnorm2x16", "unpackUnorm4x8",
        "usubBorrow"
    };
    return ShaderWordIn(word, words);
}

inline bool ShaderIdentStart(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

inline bool ShaderIdentCont(char c) {
    return ShaderIdentStart(c) || (c >= '0' && c <= '9');
}

inline bool ShaderPreprocDefinesName(string_view word) {
    if (word.empty() || word[0] != '#') return false;
    size_t i = 1;
    while (i < word.size() && (word[i] == ' ' || word[i] == '\t')) i++;
    auto directive = word.substr(i);
    return directive == "define" || directive == "undef";
}

// Tokenizes one GLSL source, filling `out` with byte ranges into `text`.
inline void TokenizeShader(string_view text, vector<ShaderToken> &out) {
    out.clear();
    bool line_start = true;
    for (size_t i = 0; i < text.size();) {
        auto c = text[i];
        if (c == ' ' || c == '\t' || c == '\r') {
            i++;
            continue;
        }
        if (c == '\n') {
            i++;
            line_start = true;
            continue;
        }
        if (c == '/' && i + 1 < text.size() && text[i + 1] == '/') {
            auto start = i;
            i += 2;
            while (i < text.size() && text[i] != '\n') i++;
            out.push_back({ start, i, SH_COMMENT });
            line_start = false;
            continue;
        }
        if (c == '/' && i + 1 < text.size() && text[i + 1] == '*') {
            auto start = i;
            i += 2;
            auto multiline = false;
            while (i + 1 < text.size() && !(text[i] == '*' && text[i + 1] == '/')) {
                if (text[i] == '\n') multiline = true;
                i++;
            }
            if (i + 1 < text.size()) i += 2;
            else i = text.size();
            out.push_back({ start, i, SH_COMMENT });
            line_start = multiline;
            continue;
        }
        if (c == '#' && line_start) {
            auto start = i++;
            while (i < text.size() && (text[i] == ' ' || text[i] == '\t')) i++;
            while (i < text.size() && ShaderIdentCont(text[i])) i++;
            out.push_back({ start, i, SH_PREPROC });
            line_start = false;
            continue;
        }
        if (c == '"') {
            auto start = i++;
            while (i < text.size() && text[i] != '"' && text[i] != '\n') {
                if (text[i] == '\\' && i + 1 < text.size()) i += 2;
                else i++;
            }
            if (i < text.size() && text[i] == '"') i++;
            out.push_back({ start, i, SH_STRING });
            line_start = false;
            continue;
        }
        if (ShaderIdentStart(c)) {
            auto start = i++;
            while (i < text.size() && ShaderIdentCont(text[i])) i++;
            out.push_back({ start, i, SH_IDENT });
            line_start = false;
            continue;
        }
        if ((c >= '0' && c <= '9') || (c == '.' && i + 1 < text.size() &&
                                       text[i + 1] >= '0' && text[i + 1] <= '9')) {
            auto start = i;
            if (c == '.') {
                i++;
                while (i < text.size() && (isdigit((uint8_t)text[i]) || text[i] == '_')) i++;
            } else if (c == '0' && i + 1 < text.size() && (text[i + 1] == 'x' || text[i + 1] == 'X')) {
                i += 2;
                while (i < text.size() && (isxdigit((uint8_t)text[i]) || text[i] == '_')) i++;
                if (i < text.size() && text[i] == '.') {
                    i++;
                    while (i < text.size() && (isxdigit((uint8_t)text[i]) || text[i] == '_')) i++;
                }
                if (i < text.size() && (text[i] == 'p' || text[i] == 'P')) {
                    i++;
                    if (i < text.size() && (text[i] == '+' || text[i] == '-')) i++;
                    while (i < text.size() && (isdigit((uint8_t)text[i]) || text[i] == '_')) i++;
                }
            } else {
                while (i < text.size() && (isdigit((uint8_t)text[i]) || text[i] == '_')) i++;
                if (i < text.size() && text[i] == '.') {
                    i++;
                    while (i < text.size() && (isdigit((uint8_t)text[i]) || text[i] == '_')) i++;
                }
                if (i < text.size() && (text[i] == 'e' || text[i] == 'E')) {
                    i++;
                    if (i < text.size() && (text[i] == '+' || text[i] == '-')) i++;
                    while (i < text.size() && (isdigit((uint8_t)text[i]) || text[i] == '_')) i++;
                }
            }
            if (i < text.size() && (text[i] == 'u' || text[i] == 'U' || text[i] == 'f' ||
                                    text[i] == 'F'))
                i++;
            out.push_back({ start, i, SH_NUMBER });
            line_start = false;
            continue;
        }
        static const string_view ops3[] = { "<<=", ">>=" };
        static const string_view ops2[] = {
            "++", "--", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "==", "!=", "<=",
            ">=", "&&", "||", "^^", "<<", ">>", "->"
        };
        if (i + 2 < text.size() && ShaderWordIn(text.substr(i, 3), ops3)) {
            out.push_back({ i, i + 3, SH_OPERATOR });
            i += 3;
            line_start = false;
            continue;
        }
        if (i + 1 < text.size() && ShaderWordIn(text.substr(i, 2), ops2)) {
            out.push_back({ i, i + 2, SH_OPERATOR });
            i += 2;
            line_start = false;
            continue;
        }
        if (c == '(' || c == ')' || c == '{' || c == '}' || c == '[' || c == ']' || c == ';' ||
            c == ',' || c == '.' || c == ':') {
            out.push_back({ i, i + 1, SH_PUNCT });
            i++;
            line_start = false;
            continue;
        }
        if (c == '+' || c == '-' || c == '*' || c == '/' || c == '%' || c == '<' || c == '>' ||
            c == '=' || c == '!' || c == '&' || c == '|' || c == '^' || c == '~' || c == '?' ||
            c == '#') {
            out.push_back({ i, i + 1, SH_OPERATOR });
            i++;
            line_start = false;
            continue;
        }
        i++;
        line_start = false;
    }

    auto word_of = [&](const ShaderToken &t) { return text.substr(t.start, t.end - t.start); };
    auto prev_sig = [&](size_t i) -> int64_t {
        for (size_t j = i; j-- > 0;)
            if (out[j].kind != SH_COMMENT) return (int64_t)j;
        return -1;
    };
    auto next_sig = [&](size_t i) -> int64_t {
        for (size_t j = i + 1; j < out.size(); j++)
            if (out[j].kind != SH_COMMENT) return (int64_t)j;
        return -1;
    };

    // Names a struct or interface block declares, and macros a #define names,
    // take their kind at later uses too.
    vector<string_view> user_types, macros;
    for (size_t i = 0; i < out.size(); i++) {
        auto word = word_of(out[i]);
        if (out[i].kind == SH_IDENT) {
            auto p = prev_sig(i);
            if (p >= 0 && out[p].kind == SH_IDENT &&
                ShaderTypeIntroducer(word_of(out[p])) && !ShaderKeyword(word) &&
                !ShaderBuiltinType(word))
                user_types.push_back(word);
        } else if (out[i].kind == SH_PREPROC && ShaderPreprocDefinesName(word)) {
            auto n = next_sig(i);
            if (n >= 0 && out[n].kind == SH_IDENT) {
                auto name = word_of(out[n]);
                if (!ShaderKeyword(name) && !ShaderBuiltinType(name)) macros.push_back(name);
            }
        }
    }

    auto expect_macro = false;
    auto after_layout = false;
    auto layout_depth = 0;
    for (size_t i = 0; i < out.size(); i++) {
        auto &t = out[i];
        auto word = word_of(t);
        if (t.kind == SH_COMMENT) continue;
        if (t.kind == SH_IDENT) {
            auto prev = prev_sig(i);
            if (expect_macro) {
                t.kind = SH_MACRO;
                expect_macro = false;
            } else if (layout_depth > 0) {
                t.kind = SH_KEYWORD;
            } else if (ShaderKeyword(word)) {
                t.kind = SH_KEYWORD;
            } else if (ShaderBuiltinType(word)) {
                t.kind = SH_TYPE_BUILTIN;
            } else if (find(macros.begin(), macros.end(), word) != macros.end()) {
                t.kind = SH_MACRO;
            } else if (find(user_types.begin(), user_types.end(), word) != user_types.end()) {
                t.kind = SH_TYPE;
            } else if (prev >= 0 && out[(size_t)prev].kind == SH_KEYWORD &&
                       ShaderTypeIntroducer(word_of(out[(size_t)prev]))) {
                t.kind = SH_TYPE;
            } else if (prev >= 0 && out[(size_t)prev].kind == SH_PUNCT &&
                       word_of(out[(size_t)prev]) == ".") {
                t.kind = SH_PROPERTY;
            } else {
                auto n = next_sig(i);
                if (n >= 0 && out[(size_t)n].kind == SH_PUNCT && word_of(out[(size_t)n]) == "(")
                    t.kind = ShaderBuiltinFunction(word) ? SH_FUNCTION_BUILTIN : SH_FUNCTION;
                else t.kind = SH_VARIABLE;
            }
        }
        if (t.kind == SH_KEYWORD && word == "layout") {
            after_layout = true;
        } else if (after_layout) {
            if (t.kind == SH_PUNCT && word == "(") layout_depth = 1;
            after_layout = false;
        } else if (layout_depth > 0) {
            if (t.kind == SH_PUNCT && word == "(") layout_depth++;
            else if (t.kind == SH_PUNCT && word == ")") layout_depth--;
        }
        if (t.kind == SH_PREPROC) expect_macro = ShaderPreprocDefinesName(word);
        else if (expect_macro) expect_macro = false;
    }
}

}  // namespace goose
