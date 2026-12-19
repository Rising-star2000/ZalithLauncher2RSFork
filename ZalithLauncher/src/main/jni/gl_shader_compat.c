#include "gl_shader_compat.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_FRAG_OUT_ARRAYS 8
#define MAX_SHADOW_ENTRIES 32
#define MAX_RESOLVED_ARRAY_SIZE 8
#define MAX_IDENT_LEN 64
#define MAX_SIZE_EXPR_LEN 64

typedef struct StrBuf {
    char *data;
    size_t len;
    size_t cap;
} StrBuf;

typedef struct FragOutArray {
    char name[MAX_IDENT_LEN];
    char sizeExpr[MAX_SIZE_EXPR_LEN];
    int resolvedSize; // 1..8, or -1 if macro/const could not be resolved
    const char *elemType; // "float", "int", or "uint"
    int vecDim; // 1..4
} FragOutArray;

typedef struct ShadowEntry {
    char name[MAX_IDENT_LEN];
    int depth;
} ShadowEntry;

static bool strbuf_reserve(StrBuf *sb, size_t extra) {
    if (extra > SIZE_MAX - sb->len - 1) return false;
    size_t needed = sb->len + extra + 1;
    if (needed <= sb->cap) return true;
    size_t newCap = sb->cap == 0 ? 1024 : sb->cap;
    while (newCap < needed) {
        if (newCap > SIZE_MAX / 2) {
            newCap = needed;
            break;
        }
        newCap *= 2;
    }
    char *newData = (char *) realloc(sb->data, newCap);
    if (newData == NULL) return false;
    sb->data = newData;
    sb->cap = newCap;
    return true;
}

static bool strbuf_append(StrBuf *sb, const char *data, size_t n) {
    if (n == 0) return true;
    if (!strbuf_reserve(sb, n)) return false;
    memcpy(sb->data + sb->len, data, n);
    sb->len += n;
    sb->data[sb->len] = '\0';
    return true;
}

static bool strbuf_append_str(StrBuf *sb, const char *s) {
    return strbuf_append(sb, s, strlen(s));
}

static bool strbuf_appendf(StrBuf *sb, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    va_list copy;
    va_copy(copy, args);
    int needed = vsnprintf(NULL, 0, fmt, args);
    va_end(args);
    if (needed < 0) {
        va_end(copy);
        return false;
    }
    if (!strbuf_reserve(sb, (size_t) needed)) {
        va_end(copy);
        return false;
    }
    int written = vsnprintf(sb->data + sb->len, (size_t) needed + 1, fmt, copy);
    va_end(copy);
    if (written < 0) return false;
    sb->len += (size_t) written;
    return true;
}

static void strbuf_free(StrBuf *sb) {
    free(sb->data);
    sb->data = NULL;
    sb->len = 0;
    sb->cap = 0;
}

static bool mem_contains(const char *hay, size_t hayLen, const char *needle, size_t needleLen) {
    if (needleLen == 0) return true;
    if (hay == NULL || hayLen < needleLen) return false;
    const char first = needle[0];
    size_t limit = hayLen - needleLen;
    for (size_t i = 0; i <= limit; i++) {
        if (hay[i] == first && memcmp(hay + i, needle, needleLen) == 0) {
            return true;
        }
    }
    return false;
}

static size_t chunk_length(const char *s, int explicitLen) {
    if (s == NULL) return 0;
    return explicitLen < 0 ? strlen(s) : (size_t) explicitLen;
}

static bool is_ident_start(unsigned char c) {
    return isalpha(c) || c == '_';
}

static bool is_ident_char(unsigned char c) {
    return isalnum(c) || c == '_';
}

static const char *trim_ws_start(const char *p, const char *end) {
    while (p < end && isspace((unsigned char) *p)) p++;
    return p;
}

static const char *trim_ws_end(const char *start, const char *end) {
    while (end > start && isspace((unsigned char) end[-1])) end--;
    return end;
}

static const char *skip_line_comment(const char *p, const char *end) {
    // Assumes p[0] == '/' && p[1] == '/'
    p += 2;
    while (p < end && *p != '\n') p++;
    return p;
}

static const char *skip_block_comment(const char *p, const char *end) {
    // Assumes p[0] == '/' && p[1] == '*'
    p += 2;
    while (p + 1 < end) {
        if (p[0] == '*' && p[1] == '/') {
            return p + 2;
        }
        p++;
    }
    return end;
}

static const char *skip_preproc_line(const char *p, const char *end) {
    // Assumes *p == '#' at logical line start
    while (p < end) {
        if (*p == '\\') {
            if (p + 1 < end && p[1] == '\n') {
                p += 2;
                continue;
            }
            if (p + 2 < end && p[1] == '\r' && p[2] == '\n') {
                p += 3;
                continue;
            }
        }
        if (*p == '\n') {
            return p + 1;
        }
        p++;
    }
    return end;
}

static const char *skip_ws_and_comments(const char *p, const char *end) {
    while (p < end) {
        if (isspace((unsigned char) *p)) {
            p++;
        } else if (p + 1 < end && p[0] == '/' && p[1] == '/') {
            p = skip_line_comment(p, end);
        } else if (p + 1 < end && p[0] == '/' && p[1] == '*') {
            p = skip_block_comment(p, end);
        } else {
            break;
        }
    }
    return p;
}

static bool is_at_line_start(const char *src, const char *p) {
    const char *q = p;
    while (q > src) {
        q--;
        if (*q == '\n') return true;
        if (*q != ' ' && *q != '\t' && *q != '\r') return false;
    }
    return true;
}

static const char *skip_ws_comments_preproc(const char *src, const char *p, const char *end) {
    while (p < end) {
        if (isspace((unsigned char) *p)) {
            p++;
        } else if (p + 1 < end && p[0] == '/' && p[1] == '/') {
            p = skip_line_comment(p, end);
        } else if (p + 1 < end && p[0] == '/' && p[1] == '*') {
            p = skip_block_comment(p, end);
        } else if (*p == '#' && is_at_line_start(src, p)) {
            p = skip_preproc_line(p, end);
        } else {
            break;
        }
    }
    return p;
}

