#include "gl_shader_compat.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

static const char *skip_ws(const char *p, const char *end) {
    while (p < end && isspace((unsigned char) *p)) p++;
    return p;
}

static bool match_lit(const char **pp, const char *end, const char *lit) {
    const char *p = skip_ws(*pp, end);
    size_t litLen = strlen(lit);
    if ((size_t) (end - p) < litLen) return false;
    if (memcmp(p, lit, litLen) != 0) return false;
    *pp = p + litLen;
    return true;
}

static bool is_ident_char(unsigned char c) {
    return isalnum(c) || c == '_';
}

static bool match_ident(const char **pp, const char *end, const char *ident) {
    const char *p = skip_ws(*pp, end);
    size_t idLen = strlen(ident);
    if ((size_t) (end - p) < idLen) return false;
    if (memcmp(p, ident, idLen) != 0) return false;
    if ((size_t) (end - p) > idLen && is_ident_char((unsigned char) p[idLen])) return false;
    *pp = p + idLen;
    return true;
}

static bool match_keyword(const char **pp, const char *end, const char *kw) {
    return match_ident(pp, end, kw);
}

static bool parse_positive_int_range(const char *start, const char *end, int *outVal) {
    const char *p = skip_ws(start, end);
    if (p >= end || !isdigit((unsigned char) *p)) return false;
    long val = 0;
    while (p < end && isdigit((unsigned char) *p)) {
        val = val * 10 + (*p - '0');
        if (val > 1000) return false;
        p++;
    }
    // Optional integer suffix like 'u' / 'U'
    if (p < end && (*p == 'u' || *p == 'U')) p++;
    p = skip_ws(p, end);
    if (p != end) return false;
    if (val < 1 || val > 8) return false;
    *outVal = (int) val;
    return true;
}

static bool resolve_macro_value(const char *src, size_t len, const char *name, size_t nameLen, int *outVal) {
    const char *end = src + len;
    const char *p = src;
    while (p < end) {
        // Only check line starts (after optional horizontal whitespace)
        const char *lineStart = p;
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
                    const char *valStart = q;
                    const char *lineEnd = q;
                    while (lineEnd < end && *lineEnd != '\n' && *lineEnd != '\r') lineEnd++;
                    // Strip trailing // comment if present
                    const char *valEnd = lineEnd;
                    for (const char *c = valStart; c + 1 < valEnd; c++) {
                        if (c[0] == '/' && (c[1] == '/' || c[1] == '*')) {
                            valEnd = c;
                            break;
                        }
                    }
                    // Strip optional outer parentheses e.g. #define FOO (2)
                    valStart = skip_ws(valStart, valEnd);
                    while (valEnd > valStart && isspace((unsigned char) valEnd[-1])) valEnd--;
                    if (valEnd - valStart >= 2 && valStart[0] == '(' && valEnd[-1] == ')') {
                        valStart++;
                        valEnd--;
                    }
                    if (parse_positive_int_range(valStart, valEnd, outVal)) {
                        return true;
                    }
                }
            }
        }
        (void) lineStart;
        while (p < end && *p != '\n') p++;
        if (p < end && *p == '\n') p++;
    }
    return false;
}

static bool resolve_const_int_value(const char *src, size_t len, const char *name, size_t nameLen, int *outVal) {
    const char *end = src + len;
    const char *p = src;
    while (p < end) {
        const char *hit = NULL;
        for (const char *q = p; q + 5 <= end; q++) {
            if (q[0] == 'c' && memcmp(q, "const", 5) == 0 &&
                (q == src || !is_ident_char((unsigned char) q[-1])) &&
                (q + 5 == end || !is_ident_char((unsigned char) q[5]))) {
                hit = q;
                break;
            }
        }
        if (hit == NULL) break;
        const char *cur = hit + 5;
        if (match_keyword(&cur, end, "int")) {
            cur = skip_ws(cur, end);
            if ((size_t) (end - cur) >= nameLen && memcmp(cur, name, nameLen) == 0 &&
                ((size_t) (end - cur) == nameLen || !is_ident_char((unsigned char) cur[nameLen]))) {
                cur += nameLen;
                if (match_lit(&cur, end, "=")) {
                    const char *semi = cur;
                    while (semi < end && *semi != ';' && *semi != '\n') semi++;
                    if (semi < end && *semi == ';') {
                        if (parse_positive_int_range(cur, semi, outVal)) {
                            return true;
                        }
                    }
                }
            }
        }
        p = hit + 5;
    }
    return false;
}

