#ifndef VLC_REGEX_VM_H
#define VLC_REGEX_VM_H

#include "vlc_regex_compile.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    VLC_MATCH_NOMATCH = 0,
    VLC_MATCH_OK = 1,
    VLC_MATCH_ERROR = -1
} vlc_match_status_t;

/* Esegue il bytecode (oppure il fallback AST se needs_ast_fallback è attivo).
 * subject: buffer input (non necessariamente null-terminated se subject_len è esatto).
 * start_offset: offset iniziale di ricerca in [0, subject_len].
 * ovector: array di dimensione ovector_size (coppie [start, end], -1 se non catturato).
 * Restituisce VLC_MATCH_OK (>= 1), VLC_MATCH_NOMATCH (0) o VLC_MATCH_ERROR (< 0). */
int vlc_vm_exec(const vlc_bytecode_prog_t *prog,
                const uint8_t *subject,
                size_t subject_len,
                size_t start_offset,
                int *ovector,
                size_t ovector_size);

#ifdef __cplusplus
}
#endif

#endif // VLC_REGEX_VM_H