static const char *skip_balanced(const char *src, const char *p, const char *end, char openCh, char closeCh) {
    if (p >= end || *p != openCh) return NULL;
    int depth = 1;
    p++;
    while (p < end && depth > 0) {
        if (p + 1 < end && p[0] == '/' && p[1] == '/') {
            p = skip_line_comment(p, end);
            continue;
        }
        if (p + 1 < end && p[0] == '/' && p[1] == '*') {
            p = skip_block_comment(p, end);
            continue;
        }
        if (*p == '#' && is_at_line_start(src, p)) {
            p = skip_preproc_line(p, end);
            continue;
        }
        if (*p == openCh) {
            depth++;
        } else if (*p == closeCh) {
            depth--;
            if (depth == 0) {
                return p + 1;
            }
        }
        p++;
    }
    return NULL;
}

static bool strip_outer_parens(const char **pStart, const char **pEnd) {
    const char *s = trim_ws_start(*pStart, *pEnd);
    const char *e = trim_ws_end(s, *pEnd);
    bool stripped = false;
    while (e - s >= 2 && s[0] == '(' && e[-1] == ')') {
        int depth = 0;
        bool wrapsAll = true;
        for (const char *q = s; q < e; q++) {
            if (*q == '(') depth++;
            else if (*q == ')') {
                depth--;
                if (depth == 0 && q != e - 1) {
                    wrapsAll = false;
                    break;
                }
            }
        }
        if (!wrapsAll || depth != 0) break;
        s = trim_ws_start(s + 1, e - 1);
        e = trim_ws_end(s, e - 1);
        stripped = true;
    }
    *pStart = s;
    *pEnd = e;
    return stripped;
}

static bool is_const_int_literal(const char *start, const char *end) {
    const char *s = start;
    const char *e = end;
    strip_outer_parens(&s, &e);
    if (s >= e || !isdigit((unsigned char) *s)) return false;
    while (s < e && isdigit((unsigned char) *s)) s++;
    if (s < e && (*s == 'u' || *s == 'U')) s++;
    return s == e;
}

static bool parse_positive_int_range(const char *start, const char *end, int *outVal) {
    const char *s = start;
    const char *e = end;
    strip_outer_parens(&s, &e);
    if (s >= e || !isdigit((unsigned char) *s)) return false;
    long val = 0;
    while (s < e && isdigit((unsigned char) *s)) {
        val = val * 10 + (*s - '0');
        if (val > 1000) return false;
        s++;
    }
    if (s < e && (*s == 'u' || *s == 'U')) s++;
    if (s != e) return false;
    if (val < 1 || val > MAX_RESOLVED_ARRAY_SIZE) return false;
    *outVal = (int) val;
    return true;
}

static bool read_ident(const char *p, const char *end, const char **outStart, const char **outEnd) {
    if (p >= end || !is_ident_start((unsigned char) *p)) return false;
    const char *s = p;
    while (p < end && is_ident_char((unsigned char) *p)) p++;
    *outStart = s;
    *outEnd = p;
    return true;
}

static bool ident_equals(const char *s, const char *e, const char *lit) {
    size_t n = strlen(lit);
    return (size_t) (e - s) == n && memcmp(s, lit, n) == 0;
}

static bool resolve_macro_value(const char *src, size_t len, const char *name, size_t nameLen, int *outVal) {
    const char *end = src + len;
    const char *p = src;
    while (p < end) {
        while (p < end && (*p == ' ' || *p == '\t')) p++;
        if (p < end && *p == '#') {
            const char *q = p + 1;
            while (q < end && (*q == ' ' || *q == '\t')) q++;
            if ((size_t) (end - q) >= 6 && memcmp(q, "define", 6) == 0 &&
                ((size_t) (end - q) == 6 || isspace((unsigned char) q[6]))) {
                q += 6;
                while (q < end && (*q == ' ' || *q == '\t')) q++;
                if ((size_t) (end - q) >= nameLen && memcmp(q, name, nameLen) == 0 &&
                    ((size_t) (end - q) == nameLen || isspace((unsigned char) q[nameLen]))) {
                    q += nameLen;
                    const char *lineEnd = q;
                    while (lineEnd < end && *lineEnd != '\n' && *lineEnd != '\r') lineEnd++;
                    const char *valEnd = lineEnd;
                    for (const char *c = q; c + 1 < valEnd; c++) {
                        if (c[0] == '/' && (c[1] == '/' || c[1] == '*')) {
                            valEnd = c;
                            break;
                        }
                    }
                    if (parse_positive_int_range(q, valEnd, outVal)) {
                        return true;
                    }
                }
            }
        }
        while (p < end && *p != '\n') p++;
        if (p < end && *p == '\n') p++;
    }
    return false;
}

static bool resolve_const_int_value(const char *src, size_t len, const char *name, size_t nameLen, int *outVal) {
    const char *end = src + len;
    const char *p = src;
    while (p < end) {
        if (p + 1 < end && p[0] == '/' && p[1] == '/') {
            p = skip_line_comment(p, end);
            continue;
        }
        if (p + 1 < end && p[0] == '/' && p[1] == '*') {
            p = skip_block_comment(p, end);
            continue;
        }
        const char *idS = NULL, *idE = NULL;
        if (read_ident(p, end, &idS, &idE)) {
            if (ident_equals(idS, idE, "const")) {
                const char *cur = skip_ws_and_comments(idE, end);
                const char *tS = NULL, *tE = NULL;
                if (read_ident(cur, end, &tS, &tE) &&
                    (ident_equals(tS, tE, "int") || ident_equals(tS, tE, "uint"))) {
                    cur = skip_ws_and_comments(tE, end);
                    const char *nS = NULL, *nE = NULL;
                    if (read_ident(cur, end, &nS, &nE) &&
                        (size_t) (nE - nS) == nameLen &&
                        memcmp(nS, name, nameLen) == 0) {
                        cur = skip_ws_and_comments(nE, end);
                        if (cur < end && *cur == '=') {
                            const char *valStart = cur + 1;
                            const char *semi = valStart;
                            while (semi < end && *semi != ';' && *semi != '\n') semi++;
                            if (semi < end && *semi == ';') {
                                if (parse_positive_int_range(valStart, semi, outVal)) {
                                    return true;
                                }
                            }
                        }
                    }
                }
            }
            p = idE;
        } else {
            p++;
        }
    }
    return false;
}

