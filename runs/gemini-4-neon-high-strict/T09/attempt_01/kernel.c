#include "cb_kernel.h"
#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include <stdint.h>
#include <string.h>

typedef __vector unsigned int v4u32;
typedef __vector unsigned char v16u8;

#define TILE_ELEMS   4096u
#define TILE_VECS    1024u
#define TILE_BYTES   16384u

#define RING_PUT_TAG 4u
#define RING_GET_TAG 5u
#define TAIL_TAG     6u

static v4u32 g_buf[4][TILE_VECS] __attribute__((aligned(128)));
static v4u32 g_ring_inbox        __attribute__((aligned(128)));
static v4u32 g_ring_outbox       __attribute__((aligned(128)));
static v4u32 g_scratch_tmp       __attribute__((aligned(128)));
static v4u32 g_tail_tmp          __attribute__((aligned(128)));
static uint32_t g_epoch = 0u;

static const v4u32 TAIL_MASKS[4] = {
    { 0u,  0u,  0u,  0u },
    { 0u, ~0u, ~0u, ~0u },
    { 0u,  0u, ~0u, ~0u },
    { 0u,  0u,  0u, ~0u }
};

static inline void compiler_barrier(void) {
    __asm__ volatile("" ::: "memory");
}

static inline void wait_tag(uint32_t tag) {
    mfc_write_tag_mask(1u << tag);
    mfc_read_tag_status_all();
    compiler_barrier();
}

static inline void wait_tag_mask(uint32_t mask) {
    mfc_write_tag_mask(mask);
    mfc_read_tag_status_all();
    compiler_barrier();
}

static inline uint32_t tile_dma_bytes(uint64_t tile, uint64_t n, uint64_t num_tiles) {
    if (tile + 1ull < num_tiles) {
        return TILE_BYTES;
    }
    uint32_t elems = (uint32_t)(n - tile * (uint64_t)TILE_ELEMS);
    return (elems * 4u + 15u) & ~15u;
}

static inline void issue_tile_get(uint32_t b, uint64_t ea_in, uint64_t tile,
                                  uint64_t n, uint64_t num_tiles) {
    uint32_t bytes = tile_dma_bytes(tile, n, num_tiles);
    compiler_barrier();
    mfc_get(g_buf[b], ea_in + tile * (uint64_t)TILE_BYTES, bytes, b, 0, 0);
}

static inline void issue_tile_put(uint32_t b, uint64_t ea_out, uint64_t tile,
                                  uint64_t n, uint64_t num_tiles) {
    uint32_t bytes = tile_dma_bytes(tile, n, num_tiles);
    compiler_barrier();
    mfc_put(g_buf[b], ea_out + tile * (uint64_t)TILE_BYTES, bytes, b, 0, 0);
}

static uint32_t scan_tile_in_place(v4u32 * __restrict buf, uint32_t n_vecs,
                                   uint32_t init_carry) {
    const v16u8 splat3 = {
        12, 13, 14, 15,  12, 13, 14, 15,
        12, 13, 14, 15,  12, 13, 14, 15
    };
    v4u32 carry = spu_splats(init_carry);
    uint32_t i = 0u;
    uint32_t n4 = n_vecs & ~3u;

    for (; i < n4; i += 4u) {
        v4u32 v0 = buf[i + 0u];
        v4u32 v1 = buf[i + 1u];
        v4u32 v2 = buf[i + 2u];
        v4u32 v3 = buf[i + 3u];

        v0 = spu_add(v0, spu_rlmaskqwbyte(v0, -4));
        v1 = spu_add(v1, spu_rlmaskqwbyte(v1, -4));
        v2 = spu_add(v2, spu_rlmaskqwbyte(v2, -4));
        v3 = spu_add(v3, spu_rlmaskqwbyte(v3, -4));

        v0 = spu_add(v0, spu_rlmaskqwbyte(v0, -8));
        v1 = spu_add(v1, spu_rlmaskqwbyte(v1, -8));
        v2 = spu_add(v2, spu_rlmaskqwbyte(v2, -8));
        v3 = spu_add(v3, spu_rlmaskqwbyte(v3, -8));

        v4u32 s0 = spu_shuffle(v0, v0, splat3);
        v4u32 s1 = spu_shuffle(v1, v1, splat3);
        v4u32 s2 = spu_shuffle(v2, v2, splat3);
        v4u32 s3 = spu_shuffle(v3, v3, splat3);

        v4u32 s01   = spu_add(s0, s1);
        v4u32 s23   = spu_add(s2, s3);
        v4u32 s0123 = spu_add(s01, s23);

        v4u32 c0 = carry;
        v4u32 c1 = spu_add(c0, s0);
        v4u32 c2 = spu_add(c0, s01);
        v4u32 c3 = spu_add(c2, s2);
        carry    = spu_add(c0, s0123);

        buf[i + 0u] = spu_add(v0, c0);
        buf[i + 1u] = spu_add(v1, c1);
        buf[i + 2u] = spu_add(v2, c2);
        buf[i + 3u] = spu_add(v3, c3);
    }

    for (; i < n_vecs; i++) {
        v4u32 v = buf[i];
        v = spu_add(v, spu_rlmaskqwbyte(v, -4));
        v = spu_add(v, spu_rlmaskqwbyte(v, -8));
        v4u32 s = spu_shuffle(v, v, splat3);
        buf[i] = spu_add(v, carry);
        carry = spu_add(carry, s);
    }

    return spu_extract(carry, 3);
}

