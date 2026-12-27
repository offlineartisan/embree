// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Baseline single-byte u32 histogram: p < 4, src_len < 2^32, counts_len >= 256.
int32_t embree_rattle_hist_pass_u32_base(
    const uint32_t* src_ptr, size_t src_len,
    size_t p,
    uint32_t* counts_ptr, size_t counts_len);

// Baseline single-byte u64 histogram: p < 8, src_len < 2^32, counts_len >= 256.
int32_t embree_rattle_hist_pass_u64_base(
    const uint64_t* src_ptr, size_t src_len,
    size_t p,
    uint32_t* counts_ptr, size_t counts_len);

// Optimized fused 4-byte u32 histogram: src_len < 2^32, counts_len >= 1024.
int32_t embree_rattle_hist_fused_u32_opt(
    const uint32_t* src_ptr, size_t src_len,
    uint32_t* counts_ptr, size_t counts_len);

// Optimized fused 8-byte u64 histogram: src_len < 2^32, counts_len >= 2048.
int32_t embree_rattle_hist_fused_u64_opt(
    const uint64_t* src_ptr, size_t src_len,
    uint32_t* counts_ptr, size_t counts_len);

// Baseline exclusive prefix sum over 256 buckets: returns 0 on success.
int32_t embree_rattle_prefix_sum_base(
    const uint32_t* counts_ptr, size_t counts_len,
    uint32_t* offsets_ptr, size_t offsets_len,
    uint32_t* total_out_ptr, size_t total_out_len);

// Optimized exclusive prefix sum + single-bucket skip: returns 1 if skip, 0 if active, <0 on error.
int32_t embree_rattle_prefix_skip_opt(
    const uint32_t* counts_ptr, size_t counts_len,
    uint32_t* offsets_ptr, size_t offsets_len,
    uint32_t n);

// Odd-pass ping-pong copy check (returns 1 if copy tmp -> src needed, else 0).
int32_t embree_rattle_needs_copy_u32_opt(uint8_t s0, uint8_t s1, uint8_t s2, uint8_t s3);
int32_t embree_rattle_needs_copy_u64_opt(
    uint8_t s0, uint8_t s1, uint8_t s2, uint8_t s3,
    uint8_t s4, uint8_t s5, uint8_t s6, uint8_t s7);

#ifdef __cplusplus
}
#endif