static bool is_frag_out_qualifier(const char *s, const char *e) {
    return ident_equals(s, e, "flat") ||
           ident_equals(s, e, "smooth") ||
           ident_equals(s, e, "noperspective") ||
           ident_equals(s, e, "centroid") ||
           ident_equals(s, e, "sample") ||
           ident_equals(s, e, "invariant") ||
           ident_equals(s, e, "precise") ||
           ident_equals(s, e, "lowp") ||
           ident_equals(s, e, "mediump") ||
           ident_equals(s, e, "highp");
}

static bool parse_frag_out_type(const char *s, const char *e, const char **outElemType, int *outVecDim) {
    if (ident_equals(s, e, "vec4"))  { *outElemType = "float"; *outVecDim = 4; return true; }
    if (ident_equals(s, e, "vec3"))  { *outElemType = "float"; *outVecDim = 3; return true; }
    if (ident_equals(s, e, "vec2"))  { *outElemType = "float"; *outVecDim = 2; return true; }
    if (ident_equals(s, e, "float")) { *outElemType = "float"; *outVecDim = 1; return true; }
    if (ident_equals(s, e, "ivec4")) { *outElemType = "int";   *outVecDim = 4; return true; }
    if (ident_equals(s, e, "ivec3")) { *outElemType = "int";   *outVecDim = 3; return true; }
    if (ident_equals(s, e, "ivec2")) { *outElemType = "int";   *outVecDim = 2; return true; }
    if (ident_equals(s, e, "int"))   { *outElemType = "int";   *outVecDim = 1; return true; }
    if (ident_equals(s, e, "uvec4")) { *outElemType = "uint";  *outVecDim = 4; return true; }
    if (ident_equals(s, e, "uvec3")) { *outElemType = "uint";  *outVecDim = 3; return true; }
    if (ident_equals(s, e, "uvec2")) { *outElemType = "uint";  *outVecDim = 2; return true; }
    if (ident_equals(s, e, "uint"))  { *outElemType = "uint";  *outVecDim = 1; return true; }
    return false;
}

static bool is_local_decl_start_keyword(const char *s, const char *e) {
    return ident_equals(s, e, "float") || ident_equals(s, e, "vec2") ||
           ident_equals(s, e, "vec3")  || ident_equals(s, e, "vec4") ||
           ident_equals(s, e, "double")|| ident_equals(s, e, "dvec2") ||
           ident_equals(s, e, "dvec3") || ident_equals(s, e, "dvec4") ||
           ident_equals(s, e, "int")   || ident_equals(s, e, "ivec2") ||
           ident_equals(s, e, "ivec3") || ident_equals(s, e, "ivec4") ||
           ident_equals(s, e, "uint")  || ident_equals(s, e, "uvec2") ||
           ident_equals(s, e, "uvec3") || ident_equals(s, e, "uvec4") ||
           ident_equals(s, e, "bool")  || ident_equals(s, e, "bvec2") ||
           ident_equals(s, e, "bvec3") || ident_equals(s, e, "bvec4") ||
           ident_equals(s, e, "mat2")  || ident_equals(s, e, "mat3") ||
           ident_equals(s, e, "mat4")  || ident_equals(s, e, "mat2x2") ||
           ident_equals(s, e, "mat2x3")|| ident_equals(s, e, "mat2x4") ||
           ident_equals(s, e, "mat3x2")|| ident_equals(s, e, "mat3x3") ||
           ident_equals(s, e, "mat3x4")|| ident_equals(s, e, "mat4x2") ||
           ident_equals(s, e, "mat4x3")|| ident_equals(s, e, "mat4x4") ||
           ident_equals(s, e, "const") || ident_equals(s, e, "lowp") ||
           ident_equals(s, e, "mediump") || ident_equals(s, e, "highp") ||
           ident_equals(s, e, "precise");
}

static bool skip_qualifiers(const char *src, const char **pp, const char *end) {
    const char *p = *pp;
    for (;;) {
        p = skip_ws_comments_preproc(src, p, end);
        const char *idS = NULL, *idE = NULL;
        if (!read_ident(p, end, &idS, &idE)) break;
        if (ident_equals(idS, idE, "layout")) {
            const char *afterLayout = skip_ws_comments_preproc(src, idE, end);
            const char *afterParen = skip_balanced(src, afterLayout, end, '(', ')');
            if (afterParen == NULL) return false;
            p = afterParen;
            continue;
        }
        if (is_frag_out_qualifier(idS, idE)) {
            p = idE;
            continue;
        }
        break;
    }
    *pp = p;
    return true;
}

static int resolve_array_size(const char *src, size_t len, const char *sizeStart, const char *sizeEnd) {
    const char *s = trim_ws_start(sizeStart, sizeEnd);
    const char *e = trim_ws_end(s, sizeEnd);
    if (s >= e) return 0; // unsized or empty
    int val = 0;
    if (parse_positive_int_range(s, e, &val)) return val;
    if (resolve_macro_value(src, len, s, (size_t) (e - s), &val)) return val;
    if (resolve_const_int_value(src, len, s, (size_t) (e - s), &val)) return val;
    return -1; // unresolved macro/expression
}