static void add_prefix_in_place(v4u32 * __restrict buf, uint32_t n_vecs,
                                uint32_t prefix) {
    v4u32 p = spu_splats(prefix);
    uint32_t i = 0u;
    uint32_t n8 = n_vecs & ~7u;

    for (; i < n8; i += 8u) {
        v4u32 v0 = buf[i + 0u];
        v4u32 v1 = buf[i + 1u];
        v4u32 v2 = buf[i + 2u];
        v4u32 v3 = buf[i + 3u];
        v4u32 v4 = buf[i + 4u];
        v4u32 v5 = buf[i + 5u];
        v4u32 v6 = buf[i + 6u];
        v4u32 v7 = buf[i + 7u];

        buf[i + 0u] = spu_add(v0, p);
        buf[i + 1u] = spu_add(v1, p);
        buf[i + 2u] = spu_add(v2, p);
        buf[i + 3u] = spu_add(v3, p);
        buf[i + 4u] = spu_add(v4, p);
        buf[i + 5u] = spu_add(v5, p);
        buf[i + 6u] = spu_add(v6, p);
        buf[i + 7u] = spu_add(v7, p);
    }

    for (; i < n_vecs; i++) {
        buf[i] = spu_add(buf[i], p);
    }
}

static inline void send_ring_msg(uint64_t dst_ea, uint32_t epoch, uint32_t tag_tile,
                                 uint32_t nonce_lo, uint32_t val, int *pending) {
    if (*pending) {
        wait_tag(RING_PUT_TAG);
    }
    g_ring_outbox = (v4u32){ epoch, tag_tile, nonce_lo, val };
    compiler_barrier();
    mfc_put(&g_ring_outbox, dst_ea, 16u, RING_PUT_TAG, 0, 0);
    *pending = 1;
}

static inline int ring_try_recv_ls(uint32_t epoch, uint32_t tag_tile,
                                   uint32_t nonce_lo, uint32_t *out_prefix) {
    const v4u32 exp = (v4u32){ epoch, tag_tile, nonce_lo, 0u };
    v4u32 v = *(const volatile v4u32 *)&g_ring_inbox;
    v4u32 eq = spu_cmpeq(v, exp);
    if ((spu_extract(spu_gather(eq), 0) & 0xEu) == 0xEu) {
        *out_prefix = spu_extract(v, 3);
        return 1;
    }
    return 0;
}

static inline uint32_t ring_wait_recv_ls(uint32_t epoch, uint32_t tag_tile,
                                         uint32_t nonce_lo) {
    const v4u32 exp = (v4u32){ epoch, tag_tile, nonce_lo, 0u };
    const volatile v4u32 *inbox = (const volatile v4u32 *)&g_ring_inbox;
    for (;;) {
        v4u32 v = *inbox;
        v4u32 eq = spu_cmpeq(v, exp);
        if ((spu_extract(spu_gather(eq), 0) & 0xEu) == 0xEu) {
            return spu_extract(v, 3);
        }
    }
}

static uint32_t ring_wait_recv_scratch(uint64_t my_inbox_ea, uint32_t epoch,
                                       uint32_t tag_tile, uint32_t nonce_lo) {
    const v4u32 exp = (v4u32){ epoch, tag_tile, nonce_lo, 0u };
    for (;;) {
        mfc_get(&g_scratch_tmp, my_inbox_ea, 16u, RING_GET_TAG, 0, 0);
        wait_tag(RING_GET_TAG);
        v4u32 v = g_scratch_tmp;
        v4u32 eq = spu_cmpeq(v, exp);
        if ((spu_extract(spu_gather(eq), 0) & 0xEu) == 0xEu) {
            return spu_extract(v, 3);
        }
    }
}

