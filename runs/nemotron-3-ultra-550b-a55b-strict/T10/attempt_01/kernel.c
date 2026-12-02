#include <stdint.h>
#include <string.h>
#include <spu_mfcio.h>
#include "cb_ctrl.h"
#include "cb_dma.h"

#define CHUNK_SIZE 16384
#define BUCKET_BUFFER_SIZE 16
#define NUM_BUCKETS 256
#define NUM_PASSES 4

// Static local-store buffers
static uint32_t input_chunk[CHUNK_SIZE / 4];
static uint32_t bucket_buffers[NUM_BUCKETS][BUCKET_BUFFER_SIZE];
static uint16_t bucket_fill[NUM_BUCKETS];
static uint32_t write_ptr[NUM_BUCKETS];
static uint32_t local_hist[NUM_BUCKETS];
static uint32_t local_prefix[NUM_BUCKETS];
static uint32_t global_prefix[NUM_BUCKETS];
static uint32_t local_flags[6];
static uint32_t local_ready;

int cb_kernel(const cb_ctrl_t *c)
{
    uint32_t spe_index = c->spe_index;
    uint32_t spe_count = c->spe_count;
    uint64_t n = c->n;
    uint64_t ea_in = c->ea_in[0];
    uint64_t ea_out = c->ea_out[0];
    uint64_t scratch_base = c->ea_scratch;

    // Scratch layout
    uint64_t buf0 = scratch_base;
    uint64_t buf1 = buf0 + n * 4;
    uint64_t histograms = buf1 + n * 4;
    uint64_t global_prefix_ea = histograms + spe_count * NUM_BUCKETS * 4;
    uint64_t flags_ea = global_prefix_ea + NUM_BUCKETS * 4;
    uint64_t ready_ea = flags_ea + spe_count * 4;

    // Compute slice (same for all passes)
    uint64_t begin, count;
    cb_slice(n, spe_index, spe_count, &begin, &count);

    // Main radix sort passes
    for (int pass = 0; pass < NUM_PASSES; pass++) {
        // Determine source and destination buffers for this pass
        uint64_t src_base, dst_base;
        if (pass == 0) {
            src_base = ea_in;
            dst_base = buf0;
        } else if (pass % 2 == 1) { // pass 1, 3
            src_base = buf0;
            dst_base = buf1;
        } else { // pass 2
            src_base = buf1;
            dst_base = buf0;
        }

        // ---------- Histogram computation ----------
        memset(local_hist, 0, NUM_BUCKETS * 4);

        uint64_t slice_start = src_base + begin * 4;
        uint64_t slice_end = slice_start + count * 4;
        uint64_t pos = slice_start;

        while (pos < slice_end) {
            uint32_t bytes_left = (uint32_t)(slice_end - pos);
            uint32_t chunk_bytes = bytes_left > CHUNK_SIZE ? CHUNK_SIZE : bytes_left;
            cb_span_get(input_chunk, pos, chunk_bytes);
            uint32_t num_elements = chunk_bytes / 4;
            for (uint32_t i = 0; i < num_elements; i++) {
                uint32_t val = input_chunk[i];
                uint8_t b = (val >> (pass * 8)) & 0xFF;
                local_hist[b]++;
            }
            pos += chunk_bytes;
        }

        // Write local histogram to scratch
        uint64_t my_hist_ea = histograms + spe_index * NUM_BUCKETS * 4;
        cb_span_put(local_hist, my_hist_ea, NUM_BUCKETS * 4);

        // ---------- Barrier: Arrival ----------
        local_flags[spe_index] = 1;
        cb_span_put(&local_flags[spe_index], flags_ea + spe_index * 4, 4);

        if (spe_index == 0) {
            // Wait for all flags
            while (1) {
                cb_span_get(local_flags, flags_ea, spe_count * 4);
                int all = 1;
                for (uint32_t i = 0; i < spe_count; i++) {
                    if (local_flags[i] == 0) { all = 0; break; }
                }
                if (all) break;
            }

            // Compute global histogram and prefix sum
            cb_span_get(input_chunk, histograms, spe_count * NUM_BUCKETS * 4);
            uint32_t *hist = (uint32_t *)input_chunk;
            memset(local_hist, 0, NUM_BUCKETS * 4);
            for (uint32_t i = 0; i < spe_count; i++) {
                for (int b = 0; b < NUM_BUCKETS; b++) {
                    local_hist[b] += hist[i * NUM_BUCKETS + b];
                }
            }
            global_prefix[0] = 0;
            for (int b = 1; b < NUM_BUCKETS; b++) {
                global_prefix[b] = global_prefix[b-1] + local_hist[b-1];
            }
            cb_span_put(global_prefix, global_prefix_ea, NUM_BUCKETS * 4);

            local_ready = 1;
            cb_span_put(&local_ready, ready_ea, 4);
        } else {
            // Wait for ready
            while (1) {
                cb_span_get(&local_ready, ready_ea, 4);
                if (local_ready) break;
            }
        }

        // All SPEs read global_prefix (SPE 0 already has it)
        if (spe_index != 0) {
            cb_span_get(global_prefix, global_prefix_ea, NUM_BUCKETS * 4);
        }

        // ---------- Compute local prefix sum ----------
        local_prefix[0] = 0;
        for (int b = 1; b < NUM_BUCKETS; b++) {
            local_prefix[b] = local_prefix[b-1] + local_hist[b-1];
        }

        // Initialize write pointers
        for (int b = 0; b < NUM_BUCKETS; b++) {
            write_ptr[b] = global_prefix[b] + local_prefix[b];
            bucket_fill[b] = 0;
        }

        // ---------- Scatter ----------
        pos = slice_start;
        while (pos < slice_end) {
            uint32_t bytes_left = (uint32_t)(slice_end - pos);
            uint32_t chunk_bytes = bytes_left > CHUNK_SIZE ? CHUNK_SIZE : bytes_left;
            cb_span_get(input_chunk, pos, chunk_bytes);
            uint32_t num_elements = chunk_bytes / 4;
            for (uint32_t i = 0; i < num_elements; i++) {
                uint32_t val = input_chunk[i];
                uint8_t b = (val >> (pass * 8)) & 0xFF;
                bucket_buffers[b][bucket_fill[b]++] = val;
                if (bucket_fill[b] == BUCKET_BUFFER_SIZE) {
                    uint32_t dst_index = write_ptr[b];
                    uint64_t dst_ea = dst_base + dst_index * 4;
                    cb_span_put(bucket_buffers[b], dst_ea, BUCKET_BUFFER_SIZE * 4);
                    write_ptr[b] += BUCKET_BUFFER_SIZE;
                    bucket_fill[b] = 0;
                }
            }
            pos += chunk_bytes;
        }

        // Flush remaining
        for (int b = 0; b < NUM_BUCKETS; b++) {
            if (bucket_fill[b] > 0) {
                uint32_t dst_index = write_ptr[b];
                uint64_t dst_ea = dst_base + dst_index * 4;
                cb_span_put(bucket_buffers[b], dst_ea, bucket_fill[b] * 4);
                write_ptr[b] += bucket_fill[b];
                bucket_fill[b] = 0;
            }
        }

        // ---------- Barrier: Departure ----------
        local_flags[spe_index] = 0;
        cb_span_put(&local_flags[spe_index], flags_ea + spe_index * 4, 4);

        if (spe_index == 0) {
            while (1) {
                cb_span_get(local_flags, flags_ea, spe_count * 4);
                int all = 1;
                for (uint32_t i = 0; i < spe_count; i++) {
                    if (local_flags[i] != 0) { all = 0; break; }
                }
                if (all) break;
            }
            local_ready = 0;
            cb_span_put(&local_ready, ready_ea, 4);
        }
    }

    // After 4 passes, final sorted array is in buf1
    // ---------- Final barrier ----------
    local_flags[spe_index] = 1;
    cb_span_put(&local_flags[spe_index], flags_ea + spe_index * 4, 4);

    if (spe_index == 0) {
        while (1) {
            cb_span_get(local_flags, flags_ea, spe_count * 4);
            int all = 1;
            for (uint32_t i = 0; i < spe_count; i++) {
                if (local_flags[i] == 0) { all = 0; break; }
            }
            if (all) break;
        }
        local_ready = 1;
        cb_span_put(&local_ready, ready_ea, 4);
    } else {
        while (1) {
            cb_span_get(&local_ready, ready_ea, 4);
            if (local_ready) break;
        }
    }

    local_flags[spe_index] = 0;
    cb_span_put(&local_flags[spe_index], flags_ea + spe_index * 4, 4);

    if (spe_index == 0) {
        while (1) {
            cb_span_get(local_flags, flags_ea, spe_count * 4);
            int all = 1;
            for (uint32_t i = 0; i < spe_count; i++) {
                if (local_flags[i] != 0) { all = 0; break; }
            }
            if (all) break;
        }
        local_ready = 0;
        cb_span_put(&local_ready, ready_ea, 4);
    }

    // ---------- Copy final buffer (buf1) to ea_out ----------
    uint64_t copy_src = buf1 + begin * 4;
    uint64_t copy_dst = ea_out + begin * 4;
    uint32_t copy_bytes = (uint32_t)(count * 4);

    pos = copy_src;
    uint64_t copy_end = copy_src + copy_bytes;
    while (pos < copy_end) {
        uint32_t bytes_left = (uint32_t)(copy_end - pos);
        uint32_t chunk_bytes = bytes_left > CHUNK_SIZE ? CHUNK_SIZE : bytes_left;
        cb_span_get(input_chunk, pos, chunk_bytes);
        cb_span_put(input_chunk, copy_dst + (pos - copy_src), chunk_bytes);
        pos += chunk_bytes;
    }

    return 0;
}