static bool add_frag_out_array(
    FragOutArray *arrays,
    int *arrayCount,
    const char *src,
    size_t len,
    const char *nameS,
    const char *nameE,
    const char *sizeS,
    const char *sizeE,
    const char *elemType,
    int vecDim
) {
    if (*arrayCount >= MAX_FRAG_OUT_ARRAYS) return false;
    size_t nameLen = (size_t) (nameE - nameS);
    if (nameLen == 0 || nameLen >= MAX_IDENT_LEN) return false;
    // Skip built-in gl_* outputs
    if (nameLen >= 3 && memcmp(nameS, "gl_", 3) == 0) return false;

    const char *ts = trim_ws_start(sizeS, sizeE);
    const char *te = trim_ws_end(ts, sizeE);
    size_t exprLen = (size_t) (te - ts);
    if (exprLen == 0 || exprLen >= MAX_SIZE_EXPR_LEN) return false;

    int resolved = resolve_array_size(src, len, ts, te);
    if (resolved == 0) return false;

    // Avoid duplicate names
    for (int i = 0; i < *arrayCount; i++) {
        if (strlen(arrays[i].name) == nameLen && memcmp(arrays[i].name, nameS, nameLen) == 0) {
            return false;
        }
    }

    FragOutArray *entry = &arrays[*arrayCount];
    memcpy(entry->name, nameS, nameLen);
    entry->name[nameLen] = '\0';
    memcpy(entry->sizeExpr, ts, exprLen);
    entry->sizeExpr[exprLen] = '\0';
    entry->resolvedSize = resolved;
    entry->elemType = elemType;
    entry->vecDim = vecDim;
    (*arrayCount)++;
    return true;
}

static bool try_parse_frag_out_decl(
    const char *src,
    size_t srcLen,
    const char *declStart,
    const char *end,
    FragOutArray *arrays,
    int *arrayCount
) {
    const char *p = declStart;
    if (!skip_qualifiers(src, &p, end)) return false;

    const char *outS = NULL, *outE = NULL;
    if (!read_ident(p, end, &outS, &outE) || !ident_equals(outS, outE, "out")) {
        return false;
    }
    p = outE;

    if (!skip_qualifiers(src, &p, end)) return false;

    const char *typeS = NULL, *typeE = NULL;
    if (!read_ident(p, end, &typeS, &typeE)) return false;
    const char *elemType = NULL;
    int vecDim = 0;
    if (!parse_frag_out_type(typeS, typeE, &elemType, &vecDim)) {
        return false;
    }
    p = skip_ws_comments_preproc(src, typeE, end);

    // Optional GLSL 430 array size on type: vec4[2] coeff;
    bool hasTypeSize = false;
    const char *typeSizeS = NULL, *typeSizeE = NULL;
    if (p < end && *p == '[') {
        const char *afterBr = skip_balanced(src, p, end, '[', ']');
        if (afterBr == NULL) return false;
        typeSizeS = p + 1;
        typeSizeE = afterBr - 1;
        hasTypeSize = true;
        p = skip_ws_comments_preproc(src, afterBr, end);
    }

    // Parse comma-separated declarators until ';'
    bool parsedAny = false;
    for (;;) {
        const char *nameS = NULL, *nameE = NULL;
        if (!read_ident(p, end, &nameS, &nameE)) break;
        p = skip_ws_comments_preproc(src, nameE, end);

        bool hasVarSize = false;
        const char *varSizeS = NULL, *varSizeE = NULL;
        if (p < end && *p == '[') {
            const char *afterBr = skip_balanced(src, p, end, '[', ']');
            if (afterBr == NULL) break;
            varSizeS = p + 1;
            varSizeE = afterBr - 1;
            hasVarSize = true;
            p = skip_ws_comments_preproc(src, afterBr, end);
        }

        // Only accept single-dimension array either on type or on variable
        if (hasTypeSize != hasVarSize) {
            const char *sS = hasTypeSize ? typeSizeS : varSizeS;
            const char *sE = hasTypeSize ? typeSizeE : varSizeE;
            if (add_frag_out_array(arrays, arrayCount, src, srcLen, nameS, nameE, sS, sE, elemType, vecDim)) {
                parsedAny = true;
            }
        }

        if (p < end && *p == ',') {
            p = skip_ws_comments_preproc(src, p + 1, end);
            continue;
        }
        if (p < end && *p == ';') {
            return parsedAny;
        }
        break;
    }
    return false;
}

static void collect_frag_out_arrays(
    const char *src,
    size_t len,
    FragOutArray *arrays,
    int *arrayCount
) {
    const char *end = src + len;
    const char *p = src;
    *arrayCount = 0;

    while (p < end) {
        p = skip_ws_comments_preproc(src, p, end);
        if (p >= end) break;

        if (*p == '{') {
            const char *after = skip_balanced(src, p, end, '{', '}');
            p = after != NULL ? after : end;
            continue;
        }
        if (*p == '(') {
            const char *after = skip_balanced(src, p, end, '(', ')');
            p = after != NULL ? after : end;
            continue;
        }
        if (*p == ';') {
            p++;
            continue;
        }

        // Attempt to parse a global fragment output array declaration
        try_parse_frag_out_decl(src, len, p, end, arrays, arrayCount);

        // Advance to end of this top-level declaration or past a function/block body
        while (p < end) {
            p = skip_ws_comments_preproc(src, p, end);
            if (p >= end) break;
            if (*p == ';') {
                p++;
                break;
            }
            if (*p == '{') {
                const char *after = skip_balanced(src, p, end, '{', '}');
                p = after != NULL ? after : end;
                break;
            }
            if (*p == '(') {
                const char *after = skip_balanced(src, p, end, '(', ')');
                p = after != NULL ? after : end;
                continue;
            }
            if (*p == '[') {
                const char *after = skip_balanced(src, p, end, '[', ']');
                p = after != NULL ? after : end;
                continue;
            }
            p++;
        }
    }
}

static int find_frag_out_array(const FragOutArray *arrays, int arrayCount, const char *s, const char *e) {
    size_t n = (size_t) (e - s);
    for (int i = 0; i < arrayCount; i++) {
        if (strlen(arrays[i].name) == n && memcmp(arrays[i].name, s, n) == 0) {
            return i;
        }
    }
    return -1;
}

