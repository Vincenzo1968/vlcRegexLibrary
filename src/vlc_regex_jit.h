#ifndef VLC_REGEX_JIT_H
#define VLC_REGEX_JIT_H

#include <stddef.h>
#include <stdint.h>
#include "vlc_regex_compile.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t *code;
    size_t map_size;
    void *fn;
    uint8_t bm_tab[256];
    bool use_bm;
} vlc_jit_prog_t;

vlc_jit_prog_t *vlc_jit_compile(const vlc_bytecode_prog_t *prog);
int vlc_jit_exec(const vlc_jit_prog_t *jit,
                 const vlc_bytecode_prog_t *prog,
                 const uint8_t *subject,
                 size_t subject_len,
                 size_t init_sp,
                 bool search_mode,
                 size_t *ovector,
                 size_t ovector_size);
void vlc_jit_free(vlc_jit_prog_t *jit);

#ifdef __cplusplus
}
#endif

#endif
