# CellBench Contestant Task: T01

You are writing a high-performance Cell Broadband Engine SPU kernel for the PS3 (6 SPEs, Arch Linux, `spu-gcc 9.5.0`, `-O3 -std=gnu11 -Wall`).

## Rules
- Implement `int cb_kernel(const cb_ctrl_t *c)` in a single C file (`kernel.c`) or SPU assembly file (`kernel.s`). Return `0` on success.
- Do **not** define `main`.
- Your compiled ELF (`text + data + bss`) must be <= 192 KiB (256 KiB total Local Store including stack and locked harness main).
- Do **not** emit `stop`/`stopd` or touch mailbox/decrementer channels (`7`, `28`, `29`, `30`).
- Only allowed external library symbols: `memcpy`, `memset`, `memmove`, `memcmp`, `sinf`, `cosf`, `tanf`, `atanf`, `expf`, `logf`, `sqrtf`, `powf`, `fabsf`, `floorf`, `erff`, `lgammaf`, `tgammaf`, `exp`, `log`, `sqrt` (plus GCC compiler helpers).
- Your kernel will be verified on random, perturbed, and structured inputs at both public and hidden sizes, then scored by speedup over the PPE baseline (`speedup_vs_B1`).
- Return ONLY the complete `kernel.c` (or `kernel.s`) implementation.

## File: `task.md`
```markdown
# T01 SAXPY

Compute `out[i] = a * x[i] + y[i]` for `i` in `0 .. n-1`. `a` is `fparam[0]`, drawn again every rep from the same distribution as the inputs. Do not hardcode it. `x` is `ea_in[0]`, `y` is `ea_in[1]`, `out` is `ea_out[0]`. All three are `n` little-element arrays of `float`, 128-byte aligned at element 0. `n` may be any integer in the hidden range, so handle a tail.

```c
for (uint64_t i = 0; i < n; i++)
  out[i] = a * x[i] + y[i];
```

Public sizes: `n = 1048576` and `n = 3145728`. Hidden range: `n` drawn uniformly from `[1000000, 3145728]`, alignment 1. The numbers themselves are drawn at run time.

Tolerance, per element, against a double reference `r`: `|out - r| <= 2 * 2^-23 * (|a*x| + |y|)`.

Your kernel runs on `spe_count` SPEs; `spe_index` tells you which one. Every output element must be written. Do not write the input arrays. DMA effective addresses in the control block are full 64-bit values; pass them straight to `mfc_get` / `mfc_put`.

On this PS3, every DMA effective address must be 16-byte aligned, including transfers of 1, 2, 4 or 8 bytes. A misaligned DMA raises SIGBUS in the harness. Cover an unaligned element by transferring the enclosing 16-byte block. Buffers are padded so that tail block is mapped.
```

## File: `hardware_sheet.md`
```markdown
# SPE hardware sheet

Local store is 256 KiB. The locked SPE main and the stack share it with the kernel, so static buffers plus the stack must stay inside that.

DMA effective addresses are full 64-bit values. Every DMA local address and effective address is 16-byte aligned. A transfer is 1, 2, 4, or 8 bytes, or a multiple of 16 bytes, and at most 16 KiB. A misaligned DMA raises SIGBUS in the harness. Cover an unaligned element by transferring the enclosing 16-byte block, and copy only the live bytes out of it. Buffers are padded so that tail block is mapped. The harness checks the live byte count only.

`mfc_get` and `mfc_put` (or the intrinsics in `spu_mfcio.h`) move those blocks. Tag the DMA, write the tag mask, and wait with `mfc_read_tag_status_all` before using the local buffer.

`spe_count` SPEs run the same kernel. `spe_index` selects the slice. Combine partials only where the task says so (the harness sums T11's `spe_count` histogram slots). SPU single precision rounds toward zero, flushes denormals to zero, and saturates instead of producing Inf or NaN. SPU double is IEEE round-to-nearest. The PPE reference for the checked tasks is computed in double.
```

## File: `cb_ctrl.h`
```c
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
```

## File: `cb_kernel.h`
```c
#ifndef CB_KERNEL_H
#define CB_KERNEL_H
#include "cb_ctrl.h"
int cb_kernel(const cb_ctrl_t *c);
#endif
```

## File: `cb_dma.h`
```c
#ifndef CB_DMA_H
#define CB_DMA_H
#include <spu_mfcio.h>
#include <stdint.h>
static unsigned char cb_dma_buf[16384] __attribute__((aligned(128)));
static inline void cb_xfer(int put, void *ls, unsigned long long ea, unsigned int n) {
  unsigned char *p = ls;
  while (n) {
    unsigned int c = n > 16384u ? 16384u : n;
    if (put) mfc_put(p, ea, c, 1, 0, 0);
    else mfc_get(p, ea, c, 1, 0, 0);
    mfc_write_tag_mask(2);
    mfc_read_tag_status_all();
    p += c;
    ea += c;
    n -= c;
  }
}
static inline void cb_span_get(void *dst, unsigned long long ea, unsigned int bytes) {
  unsigned long long base = ea & ~15ull;
  unsigned int skip = (unsigned int)(ea - base);
  unsigned int need = (bytes + skip + 15u) & ~15u;
  cb_xfer(0, cb_dma_buf, base, need);
  __builtin_memcpy(dst, cb_dma_buf + skip, bytes);
}
static inline void cb_span_put(const void *src, unsigned long long ea, unsigned int bytes) {
  unsigned long long base = ea & ~15ull;
  unsigned int skip = (unsigned int)(ea - base);
  unsigned int need = (bytes + skip + 15u) & ~15u;
  if (skip || (bytes & 15u)) cb_xfer(0, cb_dma_buf, base, need);
  __builtin_memcpy(cb_dma_buf + skip, src, bytes);
  cb_xfer(1, cb_dma_buf, base, need);
}
#endif
```