static bool is_shadowed(const ShadowEntry *shadows, int shadowCount, const char *s, const char *e) {
    size_t n = (size_t) (e - s);
    for (int i = shadowCount - 1; i >= 0; i--) {
        if (strlen(shadows[i].name) == n && memcmp(shadows[i].name, s, n) == 0) {
            return true;
        }
    }
    return false;
}

static void push_shadow(ShadowEntry *shadows, int *shadowCount, const char *s, const char *e, int depth) {
    if (*shadowCount >= MAX_SHADOW_ENTRIES) return;
    size_t n = (size_t) (e - s);
    if (n == 0 || n >= MAX_IDENT_LEN) return;
    ShadowEntry *ent = &shadows[*shadowCount];
    memcpy(ent->name, s, n);
    ent->name[n] = '\0';
    ent->depth = depth;
    (*shadowCount)++;
}

static bool is_preceded_by_dot(const char *src, const char *p) {
    const char *q = p;
    while (q > src) {
        q--;
        if (isspace((unsigned char) *q)) continue;
        return *q == '.';
    }
    return false;
}

static size_t match_assign_op(const char *p, const char *end) {
    size_t rem = (size_t) (end - p);
    if (rem >= 3 && (memcmp(p, "<<=", 3) == 0 || memcmp(p, ">>=", 3) == 0)) {
        return 3;
    }
    if (rem >= 2 &&
        ((p[0] == '+' || p[0] == '-' || p[0] == '*' || p[0] == '/' ||
          p[0] == '%' || p[0] == '&' || p[0] == '|' || p[0] == '^') && p[1] == '=')) {
        return 2;
    }
    if (rem >= 1 && p[0] == '=' && !(rem >= 2 && p[1] == '=')) {
        return 1;
    }
    return 0;
}

static void record_unrewritten_snippet(
    GlShaderCompatStats *stats,
    const char *src,
    const char *pos,
    const char *end
) {
    if (stats == NULL) return;
    stats->unrewrittenDynamicRefs++;
    if (stats->firstUnrewrittenSnippet[0] != '\0') return;
    const char *winStart = (pos - src > 24) ? pos - 24 : src;
    const char *winEnd = (end - pos > 96) ? pos + 96 : end;
    size_t outIdx = 0;
    size_t maxOut = sizeof(stats->firstUnrewrittenSnippet) - 1;
    for (const char *q = winStart; q < winEnd && outIdx < maxOut; q++) {
        char c = *q;
        if (c == '\n' || c == '\r' || c == '\t') c = ' ';
        stats->firstUnrewrittenSnippet[outIdx++] = c;
    }
    stats->firstUnrewrittenSnippet[outIdx] = '\0';
}

static void maybe_record_local_shadow(
    const char *src,
    const char *declStart,
    const char *end,
    const FragOutArray *arrays,
    int arrayCount,
    ShadowEntry *shadows,
    int *shadowCount,
    int braceDepth
) {
    const char *p = declStart;
    // Skip leading qualifiers like const / highp / mediump / lowp / precise
    bool sawType = false;
    for (;;) {
        p = skip_ws_comments_preproc(src, p, end);
        const char *idS = NULL, *idE = NULL;
        if (!read_ident(p, end, &idS, &idE)) return;
        if (ident_equals(idS, idE, "const") || ident_equals(idS, idE, "lowp") ||
            ident_equals(idS, idE, "mediump") || ident_equals(idS, idE, "highp") ||
            ident_equals(idS, idE, "precise")) {
            p = idE;
            continue;
        }
        if (is_local_decl_start_keyword(idS, idE)) {
            sawType = true;
            p = skip_ws_comments_preproc(src, idE, end);
            if (p < end && *p == '[') {
                const char *after = skip_balanced(src, p, end, '[', ']');
                if (after == NULL) return;
                p = after;
            }
            break;
        }
        return;
    }
    if (!sawType) return;

    // Scan comma-separated declarators up to ';'
    for (;;) {
        p = skip_ws_comments_preproc(src, p, end);
        const char *nS = NULL, *nE = NULL;
        if (!read_ident(p, end, &nS, &nE)) return;
        if (find_frag_out_array(arrays, arrayCount, nS, nE) >= 0) {
            push_shadow(shadows, shadowCount, nS, nE, braceDepth);
        }
        p = skip_ws_comments_preproc(src, nE, end);
        while (p < end && *p == '[') {
            const char *after = skip_balanced(src, p, end, '[', ']');
            if (after == NULL) return;
            p = skip_ws_comments_preproc(src, after, end);
        }
        if (p < end && *p == '=') {
            // Skip initializer up to top-level ',' or ';'
            p++;
            while (p < end) {
                p = skip_ws_comments_preproc(src, p, end);
                if (p >= end) return;
                if (*p == '(') {
                    const char *after = skip_balanced(src, p, end, '(', ')');
                    if (after == NULL) return;
                    p = after;
                    continue;
                }
                if (*p == '[') {
                    const char *after = skip_balanced(src, p, end, '[', ']');
                    if (after == NULL) return;
                    p = after;
                    continue;
                }
                if (*p == ',' || *p == ';') break;
                if (*p == '{' || *p == '}') return;
                p++;
            }
        }
        if (p < end && *p == ',') {
            p++;
            continue;
        }
        return;
    }
}

