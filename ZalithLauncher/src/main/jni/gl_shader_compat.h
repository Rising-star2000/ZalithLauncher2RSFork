#ifndef ZALITH_GL_SHADER_COMPAT_H
#define ZALITH_GL_SHADER_COMPAT_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Fast, allocation-free check for whether the provided glShaderSource chunks
 * might contain Minecraft 26.3's OIT fragment output array loop.
 */
bool gl_shader_compat_chunks_may_need_oit(int count, const char *const *strings, const int *lengths);

/**
 * Concatenates glShaderSource chunks into a single NUL-terminated malloc buffer.
 * Respects lengths == NULL or lengths[i] < 0 (uses strlen).
 * Caller must free() the returned buffer.
 */
char *gl_shader_compat_concat_chunks(int count, const char *const *strings, const int *lengths, size_t *outLen);

/**
 * Rewrites Minecraft 26.3's non-constant fragment output array loop in
 * oit_add_transmittance.glsl:
 *   for (int attachmentIndex = 0; attachmentIndex < <limit>; attachmentIndex++) {
 *       for (int i = 0; i < 4; i++) {
 *           coeff[attachmentIndex][i] = coefficients[attachmentIndex * 4 + i];
 *       }
 *   }
 * into constant-index vec4 assignments valid under GLSL ES 3.20 (ANGLE / Mali).
 *
 * Returns a malloc-allocated NUL-terminated string if rewritten, or NULL if
 * the shader does not contain the target loop (or on allocation failure).
 * On success, *outAttachments is set to the resolved attachment count (1..8),
 * or -1 if a preprocessor-guarded fallback was emitted.
 */
char *gl_shader_compat_rewrite_oit(const char *src, size_t len, size_t *outLen, int *outAttachments);

#ifdef __cplusplus
}
#endif

#endif // ZALITH_GL_SHADER_COMPAT_H