static inline void preserve_tail_bytes(uint32_t b, uint64_t ea_out, uint64_t tile,
                                       uint32_t elems, uint32_t n_vecs) {
    uint32_t rem = elems & 3u;
    if (rem != 0u) {
        uint64_t tail_ea = ea_out + tile * (uint64_t)TILE_BYTES
                         + (uint64_t)(n_vecs - 1u) * 16ull;
        mfc_get(&g_tail_tmp, tail_ea, 16u, TAIL_TAG, 0, 0);
        wait_tag(TAIL_TAG);
        g_buf[b][n_vecs - 1u] = spu_sel(g_buf[b][n_vecs - 1u], g_tail_tmp, TAIL_MASKS[rem]);
    }
}

static void fallback_unaligned(uint64_t ea_in, uint64_t ea_out, uint64_t n) {
    const uint32_t chunk_elems = 4000u;
    uint32_t carry = 0u;
    uint64_t off = 0ull;

    while (off < n) {
        uint64_t rem64 = n - off;
        uint32_t cnt = rem64 > (uint64_t)chunk_elems ? chunk_elems : (uint32_t)rem64;
        uint32_t bytes = cnt * 4u;

        uint64_t in_ea = ea_in + off * 4ull;
        uint64_t in_base = in_ea & ~15ull;
        uint32_t in_skip = (uint32_t)(in_ea - in_base);
        uint32_t in_need = (bytes + in_skip + 15u) & ~15u;
        mfc_get(g_buf[2], in_base, in_need, 0u, 0, 0);
        wait_tag(0u);
        memcpy(g_buf[0], (const unsigned char *)g_buf[2] + in_skip, bytes);

        uint32_t n_vecs = (cnt + 3u) >> 2;
        (void)scan_tile_in_place(g_buf[0], n_vecs, carry);
        carry = spu_extract(g_buf[0][(cnt - 1u) >> 2], (cnt - 1u) & 3u);

        uint64_t out_ea = ea_out + off * 4ull;
        uint64_t out_base = out_ea & ~15ull;
        uint32_t out_skip = (uint32_t)(out_ea - out_base);
        uint32_t out_need = (bytes + out_skip + 15u) & ~15u;
        if (out_skip != 0u || ((out_skip + bytes) & 15u) != 0u) {
            mfc_get(g_buf[2], out_base, out_need, 0u, 0, 0);
            wait_tag(0u);
        }
        memcpy((unsigned char *)g_buf[2] + out_skip, g_buf[0], bytes);
        compiler_barrier();
        mfc_put(g_buf[2], out_base, out_need, 0u, 0, 0);
        wait_tag(0u);

        off += cnt;
    }
}