static bool scan_range_for_unrewritten(
    const char *src,
    const char *start,
    const char *rangeEnd,
    const FragOutArray *arrays,
    int arrayCount,
    const ShadowEntry *shadows,
    int shadowCount,
    GlShaderCompatStats *stats
) {
    bool found = false;
    const char *p = start;
    while (p < rangeEnd) {
        if (p + 1 < rangeEnd && p[0] == '/' && p[1] == '/') {
            p = skip_line_comment(p, rangeEnd);
            continue;
        }
        if (p + 1 < rangeEnd && p[0] == '/' && p[1] == '*') {
            p = skip_block_comment(p, rangeEnd);
            continue;
        }
        if (*p == '#' && is_at_line_start(src, p)) {
            p = skip_preproc_line(p, rangeEnd);
            continue;
        }
        const char *idS = NULL, *idE = NULL;
        if (read_ident(p, rangeEnd, &idS, &idE)) {
            if (!is_preceded_by_dot(src, idS) &&
                !is_shadowed(shadows, shadowCount, idS, idE) &&
                find_frag_out_array(arrays, arrayCount, idS, idE) >= 0) {
                const char *afterId = skip_ws_comments_preproc(src, idE, rangeEnd);
                if (afterId < rangeEnd && *afterId == '[') {
                    const char *afterBr = skip_balanced(src, afterId, rangeEnd, '[', ']');
                    if (afterBr != NULL && !is_const_int_literal(afterId + 1, afterBr - 1)) {
                        record_unrewritten_snippet(stats, src, idS, rangeEnd);
                        found = true;
                    }
                }
            }
            p = idE;
        } else {
            p++;
        }
    }
    return found;
}

static bool emit_component_dispatch(
    StrBuf *sb,
    const FragOutArray *arr,
    int k,
    const char *opStr,
    size_t opLen
) {
    static const char *const kComps[4] = { ".x", ".y", ".z", ".w" };
    for (int c = 0; c < arr->vecDim && c < 4; c++) {
        if (!strbuf_appendf(sb, "%s (_zl_oc == %d) %s[%d]%s %.*s _zl_ov; ",
                            c == 0 ? "if" : "else if",
                            c, arr->name, k, kComps[c],
                            (int) opLen, opStr)) {
            return false;
        }
    }
    return true;
}

static bool emit_rewritten_stmt(
    StrBuf *sb,
    const FragOutArray *arr,
    const char *idxStart,
    size_t idxLen,
    bool isCaseA,
    const char *compStart,
    size_t compLen,
    const char *lvalSuffixStart,
    size_t lvalSuffixLen,
    const char *opStart,
    size_t opLen,
    const char *rhsStart,
    size_t rhsLen
) {
    if (isCaseA) {
        if (!strbuf_appendf(sb, "{ int _zl_oi = int(%.*s); int _zl_oc = int(%.*s); %s _zl_ov = %s(%.*s); ",
                            (int) idxLen, idxStart,
                            (int) compLen, compStart,
                            arr->elemType, arr->elemType,
                            (int) rhsLen, rhsStart)) {
            return false;
        }
    } else {
        if (!strbuf_appendf(sb, "{ int _zl_oi = int(%.*s); ", (int) idxLen, idxStart)) {
            return false;
        }
    }

    if (arr->resolvedSize > 0) {
        for (int k = 0; k < arr->resolvedSize; k++) {
            if (!strbuf_appendf(sb, "%s (_zl_oi == %d) { ", k == 0 ? "if" : "else if", k)) {
                return false;
            }
            if (isCaseA) {
                if (!emit_component_dispatch(sb, arr, k, opStart, opLen)) return false;
            } else {
                if (!strbuf_appendf(sb, "%s[%d]%.*s %.*s %.*s; ",
                                    arr->name, k,
                                    (int) lvalSuffixLen, lvalSuffixStart,
                                    (int) opLen, opStart,
                                    (int) rhsLen, rhsStart)) {
                    return false;
                }
            }
            if (!strbuf_append_str(sb, "} ")) return false;
        }
    } else {
        for (int k = 0; k < MAX_RESOLVED_ARRAY_SIZE; k++) {
            if (!strbuf_appendf(sb, "\n#if (%s) > %d\nif (_zl_oi == %d) { ",
                                arr->sizeExpr, k, k)) {
                return false;
            }
            if (isCaseA) {
                if (!emit_component_dispatch(sb, arr, k, opStart, opLen)) return false;
            } else {
                if (!strbuf_appendf(sb, "%s[%d]%.*s %.*s %.*s; ",
                                    arr->name, k,
                                    (int) lvalSuffixLen, lvalSuffixStart,
                                    (int) opLen, opStart,
                                    (int) rhsLen, rhsStart)) {
                    return false;
                }
            }
            if (!strbuf_append_str(sb, "}\n#endif\n")) return false;
        }
    }

    return strbuf_append_str(sb, "}");
}