static bool verify_inner_oit_body(const char *bodyStart, const char *bodyEnd) {
    // Expect: coeff[attachmentIndex][<idx>] = coefficients[attachmentIndex * 4 + <idx>]
    const char *p = bodyStart;
    while (p < bodyEnd) {
        const char *hit = NULL;
        for (const char *q = p; q + 6 <= bodyEnd; q++) {
            if (q[0] == 'c' && memcmp(q, "coeff[", 6) == 0 &&
                (q == bodyStart || !is_ident_char((unsigned char) q[-1]))) {
                hit = q;
                break;
            }
        }
        if (hit == NULL) break;
        const char *cur = hit + 6;
        if (match_ident(&cur, bodyEnd, "attachmentIndex") &&
            match_lit(&cur, bodyEnd, "]") &&
            match_lit(&cur, bodyEnd, "[")) {
            cur = skip_ws(cur, bodyEnd);
            const char *idxStart = cur;
            while (cur < bodyEnd && is_ident_char((unsigned char) *cur)) cur++;
            size_t idxLen = (size_t) (cur - idxStart);
            if (idxLen > 0 &&
                match_lit(&cur, bodyEnd, "]") &&
                match_lit(&cur, bodyEnd, "=") &&
                match_ident(&cur, bodyEnd, "coefficients") &&
                match_lit(&cur, bodyEnd, "[") &&
                match_ident(&cur, bodyEnd, "attachmentIndex") &&
                match_lit(&cur, bodyEnd, "*") &&
                match_lit(&cur, bodyEnd, "4") &&
                match_lit(&cur, bodyEnd, "+")) {
                cur = skip_ws(cur, bodyEnd);
                if ((size_t) (bodyEnd - cur) >= idxLen &&
                    memcmp(cur, idxStart, idxLen) == 0 &&
                    ((size_t) (bodyEnd - cur) == idxLen || !is_ident_char((unsigned char) cur[idxLen]))) {
                    cur += idxLen;
                    if (match_lit(&cur, bodyEnd, "]")) {
                        return true;
                    }
                }
            }
        }
        p = hit + 6;
    }
    return false;
}

static bool match_attachment_for_loop(const char *forStart, const char *end,
                                      const char **outLimitStart, const char **outLimitEnd,
                                      const char **outBlockEnd) {
    const char *p = forStart;
    if (!match_keyword(&p, end, "for")) return false;
    if (!match_lit(&p, end, "(")) return false;
    if (!match_keyword(&p, end, "int")) return false;
    if (!match_ident(&p, end, "attachmentIndex")) return false;
    if (!match_lit(&p, end, "=")) return false;
    if (!match_lit(&p, end, "0")) return false;
    if (!match_lit(&p, end, ";")) return false;
    if (!match_ident(&p, end, "attachmentIndex")) return false;
    if (!match_lit(&p, end, "<")) return false;

    const char *limitStart = skip_ws(p, end);
    const char *semi = limitStart;
    while (semi < end && *semi != ';' && *semi != ')') semi++;
    if (semi >= end || *semi != ';') return false;
    const char *limitEnd = semi;
    while (limitEnd > limitStart && isspace((unsigned char) limitEnd[-1])) limitEnd--;
    if (limitEnd <= limitStart) return false;

    p = semi + 1;
    bool validInc = false;
    const char *incTry = p;
    if (match_ident(&incTry, end, "attachmentIndex") &&
        (match_lit(&incTry, end, "++") || (match_lit(&incTry, end, "+=") && match_lit(&incTry, end, "1")))) {
        p = incTry;
        validInc = true;
    } else {
        incTry = p;
        if (match_lit(&incTry, end, "++") && match_ident(&incTry, end, "attachmentIndex")) {
            p = incTry;
            validInc = true;
        }
    }
    if (!validInc) return false;
    if (!match_lit(&p, end, ")")) return false;

    p = skip_ws(p, end);
    if (p >= end || *p != '{') return false;

    const char *bodyStart = p + 1;
    int depth = 1;
    const char *scan = bodyStart;
    while (scan < end && depth > 0) {
        if (*scan == '{') depth++;
        else if (*scan == '}') depth--;
        scan++;
    }
    if (depth != 0) return false;
    const char *bodyEnd = scan - 1;

    if (!verify_inner_oit_body(bodyStart, bodyEnd)) return false;

    *outLimitStart = limitStart;
    *outLimitEnd = limitEnd;
    *outBlockEnd = scan;
    return true;
}

