#include "cb_kernel.h"
#include <spu_mfcio.h>
static unsigned char nanb[16384] __attribute__((aligned(128)));

static void fill_span(unsigned long long ea, uint64_t total_bytes, uint32_t spe, uint32_t nspe) {
  uint64_t chunks = (total_bytes + 15ull) / 16ull;
  uint64_t b, n, done = 0;
  cb_slice(chunks, spe, nspe, &b, &n);
  ea += b * 16ull;
  while (done < n) {
    uint64_t take = n - done;
    unsigned int bytes;
    if (take > 1024ull) take = 1024ull;
    bytes = (unsigned int)(take * 16ull);
    mfc_put(nanb, ea, bytes, 1, 0, 0);
    mfc_write_tag_mask(2);
    mfc_read_tag_status_all();
    ea += bytes;
    done += take;
  }
}

int cb_kernel(const cb_ctrl_t *c) {
  unsigned int i;
  if (c->task_id == 2) {
    unsigned char slot[16] __attribute__((aligned(16)));
    for (i = 0; i < 16; i++) slot[i] = 0;
    slot[0] = 0x7f; slot[1] = 0xc0; slot[2] = 0x00; slot[3] = 0x00;
    mfc_put(slot, c->ea_out[0] + (unsigned long long)c->spe_index * 16ull, 16, 1, 0, 0);
    mfc_write_tag_mask(2);
    mfc_read_tag_status_all();
    return 0;
  }
  if (c->task_id == 3) {
    unsigned char slot[16] __attribute__((aligned(16)));
    for (i = 0; i < 16; i++) slot[i] = 0;
    slot[0] = 0x7f; slot[1] = 0xf8;
    mfc_put(slot, c->ea_out[0] + (unsigned long long)c->spe_index * 16ull, 16, 1, 0, 0);
    mfc_write_tag_mask(2);
    mfc_read_tag_status_all();
    return 0;
  }
  if (c->task_id == 5) {
    for (i = 0; i < sizeof nanb; i += 8) {
      nanb[i] = 0x7f; nanb[i + 1] = 0xf8; nanb[i + 2] = 0; nanb[i + 3] = 0;
      nanb[i + 4] = 0; nanb[i + 5] = 0; nanb[i + 6] = 0; nanb[i + 7] = 0;
    }
  } else if (c->task_id == 13) {
    /* {NaN, NaN, NaN, 0.0f} so w == 0.0f passes and NaN x/y/z must be caught */
    for (i = 0; i < sizeof nanb; i += 16) {
      nanb[i + 0] = 0x7f; nanb[i + 1] = 0xc0; nanb[i + 2] = 0; nanb[i + 3] = 0;
      nanb[i + 4] = 0x7f; nanb[i + 5] = 0xc0; nanb[i + 6] = 0; nanb[i + 7] = 0;
      nanb[i + 8] = 0x7f; nanb[i + 9] = 0xc0; nanb[i + 10] = 0; nanb[i + 11] = 0;
      nanb[i + 12] = 0; nanb[i + 13] = 0; nanb[i + 14] = 0; nanb[i + 15] = 0;
    }
  } else {
    for (i = 0; i < sizeof nanb; i += 4) {
      nanb[i] = 0x7f; nanb[i + 1] = 0xc0; nanb[i + 2] = 0; nanb[i + 3] = 0;
    }
  }
  if (c->out_bytes[0]) fill_span(c->ea_out[0], c->out_bytes[0], c->spe_index, c->spe_count);
  if (c->out_bytes[1]) fill_span(c->ea_out[1], c->out_bytes[1], c->spe_index, c->spe_count);
  return 0;
}