static bool try_rewrite_frag_out_stmt(
    const char *src,
    const char *stmtStart,
    const char *end,
    const FragOutArray *arr,
    const char *afterIdent,
    StrBuf *sb,
    const char **outNextPos
) {
    (void) stmtStart;
    const char *p = skip_ws_comments_preproc(src, afterIdent, end);
    if (p >= end || *p != '[') return false;
    const char *idxOpen = p;
    const char *afterIdx = skip_balanced(src, idxOpen, end, '[', ']');
    if (afterIdx == NULL) return false;
    const char *idxStart = trim_ws_start(idxOpen + 1, afterIdx - 1);
    const char *idxEnd = trim_ws_end(idxStart, afterIdx - 1);
    if (idxStart >= idxEnd) return false;
    if (is_const_int_literal(idxStart, idxEnd)) return false;

    // Parse l-value suffix up to assignment operator
    const char *suffixStart = afterIdx;
    const char *cur = skip_ws_comments_preproc(src, afterIdx, end);
    const char *suffixEnd = cur;
    size_t opLen = 0;
    const char *opStart = NULL;

    while (cur < end) {
        size_t m = match_assign_op(cur, end);
        if (m > 0) {
            opStart = cur;
            opLen = m;
            suffixEnd = trim_ws_end(suffixStart, cur);
            cur += m;
            break;
        }
        if (*cur == '[') {
            const char *afterBr = skip_balanced(src, cur, end, '[', ']');
            if (afterBr == NULL) return false;
            cur = skip_ws_comments_preproc(src, afterBr, end);
            continue;
        }
        if (*cur == '.') {
            cur = skip_ws_comments_preproc(src, cur + 1, end);
            const char *swS = NULL, *swE = NULL;
            if (!read_ident(cur, end, &swS, &swE)) return false;
            cur = skip_ws_comments_preproc(src, swE, end);
            continue;
        }
        // Not a simple l-value assignment (e.g. expression statement, ==, ;, etc.)
        return false;
    }
    if (opStart == NULL) return false;

    // Parse RHS expression up to terminating ';' at balanced ()/[] depth 0
    const char *rhsRawStart = skip_ws_comments_preproc(src, cur, end);
    const char *scan = rhsRawStart;
    const char *semi = NULL;
    while (scan < end) {
        if (scan + 1 < end && scan[0] == '/' && scan[1] == '/') {
            scan = skip_line_comment(scan, end);
            continue;
        }
        if (scan + 1 < end && scan[0] == '/' && scan[1] == '*') {
            scan = skip_block_comment(scan, end);
            continue;
        }
        if (*scan == '#' && is_at_line_start(src, scan)) {
            scan = skip_preproc_line(scan, end);
            continue;
        }
        if (*scan == '(') {
            const char *after = skip_balanced(src, scan, end, '(', ')');
            if (after == NULL) return false;
            scan = after;
            continue;
        }
        if (*scan == '[') {
            const char *after = skip_balanced(src, scan, end, '[', ']');
            if (after == NULL) return false;
            scan = after;
            continue;
        }
        if (*scan == '{' || *scan == '}') return false;
        if (*scan == ';') {
            semi = scan;
            break;
        }
        scan++;
    }
    if (semi == NULL) return false;

    const char *rhsStart = trim_ws_start(rhsRawStart, semi);
    const char *rhsEnd = trim_ws_end(rhsStart, semi);
    if (rhsStart >= rhsEnd) return false;

    // Check if suffix is a single dynamic component subscript [compExpr]
    bool isCaseA = false;
    const char *compStart = NULL;
    const char *compEnd = NULL;
    const char *trimSufStart = trim_ws_start(suffixStart, suffixEnd);
    const char *trimSufEnd = trim_ws_end(trimSufStart, suffixEnd);
    if (arr->vecDim > 1 && trimSufStart < trimSufEnd && *trimSufStart == '[') {
        const char *afterCompBr = skip_balanced(src, trimSufStart, trimSufEnd, '[', ']');
        if (afterCompBr != NULL && trim_ws_start(afterCompBr, trimSufEnd) == trimSufEnd) {
            const char *cS = trim_ws_start(trimSufStart + 1, afterCompBr - 1);
            const char *cE = trim_ws_end(cS, afterCompBr - 1);
            if (cS < cE && !is_const_int_literal(cS, cE)) {
                isCaseA = true;
                compStart = cS;
                compEnd = cE;
            }
        }
    }

    if (!emit_rewritten_stmt(
            sb, arr,
            idxStart, (size_t) (idxEnd - idxStart),
            isCaseA,
            compStart, compStart != NULL ? (size_t) (compEnd - compStart) : 0,
            trimSufStart, (size_t) (trimSufEnd - trimSufStart),
            opStart, opLen,
            rhsStart, (size_t) (rhsEnd - rhsStart))) {
        return false;
    }

    *outNextPos = semi + 1;
    return true;
}

bool gl_shader_compat_chunks_may_need_frag_out_fix(int count, const char *const *strings, const int *lengths) {
    if (count <= 0 || strings == NULL) return false;
    bool sawOut = false;
    bool sawBracket = false;
    for (int i = 0; i < count; i++) {
        const char *s = strings[i];
        size_t n = chunk_length(s, lengths != NULL ? lengths[i] : -1);
        if (n == 0) continue;
        if (!sawOut && mem_contains(s, n, "out", 3)) {
            sawOut = true;
        }
        if (!sawBracket && mem_contains(s, n, "[", 1)) {
            sawBracket = true;
        }
        if (sawOut && sawBracket) return true;
    }
    return false;
}

char *gl_shader_compat_concat_chunks(int count, const char *const *strings, const int *lengths, size_t *outLen) {
    if (count <= 0 || strings == NULL) return NULL;
    size_t total = 0;
    for (int i = 0; i < count; i++) {
        total += chunk_length(strings[i], lengths != NULL ? lengths[i] : -1);
    }
    char *buf = (char *) malloc(total + 1);
    if (buf == NULL) return NULL;
    size_t offset = 0;
    for (int i = 0; i < count; i++) {
        const char *s = strings[i];
        size_t n = chunk_length(s, lengths != NULL ? lengths[i] : -1);
        if (n > 0) {
            memcpy(buf + offset, s, n);
            offset += n;
        }
    }
    buf[offset] = '\0';
    if (outLen != NULL) *outLen = offset;
    return buf;
}