bool gl_shader_compat_chunks_may_need_oit(int count, const char *const *strings, const int *lengths) {
    if (count <= 0 || strings == NULL) return false;
    // Track across chunks in case coeff[ and attachmentIndex fall in different strings.
    bool sawCoeff = false;
    bool sawAttachmentIndex = false;
    for (int i = 0; i < count; i++) {
        const char *s = strings[i];
        size_t n = chunk_length(s, lengths != NULL ? lengths[i] : -1);
        if (n == 0) continue;
        if (!sawCoeff && mem_contains(s, n, "coeff", 5)) {
            sawCoeff = true;
        }
        if (!sawAttachmentIndex && mem_contains(s, n, "attachmentIndex", 15)) {
            sawAttachmentIndex = true;
        }
        if (sawCoeff && sawAttachmentIndex) return true;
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

char *gl_shader_compat_rewrite_oit(const char *src, size_t len, size_t *outLen, int *outAttachments) {
    if (src == NULL || len == 0) return NULL;
    if (!mem_contains(src, len, "coeff[", 6) || !mem_contains(src, len, "attachmentIndex", 15)) {
        return NULL;
    }

    const char *end = src + len;
    const char *matchStart = NULL;
    const char *matchEnd = NULL;
    const char *limitStart = NULL;
    const char *limitEnd = NULL;

    for (const char *p = src; p + 3 <= end; p++) {
        if (p[0] == 'f' && p[1] == 'o' && p[2] == 'r' &&
            (p == src || !is_ident_char((unsigned char) p[-1])) &&
            (p + 3 == end || !is_ident_char((unsigned char) p[3]))) {
            if (match_attachment_for_loop(p, end, &limitStart, &limitEnd, &matchEnd)) {
                matchStart = p;
                break;
            }
        }
    }
    if (matchStart == NULL) return NULL;

    size_t limitLen = (size_t) (limitEnd - limitStart);
    int resolvedCount = 0;
    bool resolved = parse_positive_int_range(limitStart, limitEnd, &resolvedCount);
    if (!resolved) {
        resolved = resolve_macro_value(src, len, limitStart, limitLen, &resolvedCount);
    }
    if (!resolved) {
        resolved = resolve_const_int_value(src, len, limitStart, limitLen, &resolvedCount);
    }

    char replacement[2048];
    int repLen = 0;
    int written = snprintf(replacement, sizeof(replacement),
                           "/* ZalithLauncher: unroll OIT fragment output array for GLSL ES 3.20 */\n");
    if (written < 0 || (size_t) written >= sizeof(replacement)) return NULL;
    repLen += written;

    if (resolved) {
        for (int k = 0; k < resolvedCount; k++) {
            int base = k * 4;
            written = snprintf(replacement + repLen, sizeof(replacement) - (size_t) repLen,
                               "coeff[%d] = vec4(coefficients[%d], coefficients[%d], coefficients[%d], coefficients[%d]);\n",
                               k, base, base + 1, base + 2, base + 3);
            if (written < 0 || (size_t) (repLen + written) >= sizeof(replacement)) return NULL;
            repLen += written;
        }
    } else {
        for (int k = 0; k < 8; k++) {
            int base = k * 4;
            written = snprintf(replacement + repLen, sizeof(replacement) - (size_t) repLen,
                               "#if (%.*s) > %d\n"
                               "coeff[%d] = vec4(coefficients[%d], coefficients[%d], coefficients[%d], coefficients[%d]);\n"
                               "#endif\n",
                               (int) limitLen, limitStart, k,
                               k, base, base + 1, base + 2, base + 3);
            if (written < 0 || (size_t) (repLen + written) >= sizeof(replacement)) return NULL;
            repLen += written;
        }
    }

    size_t prefixLen = (size_t) (matchStart - src);
    size_t suffixLen = (size_t) (end - matchEnd);
    size_t newLen = prefixLen + (size_t) repLen + suffixLen;
    char *out = (char *) malloc(newLen + 1);
    if (out == NULL) return NULL;

    memcpy(out, src, prefixLen);
    memcpy(out + prefixLen, replacement, (size_t) repLen);
    memcpy(out + prefixLen + (size_t) repLen, matchEnd, suffixLen);
    out[newLen] = '\0';

    if (outLen != NULL) *outLen = newLen;
    if (outAttachments != NULL) *outAttachments = resolved ? resolvedCount : -1;
    return out;
}
