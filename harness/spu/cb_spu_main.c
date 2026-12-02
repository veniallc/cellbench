#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include "cb_ctrl.h"
#include "cb_kernel.h"

static cb_ctrl_t g_ctrl __attribute__((aligned(128)));
static cb_status_t g_status __attribute__((aligned(128)));

int main(unsigned long long speid, unsigned long long argp, unsigned long long envp) {
  unsigned int tag = 0;
  unsigned int expected_rep = 0;
  (void)speid;
  (void)envp;

  mfc_get(&g_ctrl, argp, sizeof(g_ctrl), tag, 0, 0);
  mfc_write_tag_mask(1u << tag);
  mfc_read_tag_status_all();
  if (g_ctrl.magic != CB_MAGIC)
    return 2;

  spu_write_out_mbox(CB_MSG_READY);
  spu_write_decrementer(0xFFFFFFFFu);

  for (;;) {
    unsigned int msg = spu_read_in_mbox();
    unsigned int d0, d1;
    unsigned long long sea;
    int rc;

    if (msg == CB_MSG_QUIT)
      return 0;
    if (msg != (CB_MSG_GO | expected_rep))
      return 3;

    mfc_get(&g_ctrl, argp, sizeof(g_ctrl), tag, 0, 0);
    mfc_write_tag_mask(1u << tag);
    mfc_read_tag_status_all();

    d0 = spu_read_decrementer();
    rc = cb_kernel(&g_ctrl);
    mfc_write_tag_mask(0xFFFFFFFFu);
    mfc_read_tag_status_all();
    d1 = spu_read_decrementer();

    g_status.nonce_echo = g_ctrl.nonce ^ 0x5A5A5A5A5A5A5A5AULL ^ (uint64_t)g_ctrl.spe_index;
    g_status.rep = expected_rep;
    g_status.kernel_rc = rc;
    g_status.dec_ticks = d0 - d1;
    g_status.magic_end = CB_MAGIC_END;
    {
      unsigned int i;
      for (i = 0; i < 26; i++)
        g_status.pad[i] = 0;
    }
    sea = g_ctrl.ea_status + (unsigned long long)g_ctrl.spe_index * 128ull;
    mfc_put(&g_status, sea, sizeof(g_status), tag, 0, 0);
    mfc_write_tag_mask(1u << tag);
    mfc_read_tag_status_all();
    spu_write_out_mbox(CB_MSG_DONE | expected_rep);
    expected_rep++;
  }
}