char *gl_shader_compat_rewrite_frag_out_arrays(
    const char *src,
    size_t len,
    size_t *outLen,
    GlShaderCompatStats *outStats
) {
    if (outStats != NULL) {
        memset(outStats, 0, sizeof(*outStats));
    }
    if (src == NULL || len == 0) return NULL;

    FragOutArray arrays[MAX_FRAG_OUT_ARRAYS];
    int arrayCount = 0;
    collect_frag_out_arrays(src, len, arrays, &arrayCount);
    if (outStats != NULL && arrayCount > 0) {
        outStats->fragOutArrayCount = arrayCount;
        strncpy(outStats->firstArrayName, arrays[0].name, sizeof(outStats->firstArrayName) - 1);
        outStats->firstArrayName[sizeof(outStats->firstArrayName) - 1] = '\0';
        outStats->firstArraySize = arrays[0].resolvedSize;
    }
    if (arrayCount == 0) return NULL;

    StrBuf sb = {NULL, 0, 0};
    ShadowEntry shadows[MAX_SHADOW_ENTRIES];
    int shadowCount = 0;
    int braceDepth = 0;
    int parenDepth = 0;
    int bracketDepth = 0;
    bool atStmtStart = false;
    int rewriteCount = 0;

    const char *end = src + len;
    const char *p = src;

    while (p < end) {
        // Comments copied verbatim without altering state
        if (p + 1 < end && p[0] == '/' && p[1] == '/') {
            const char *after = skip_line_comment(p, end);
            if (!strbuf_append(&sb, p, (size_t) (after - p))) goto fail;
            p = after;
            continue;
        }
        if (p + 1 < end && p[0] == '/' && p[1] == '*') {
            const char *after = skip_block_comment(p, end);
            if (!strbuf_append(&sb, p, (size_t) (after - p))) goto fail;
            p = after;
            continue;
        }
        // Preprocessor lines copied verbatim without altering state
        if (*p == '#' && is_at_line_start(src, p)) {
            const char *after = skip_preproc_line(p, end);
            if (!strbuf_append(&sb, p, (size_t) (after - p))) goto fail;
            p = after;
            continue;
        }

        if (isspace((unsigned char) *p)) {
            if (!strbuf_append(&sb, p, 1)) goto fail;
            p++;
            continue;
        }

        if (*p == '{') {
            braceDepth++;
            atStmtStart = true;
            if (!strbuf_append(&sb, p, 1)) goto fail;
            p++;
            continue;
        }
        if (*p == '}') {
            if (braceDepth > 0) braceDepth--;
            while (shadowCount > 0 && shadows[shadowCount - 1].depth > braceDepth) {
                shadowCount--;
            }
            atStmtStart = (braceDepth > 0);
            if (!strbuf_append(&sb, p, 1)) goto fail;
            p++;
            continue;
        }
        if (*p == '(') {
            parenDepth++;
            atStmtStart = false;
            if (!strbuf_append(&sb, p, 1)) goto fail;
            p++;
            continue;
        }
        if (*p == ')') {
            if (parenDepth > 0) parenDepth--;
            if (!strbuf_append(&sb, p, 1)) goto fail;
            p++;
            continue;
        }
        if (*p == '[') {
            bracketDepth++;
            atStmtStart = false;
            if (!strbuf_append(&sb, p, 1)) goto fail;
            p++;
            continue;
        }
        if (*p == ']') {
            if (bracketDepth > 0) bracketDepth--;
            if (!strbuf_append(&sb, p, 1)) goto fail;
            p++;
            continue;
        }
        if (*p == ';') {
            atStmtStart = (braceDepth > 0 && parenDepth == 0 && bracketDepth == 0);
            if (!strbuf_append(&sb, p, 1)) goto fail;
            p++;
            continue;
        }
        if (*p == ':' && braceDepth > 0 && parenDepth == 0 && bracketDepth == 0) {
            atStmtStart = true;
            if (!strbuf_append(&sb, p, 1)) goto fail;
            p++;
            continue;
        }

        const char *idS = NULL, *idE = NULL;
        if (read_ident(p, end, &idS, &idE)) {
            if (braceDepth >= 1 && parenDepth == 0 && bracketDepth == 0) {
                if (atStmtStart && (ident_equals(idS, idE, "else") || ident_equals(idS, idE, "do"))) {
                    if (!strbuf_append(&sb, idS, (size_t) (idE - idS))) goto fail;
                    p = idE;
                    atStmtStart = true;
                    continue;
                }
                if (atStmtStart &&
                    (ident_equals(idS, idE, "if") || ident_equals(idS, idE, "for") ||
                     ident_equals(idS, idE, "while") || ident_equals(idS, idE, "switch"))) {
                    if (!strbuf_append(&sb, idS, (size_t) (idE - idS))) goto fail;
                    p = idE;
                    const char *wsEnd = skip_ws_comments_preproc(src, p, end);
                    if (wsEnd < end && *wsEnd == '(') {
                        const char *afterHeader = skip_balanced(src, wsEnd, end, '(', ')');
                        if (afterHeader != NULL) {
                            scan_range_for_unrewritten(
                                src, wsEnd + 1, afterHeader - 1,
                                arrays, arrayCount, shadows, shadowCount, outStats
                            );
                            if (!strbuf_append(&sb, p, (size_t) (afterHeader - p))) goto fail;
                            p = afterHeader;
                            atStmtStart = true;
                            continue;
                        }
                    }
                    atStmtStart = false;
                    continue;
                }

                // Check for local variable declarations shadowing a fragment output array
                if (atStmtStart && is_local_decl_start_keyword(idS, idE)) {
                    maybe_record_local_shadow(
                        src, idS, end, arrays, arrayCount, shadows, &shadowCount, braceDepth
                    );
                }

                // Check if identifier matches a non-shadowed fragment output array
                if (!is_preceded_by_dot(src, idS) && !is_shadowed(shadows, shadowCount, idS, idE)) {
                    int idx = find_frag_out_array(arrays, arrayCount, idS, idE);
                    if (idx >= 0) {
                        if (atStmtStart) {
                            const char *nextPos = NULL;
                            if (try_rewrite_frag_out_stmt(src, idS, end, &arrays[idx], idE, &sb, &nextPos)) {
                                rewriteCount++;
                                p = nextPos;
                                atStmtStart = true;
                                continue;
                            }
                        }
                        // Not rewritten: record diagnostic if this is a dynamic subscript
                        const char *afterId = skip_ws_comments_preproc(src, idE, end);
                        if (afterId < end && *afterId == '[') {
                            const char *afterBr = skip_balanced(src, afterId, end, '[', ']');
                            if (afterBr != NULL && !is_const_int_literal(afterId + 1, afterBr - 1)) {
                                record_unrewritten_snippet(outStats, src, idS, end);
                            }
                        }
                    }
                }
            }

            if (!strbuf_append(&sb, idS, (size_t) (idE - idS))) goto fail;
            p = idE;
            atStmtStart = false;
            continue;
        }

        if (!strbuf_append(&sb, p, 1)) goto fail;
        p++;
        atStmtStart = false;
    }

    if (outStats != NULL) {
        outStats->rewriteCount = rewriteCount;
    }
    if (rewriteCount == 0) {
        strbuf_free(&sb);
        return NULL;
    }
    if (outLen != NULL) *outLen = sb.len;
    return sb.data;

fail:
    strbuf_free(&sb);
    return NULL;
}
