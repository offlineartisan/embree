// Direct C++ FFI parity test comparing libembree_rattle.so (base vs opt vs reference)
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "embree_rattle.h"

static uint64_t splitmix64(uint64_t& s) {
  uint64_t z = (s += 0x9e3779b97f4a7c15ULL);
  z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
  z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
  return z ^ (z >> 31);
}

int main() {
  const size_t sizes[] = {0, 1, 2, 17, 1024, 50000};
  uint64_t seed = 0xDEADBEEFCAFEBABEULL;

  for (size_t N : sizes) {
    // u32 parity: 4x base vs 1x fused opt vs prefix skip
    std::vector<uint32_t> src32(N);
    for (size_t i = 0; i < N; ++i) src32[i] = uint32_t(splitmix64(seed) & 0x3FFFFFFFU);

    std::vector<uint32_t> base32(1024, 0xAAAAAAAAU);
    std::vector<uint32_t> opt32(1024, 0xBBBBBBBBU);
    for (size_t p = 0; p < 4; ++p) {
      assert(embree_rattle_hist_pass_u32_base(src32.data(), N, p, base32.data() + p * 256, 256) == 0);
    }
    assert(embree_rattle_hist_fused_u32_opt(src32.data(), N, opt32.data(), 1024) == 0);
    assert(std::memcmp(base32.data(), opt32.data(), 1024 * sizeof(uint32_t)) == 0);

    // prefix sum & skip parity
    for (size_t p = 0; p < 4; ++p) {
      uint32_t off_b[256], off_o[256], total_b = 0;
      assert(embree_rattle_prefix_sum_base(opt32.data() + p * 256, 256, off_b, 256, &total_b, 1) == 0);
      assert(total_b == N);
      int32_t skip = embree_rattle_prefix_skip_opt(opt32.data() + p * 256, 256, off_o, 256, uint32_t(N));
      assert(skip == 0 || skip == 1);
      assert(std::memcmp(off_b, off_o, 256 * sizeof(uint32_t)) == 0);
    }

    // u64 parity: 8x base vs 1x fused opt
    std::vector<uint64_t> src64(N);
    for (size_t i = 0; i < N; ++i) src64[i] = splitmix64(seed);
    std::vector<uint32_t> base64(2048, 0xAAAAAAAAU);
    std::vector<uint32_t> opt64(2048, 0xBBBBBBBBU);
    for (size_t p = 0; p < 8; ++p) {
      assert(embree_rattle_hist_pass_u64_base(src64.data(), N, p, base64.data() + p * 256, 256) == 0);
    }
    assert(embree_rattle_hist_fused_u64_opt(src64.data(), N, opt64.data(), 2048) == 0);
    assert(std::memcmp(base64.data(), opt64.data(), 2048 * sizeof(uint32_t)) == 0);
  }

  // Constant keys must trigger skip == 1 on all 4 passes
  std::vector<uint32_t> constant32(1024, 0x12345678U);
  uint32_t counts[1024], offs[256];
  assert(embree_rattle_hist_fused_u32_opt(constant32.data(), 1024, counts, 1024) == 0);
  for (size_t p = 0; p < 4; ++p) {
    assert(embree_rattle_prefix_skip_opt(counts + p * 256, 256, offs, 256, 1024) == 1);
  }

  // Odd/even copy parity exhaustive over all 16 combinations (u32) and 256 combinations (u64)
  for (int m = 0; m < 16; ++m) {
    int active = 4 - __builtin_popcount(m);
    int r = embree_rattle_needs_copy_u32_opt((m >> 0) & 1, (m >> 1) & 1, (m >> 2) & 1, (m >> 3) & 1);
    assert(r == (active & 1));
  }
  for (int m = 0; m < 256; ++m) {
    int active = 8 - __builtin_popcount(m);
    int r = embree_rattle_needs_copy_u64_opt(
        (m >> 0) & 1, (m >> 1) & 1, (m >> 2) & 1, (m >> 3) & 1,
        (m >> 4) & 1, (m >> 5) & 1, (m >> 6) & 1, (m >> 7) & 1);
    assert(r == (active & 1));
  }

  std::printf("FFI_PARITY_PASS: base == opt across u32/u64 histograms, prefix/skip, and all 16+256 copy-parity cases\n");
  return 0;
}
