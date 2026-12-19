#ifndef ZALITH_GL_SHADER_COMPAT_H
#define ZALITH_GL_SHADER_COMPAT_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Diagnostic statistics gathered while inspecting/rewriting a fragment shader
 * for dynamic fragment output array indexing (e.g. Minecraft 26.3 OIT shaders).
 */
typedef struct GlShaderCompatStats {
    int fragOutArrayCount;
    int rewriteCount;
    int unrewrittenDynamicRefs;
    char firstArrayName[64];
    int firstArraySize;
    char firstUnrewrittenSnippet[128];
} GlShaderCompatStats;

/**
 * Fast, allocation-free check for whether the provided glShaderSource chunks
 * might declare a fragment output array that needs dynamic-index rewriting.
 * Returns true only if both "out" and "[" appear across the chunks.
 */
bool gl_shader_compat_chunks_may_need_frag_out_fix(int count, const char *const *strings, const int *lengths);

/**
 * Concatenates glShaderSource chunks into a single NUL-terminated malloc buffer.
 * Respects lengths == NULL or lengths[i] < 0 (uses strlen).
 * Caller must free() the returned buffer.
 */
char *gl_shader_compat_concat_chunks(int count, const char *const *strings, const int *lengths, size_t *outLen);

/**
 * General GLSL fragment-output array dynamic-index rewriter for GLSL ES 3.20
 * compilers (ANGLE / Mali) that reject non-constant subscripts on fragment
 * output arrays ("array indexes for fragment outputs must be constant integral
 * expressions"), including SPIRV-Cross-emitted shaders from Minecraft 26.3+.
 *
 * Returns a malloc-allocated NUL-terminated rewritten shader string when
 * rewriteCount > 0, or NULL if no rewrite was performed (or on allocation
 * failure). Populates *outStats when non-NULL even if NULL is returned.
 */
char *gl_shader_compat_rewrite_frag_out_arrays(
    const char *src,
    size_t len,
    size_t *outLen,
    GlShaderCompatStats *outStats
);

#ifdef __cplusplus
}
#endif

#endif // ZALITH_GL_SHADER_COMPAT_H
