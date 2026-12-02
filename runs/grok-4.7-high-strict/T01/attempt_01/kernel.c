#include "cb_kernel.h"
#include <spu_intrinsics.h>
#include <spu_mfcio.h>

/* 16 KiB is the MFC maximum. Three 2-deep buffers stay well under the LS cap. */
#define CB_CHUNK 16384u

typedef vec_float4 __attribute__((__may_alias__)) cb_vf4;

static float cb_x[2][CB_CHUNK / sizeof(float)] __attribute__((aligned(128)));
static float cb_y[2][CB_CHUNK / sizeof(float)] __attribute__((aligned(128)));
static float cb_o[2][CB_CHUNK / sizeof(float)] __attribute__((aligned(128)));

static inline void cb_wait(unsigned int tag)
{
  mfc_write_tag_mask(1u << tag);
  mfc_read_tag_status_all();
  __asm__ __volatile__("" ::: "memory");
}

/* nfloat is a multiple of 4; pointers are 16-byte aligned. */
static inline void cb_saxpy(float *o, const float *x, const float *y,
                            unsigned int nfloat, vec_float4 va)
{
  cb_vf4 *vo = (cb_vf4 *)o;
  const cb_vf4 *vx = (const cb_vf4 *)x;
  const cb_vf4 *vy = (const cb_vf4 *)y;
  unsigned int nvec = nfloat >> 2;
  unsigned int i = 0;

  for (; i + 8 <= nvec; i += 8) {
    vo[i + 0] = spu_madd(va, vx[i + 0], vy[i + 0]);
    vo[i + 1] = spu_madd(va, vx[i + 1], vy[i + 1]);
    vo[i + 2] = spu_madd(va, vx[i + 2], vy[i + 2]);
    vo[i + 3] = spu_madd(va, vx[i + 3], vy[i + 3]);
    vo[i + 4] = spu_madd(va, vx[i + 4], vy[i + 4]);
    vo[i + 5] = spu_madd(va, vx[i + 5], vy[i + 5]);
    vo[i + 6] = spu_madd(va, vx[i + 6], vy[i + 6]);
    vo[i + 7] = spu_madd(va, vx[i + 7], vy[i + 7]);
  }
  for (; i < nvec; ++i)
    vo[i] = spu_madd(va, vx[i], vy[i]);
}

/*
 * Bytes are a multiple of 16 and the EAs are 16-byte aligned.
 * Tags 0/1 are GETs for the two slots; tags 2/3 are PUTs, so a store of
 * the previous result stays in flight while the next inputs arrive.
 */
static void cb_bulk(unsigned long long ea_x, unsigned long long ea_y,
                    unsigned long long ea_o, uint64_t nbytes, vec_float4 va)
{
  unsigned int slot, cur, put_live0, put_live1;

  if (nbytes == 0)
    return;

  slot = 0;
  put_live0 = 0;
  put_live1 = 0;
  cur = nbytes > CB_CHUNK ? CB_CHUNK : (unsigned int)nbytes;
  mfc_get(cb_x[0], ea_x, cur, 0, 0, 0);
  mfc_get(cb_y[0], ea_y, cur, 0, 0, 0);
  ea_x += cur;
  ea_y += cur;
  nbytes -= cur;

  for (;;) {
    unsigned int nxt = 0;
    unsigned int nslot = slot ^ 1u;

    if (nbytes) {
      nxt = nbytes > CB_CHUNK ? CB_CHUNK : (unsigned int)nbytes;
      mfc_get(cb_x[nslot], ea_x, nxt, nslot, 0, 0);
      mfc_get(cb_y[nslot], ea_y, nxt, nslot, 0, 0);
      ea_x += nxt;
      ea_y += nxt;
      nbytes -= nxt;
    }

    cb_wait(slot);
    if (slot == 0) {
      if (put_live0) {
        cb_wait(2);
        put_live0 = 0;
      }
    } else if (put_live1) {
      cb_wait(3);
      put_live1 = 0;
    }

    cb_saxpy(cb_o[slot], cb_x[slot], cb_y[slot], cur >> 2, va);
    mfc_put(cb_o[slot], ea_o, cur, 2u + slot, 0, 0);
    if (slot == 0)
      put_live0 = 1;
    else
      put_live1 = 1;
    ea_o += cur;

    if (nxt == 0)
      break;
    cur = nxt;
    slot = nslot;
  }

  if (put_live0)
    cb_wait(2);
  if (put_live1)
    cb_wait(3);
}

/* 1..3 floats that share a trailing 16-byte block. Preserve the padding lanes. */
static void cb_tail(unsigned long long ea_x, unsigned long long ea_y,
                    unsigned long long ea_o, unsigned int rem, vec_float4 va)
{
  cb_vf4 r;

  if (rem == 0)
    return;

  mfc_get(cb_x[0], ea_x, 16, 0, 0, 0);
  mfc_get(cb_y[0], ea_y, 16, 0, 0, 0);
  mfc_get(cb_o[0], ea_o, 16, 0, 0, 0);
  cb_wait(0);

  r = spu_madd(va, *(cb_vf4 *)cb_x[0], *(cb_vf4 *)cb_y[0]);
  if (rem >= 1)
    cb_o[0][0] = spu_extract(r, 0);
  if (rem >= 2)
    cb_o[0][1] = spu_extract(r, 1);
  if (rem >= 3)
    cb_o[0][2] = spu_extract(r, 2);

  mfc_put(cb_o[0], ea_o, 16, 0, 0, 0);
  cb_wait(0);
}

int cb_kernel(const cb_ctrl_t *c)
{
  uint32_t spe, nspe;
  uint64_t n, bbegin, bcount, begin, count, aligned, bytes;
  unsigned long long ea_x, ea_y, ea_o;
  float a;
  vec_float4 va;

  spe = c->spe_index;
  nspe = c->spe_count;
  n = c->n;
  if (nspe == 0 || spe >= nspe || n == 0)
    return 0;

  /*
   * Split whole 128-byte blocks across SPEs so every DMA is aligned and no
   * two SPEs share an output quadword. The last SPE also takes n % 32.
   */
  cb_slice(n >> 5, spe, nspe, &bbegin, &bcount);
  begin = bbegin << 5;
  count = (spe + 1u == nspe) ? (n - begin) : (bcount << 5);
  if (count == 0)
    return 0;

  a = c->fparam[0];
  va = spu_splats(a);
  ea_x = c->ea_in[0] + (begin << 2);
  ea_y = c->ea_in[1] + (begin << 2);
  ea_o = c->ea_out[0] + (begin << 2);

  aligned = count & ~3ull;
  bytes = aligned << 2;
  cb_bulk(ea_x, ea_y, ea_o, bytes, va);
  cb_tail(ea_x + bytes, ea_y + bytes, ea_o + bytes,
          (unsigned int)(count - aligned), va);
  return 0;
}
