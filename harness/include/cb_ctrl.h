#ifndef CB_CTRL_H
#define CB_CTRL_H
#include <stdint.h>
#define CB_MAGIC      0xCE11BE7Cu
#define CB_MAGIC_END  0xD0E5C311u
#define CB_MSG_READY  0x5EAD0000u
#define CB_MSG_GO     0x60000000u   /* | rep  */
#define CB_MSG_DONE   0xD0000000u   /* | rep  */
#define CB_MSG_QUIT   0xFFFFFFFFu
#define CB_MAX_SPE    6

typedef struct __attribute__((aligned(128))) {
  uint32_t magic, version, task_id, spe_index;   /*   0 */
  uint32_t spe_count, rep, flags, reserved0;     /*  16 */
  uint64_t nonce;                                /*  32 */
  uint64_t n, m, k;                              /*  40 */
  uint64_t ea_in[4];                             /*  64 */
  uint64_t ea_out[2];                            /*  96 */
  uint64_t out_bytes[2];                         /* 112 */
  uint64_t ea_scratch, scratch_bytes;            /* 128 */
  uint64_t ea_status;                            /* 144  harness-owned: kernel must not write */
  uint64_t ea_ls[CB_MAX_SPE];                    /* 152  LS EAs of all SPEs in this run (spe_ls_area_get) */
  float    fparam[4];                            /* 200 */
  double   dparam[2];                            /* 216 */
  uint32_t iparam[4];                            /* 232 */
  uint32_t reserved1[2];                         /* 248 */
} cb_ctrl_t;
_Static_assert(sizeof(cb_ctrl_t) == 256, "cb_ctrl_t must be 256 bytes");

typedef struct __attribute__((aligned(128))) {
  uint64_t nonce_echo;     /* nonce ^ 0x5A5A5A5A5A5A5A5AULL ^ spe_index, written by locked main only */
  uint32_t rep;
  int32_t  kernel_rc;
  uint32_t dec_ticks;      /* SPU decrementer delta, informational only */
  uint32_t magic_end;      /* CB_MAGIC_END */
  uint32_t pad[26];
} cb_status_t;
_Static_assert(sizeof(cb_status_t) == 128, "cb_status_t must be 128 bytes");

static inline void cb_slice(uint64_t n, uint32_t spe, uint32_t nspe,
                            uint64_t *begin, uint64_t *count) {
  uint64_t base, rem;
  if (nspe == 0) { *begin = 0; *count = 0; return; }
  base = n / nspe;
  rem = n % nspe;
  *count = base + (spe < rem ? 1u : 0u);
  *begin = (uint64_t)spe * base + (spe < rem ? spe : rem);
}
#endif