int cb_kernel(const cb_ctrl_t *c) {
    uint32_t epoch = ++g_epoch;
    uint32_t nspe = c->spe_count;
    uint32_t me = c->spe_index;
    uint64_t n = c->n;

    if (n == 0ull || nspe == 0u || me >= nspe) {
        return 0;
    }

    uint64_t ea_in = c->ea_in[0];
    uint64_t ea_out = c->ea_out[0];

    if (((ea_in | ea_out) & 15ull) != 0ull) {
        if (me == 0u) {
            fallback_unaligned(ea_in, ea_out, n);
        }
        return 0;
    }

    uint64_t num_tiles = (n + (uint64_t)TILE_ELEMS - 1ull) >> 12;

    if (nspe == 1u) {
        if (num_tiles > 0ull) {
            issue_tile_get(0u, ea_in, 0ull, n, num_tiles);
        }
        if (num_tiles > 1ull) {
            issue_tile_get(1u, ea_in, 1ull, n, num_tiles);
        }

        uint32_t carry = 0u;
        uint32_t b = 0u;
        for (uint64_t tile = 0ull; tile < num_tiles; tile++, b = (b + 1u) & 3u) {
            uint64_t t_pref = tile + 2ull;
            if (t_pref < num_tiles) {
                uint32_t b_pref = (b + 2u) & 3u;
                if (tile >= 2ull) {
                    wait_tag(b_pref);
                }
                issue_tile_get(b_pref, ea_in, t_pref, n, num_tiles);
            }

            wait_tag(b);

            uint32_t elems = (tile + 1ull < num_tiles)
                                 ? TILE_ELEMS
                                 : (uint32_t)(n - tile * (uint64_t)TILE_ELEMS);
            uint32_t n_vecs = (elems + 3u) >> 2;
            carry = scan_tile_in_place(g_buf[b], n_vecs, carry);

            preserve_tail_bytes(b, ea_out, tile, elems, n_vecs);
            issue_tile_put(b, ea_out, tile, n, num_tiles);
        }

        wait_tag_mask(0x0Fu);
        return 0;
    }

    uint32_t next_spe = (me + 1u == nspe) ? 0u : (me + 1u);
    int use_ls_ring = 1;
    for (uint32_t s = 0u; s < nspe; s++) {
        if (c->ea_ls[s] == 0ull) {
            use_ls_ring = 0;
            break;
        }
    }

    uint64_t next_inbox_ea;
    uint64_t my_inbox_ea = 0ull;
    if (use_ls_ring) {
        next_inbox_ea = c->ea_ls[next_spe] + (uint64_t)(uintptr_t)&g_ring_inbox;
    } else {
        next_inbox_ea = c->ea_scratch + (uint64_t)next_spe * 32ull;
        my_inbox_ea   = c->ea_scratch + (uint64_t)me * 32ull;
    }

    uint32_t nonce_lo = (uint32_t)c->nonce;
    int ring_put_pending = 0;

    uint64_t t0 = (uint64_t)me;
    uint64_t t1 = (uint64_t)me + (uint64_t)nspe;
    if (t0 < num_tiles) {
        issue_tile_get(0u, ea_in, t0, n, num_tiles);
    }
    if (t1 < num_tiles) {
        issue_tile_get(1u, ea_in, t1, n, num_tiles);
    }

    uint32_t b = 0u;
    uint32_t round = 0u;
    for (uint64_t tile = (uint64_t)me; tile < num_tiles;
         tile += (uint64_t)nspe, round++, b = (b + 1u) & 3u) {

        uint64_t t_pref = tile + 2ull * (uint64_t)nspe;
        if (t_pref < num_tiles) {
            uint32_t b_pref = (b + 2u) & 3u;
            if (round >= 2u) {
                wait_tag(b_pref);
            }
            issue_tile_get(b_pref, ea_in, t_pref, n, num_tiles);
        }

        wait_tag(b);

        int has_next = (tile + 1ull < num_tiles);
        uint32_t elems = has_next
                             ? TILE_ELEMS
                             : (uint32_t)(n - tile * (uint64_t)TILE_ELEMS);
        uint32_t n_vecs = (elems + 3u) >> 2;

        if (tile == 0ull) {
            uint32_t total = scan_tile_in_place(g_buf[b], n_vecs, 0u);
            if (has_next) {
                send_ring_msg(next_inbox_ea, epoch, 2u, nonce_lo, total, &ring_put_pending);
            }
        } else {
            uint32_t prefix = 0u;
            uint32_t my_tag_tile = (uint32_t)tile + 1u;
            int got_early = use_ls_ring
                                ? ring_try_recv_ls(epoch, my_tag_tile, nonce_lo, &prefix)
                                : 0;
            if (got_early) {
                uint32_t total = scan_tile_in_place(g_buf[b], n_vecs, prefix);
                if (has_next) {
                    send_ring_msg(next_inbox_ea, epoch, my_tag_tile + 1u, nonce_lo,
                                  total, &ring_put_pending);
                }
            } else {
                uint32_t local_total = scan_tile_in_place(g_buf[b], n_vecs, 0u);
                if (use_ls_ring) {
                    prefix = ring_wait_recv_ls(epoch, my_tag_tile, nonce_lo);
                } else {
                    prefix = ring_wait_recv_scratch(my_inbox_ea, epoch, my_tag_tile, nonce_lo);
                }
                if (has_next) {
                    send_ring_msg(next_inbox_ea, epoch, my_tag_tile + 1u, nonce_lo,
                                  prefix + local_total, &ring_put_pending);
                }
                if (prefix != 0u) {
                    add_prefix_in_place(g_buf[b], n_vecs, prefix);
                }
            }
        }

        if (!has_next) {
            preserve_tail_bytes(b, ea_out, tile, elems, n_vecs);
        }
        issue_tile_put(b, ea_out, tile, n, num_tiles);
    }

    wait_tag_mask(0x1Fu);
    return 0;
}
