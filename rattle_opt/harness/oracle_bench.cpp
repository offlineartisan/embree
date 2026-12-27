// Oracle checksum & benchmark harness for embree::ParallelRadixSort
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "common/algorithms/parallel_sort.h"
#include "common/tasking/taskscheduler.h"

#if defined(TASKING_TBB)
#include <tbb/global_control.h>
#endif

using namespace embree;

// Simple FNV-1a 64-bit digest (fast, deterministic, order-sensitive)
static uint64_t fnv1a_bytes(const void* data, size_t nbytes, uint64_t h = 14695981039346656037ULL) {
  const uint8_t* p = static_cast<const uint8_t*>(data);
  for (size_t i = 0; i < nbytes; ++i) {
    h ^= p[i];
    h *= 1099511628211ULL;
  }
  return h;
}

static uint64_t splitmix64(uint64_t& state) {
  uint64_t z = (state += 0x9e3779b97f4a7c15ULL);
  z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
  z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
  return z ^ (z >> 31);
}

struct __aligned(8) BuildPrimLike {
  uint32_t code;
  uint32_t index;
  __forceinline operator uint32_t() const { return code; }
  __forceinline bool operator<(const BuildPrimLike& o) const { return code < o.code; }
};

struct KeyHalfEdgeLike {
  uint64_t key;
  uint64_t payload;
  __forceinline operator uint64_t() const { return key; }
  __forceinline bool operator<(const KeyHalfEdgeLike& o) const { return key < o.key; }
};

template<typename Ty, typename Key>
static bool is_sorted_and_stable(const std::vector<Ty>& orig, const std::vector<Ty>& sorted) {
  if (orig.size() != sorted.size()) return false;
  for (size_t i = 1; i < sorted.size(); ++i) {
    if ((Key)sorted[i - 1] > (Key)sorted[i]) return false;
  }
  return true;
}

template<typename Ty, typename Key>
static void fill_pattern(std::vector<Ty>& v, const std::string& pat, uint64_t seed);

template<>
void fill_pattern<uint32_t, uint32_t>(std::vector<uint32_t>& v, const std::string& pat, uint64_t seed) {
  for (size_t i = 0; i < v.size(); ++i) {
    uint64_t r = splitmix64(seed);
    if (pat == "morton30") v[i] = uint32_t(r & 0x3FFFFFFFU);
    else if (pat == "rand_full") v[i] = uint32_t(r);
    else if (pat == "const") v[i] = 0x12345678U;
    else if (pat == "skew_24bit") v[i] = uint32_t(0xAA000000U | (r & 0x00FFFFFFU));
    else if (pat == "skew_16bit") v[i] = uint32_t(0xDEAD0000U | (r & 0x0000FFFFU));
    else if (pat == "skew_8bit") v[i] = uint32_t(0x12345600U | (r & 0xFFU));
    else if (pat == "presplit") {
      // Powers of 2 in {2, 4, 8, 16, 32, 64}
      v[i] = 1U << (1 + (r % 6));
    }
    else if (pat == "morton20") v[i] = uint32_t(r & 0x000FFFFFU);
    else std::abort();
  }
}

template<>
void fill_pattern<BuildPrimLike, uint32_t>(std::vector<BuildPrimLike>& v, const std::string& pat, uint64_t seed) {
  for (size_t i = 0; i < v.size(); ++i) {
    uint64_t r = splitmix64(seed);
    uint32_t k = 0;
    if (pat == "morton30") k = uint32_t(r & 0x3FFFFFFFU);
    else if (pat == "rand_full") k = uint32_t(r);
    else if (pat == "const") k = 0x12345678U;
    else if (pat == "skew_24bit") k = uint32_t(0xAA000000U | (r & 0x00FFFFFFU));
    else if (pat == "skew_16bit") k = uint32_t(0xDEAD0000U | (r & 0x0000FFFFU));
    else if (pat == "presplit") k = 1U << (1 + (r % 6));
    else if (pat == "dup_keys") k = uint32_t((r & 0xF000U) | (r & 0x000FU));
    else std::abort();
    v[i].code = k;
    v[i].index = uint32_t(i);
  }
}

template<>
void fill_pattern<uint64_t, uint64_t>(std::vector<uint64_t>& v, const std::string& pat, uint64_t seed) {
  for (size_t i = 0; i < v.size(); ++i) {
    uint64_t r = splitmix64(seed);
    if (pat == "rand_full") v[i] = r;
    else if (pat == "u64_40bit") v[i] = r & 0x000000FFFFFFFFFFULL;
    else if (pat == "u64_32bit") v[i] = r & 0x00000000FFFFFFFFULL;
    else if (pat == "u64_24bit") v[i] = 0xABCD123456000000ULL | (r & 0x00FFFFFFULL);
    else if (pat == "const") v[i] = 0xCAFEBABEDEADBEEFULL;
    else if (pat == "halfedge") v[i] = (r & 0xFF) == 0 ? UINT64_MAX : (r & 0x0000FFFFFFFFFFFFULL);
    else std::abort();
  }
}

template<>
void fill_pattern<KeyHalfEdgeLike, uint64_t>(std::vector<KeyHalfEdgeLike>& v, const std::string& pat, uint64_t seed) {
  for (size_t i = 0; i < v.size(); ++i) {
    uint64_t r = splitmix64(seed);
    uint64_t k = 0;
    if (pat == "rand_full") k = r;
    else if (pat == "u64_40bit") k = r & 0x000000FFFFFFFFFFULL;
    else if (pat == "u64_24bit") k = 0xABCD123456000000ULL | (r & 0x00FFFFFFULL);
    else if (pat == "const") k = 0xCAFEBABEDEADBEEFULL;
    else if (pat == "halfedge") k = (r & 0xFF) == 0 ? UINT64_MAX : (r & 0x0000FFFFFFFFFFFFULL);
    else if (pat == "dup_keys") k = (r & 0x000000FF000000FFULL);
    else std::abort();
    v[i].key = k;
    v[i].payload = uint64_t(i);
  }
}

template<typename Ty, typename Key>
static void run_case(const char* label, const std::string& pat, size_t N, size_t blockSize, int warmup, int rounds) {
  std::vector<Ty> orig(N);
  std::vector<Ty> src(N);
  std::vector<Ty> tmp(N);
  fill_pattern<Ty, Key>(orig, pat, 0x123456789ABCDEF0ULL ^ (N * 1315423911ULL));

  // Verify correctness and compute digest
  src = orig;
  std::memset(tmp.data(), 0xCD, N * sizeof(Ty));
  radix_sort<Ty, Key>(src.data(), tmp.data(), N, blockSize);

  bool ok = is_sorted_and_stable<Ty, Key>(orig, src);
  uint64_t digest = fnv1a_bytes(src.data(), N * sizeof(Ty));

  // Check stability explicitly for structs carrying index in payload/index
  if (rounds == 0) {
    std::printf("ORACLE %-18s %-12s N=%-8zu bs=%-5zu ok=%d digest=%016llx\n",
                label, pat.c_str(), N, blockSize, ok ? 1 : 0, (unsigned long long)digest);
    if (!ok) std::exit(1);
    return;
  }

  for (int i = 0; i < warmup; ++i) {
    src = orig;
    radix_sort<Ty, Key>(src.data(), tmp.data(), N, blockSize);
  }

  std::vector<double> times_ms;
  times_ms.reserve(rounds);
  for (int i = 0; i < rounds; ++i) {
    std::memcpy(src.data(), orig.data(), N * sizeof(Ty));
    auto t0 = std::chrono::steady_clock::now();
    radix_sort<Ty, Key>(src.data(), tmp.data(), N, blockSize);
    auto t1 = std::chrono::steady_clock::now();
    double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    times_ms.push_back(ms);
  }
  std::sort(times_ms.begin(), times_ms.end());
  double med = times_ms[times_ms.size() / 2];
  double mn = times_ms.front();
  std::printf("BENCH  %-18s %-12s N=%-8zu bs=%-5zu ok=%d digest=%016llx median_ms=%.4f min_ms=%.4f\n",
              label, pat.c_str(), N, blockSize, ok ? 1 : 0, (unsigned long long)digest, med, mn);
  if (!ok) std::exit(1);
}

static bool check_stability_u32(size_t N, size_t blockSize) {
  std::vector<BuildPrimLike> orig(N), src(N), tmp(N);
  fill_pattern<BuildPrimLike, uint32_t>(orig, "dup_keys", 42);
  src = orig;
  radix_sort_u32(src.data(), tmp.data(), N, blockSize);
  for (size_t i = 1; i < N; ++i) {
    if (src[i - 1].code > src[i].code) return false;
    if (src[i - 1].code == src[i].code && src[i - 1].index >= src[i].index) return false;
  }
  return true;
}

static bool check_stability_u64(size_t N, size_t blockSize) {
  std::vector<KeyHalfEdgeLike> orig(N), src(N), tmp(N);
  fill_pattern<KeyHalfEdgeLike, uint64_t>(orig, "dup_keys", 99);
  src = orig;
  radix_sort_u64(src.data(), tmp.data(), N, blockSize);
  for (size_t i = 1; i < N; ++i) {
    if (src[i - 1].key > src[i].key) return false;
    if (src[i - 1].key == src[i].key && src[i - 1].payload >= src[i].payload) return false;
  }
  return true;
}

int main(int argc, char** argv) {
  std::string mode = (argc > 1) ? argv[1] : "oracle";
  int numThreads = (argc > 2) ? std::atoi(argv[2]) : 1;

#if defined(TASKING_INTERNAL) && !defined(TASKING_TBB)
  TaskScheduler::create(numThreads, false, false);
#elif defined(TASKING_TBB)
  tbb::global_control gc(tbb::global_control::max_allowed_parallelism, numThreads);
#endif

  if (mode == "oracle") {
    const size_t sizes[] = {0, 1, 2, 17, 1024, 100000};
    const size_t bss[] = {1, 16, 1024, 8192};
    for (size_t bs : bss) {
      for (size_t N : sizes) {
        if (N > 1024 && bs < 1024) continue;
        run_case<uint32_t, uint32_t>("u32", "morton30", N, bs, 0, 0);
        run_case<uint32_t, uint32_t>("u32", "rand_full", N, bs, 0, 0);
        run_case<uint32_t, uint32_t>("u32", "const", N, bs, 0, 0);
        run_case<uint32_t, uint32_t>("u32", "skew_24bit", N, bs, 0, 0);
        run_case<uint32_t, uint32_t>("u32", "skew_16bit", N, bs, 0, 0);
        run_case<uint32_t, uint32_t>("u32", "skew_8bit", N, bs, 0, 0);
        run_case<uint32_t, uint32_t>("u32", "presplit", N, bs, 0, 0);
        run_case<BuildPrimLike, uint32_t>("BuildPrim", "morton30", N, bs, 0, 0);
        run_case<BuildPrimLike, uint32_t>("BuildPrim", "skew_24bit", N, bs, 0, 0);
        run_case<BuildPrimLike, uint32_t>("BuildPrim", "const", N, bs, 0, 0);
        run_case<uint64_t, uint64_t>("u64", "rand_full", N, bs, 0, 0);
        run_case<uint64_t, uint64_t>("u64", "u64_40bit", N, bs, 0, 0);
        run_case<uint64_t, uint64_t>("u64", "u64_32bit", N, bs, 0, 0);
        run_case<uint64_t, uint64_t>("u64", "u64_24bit", N, bs, 0, 0);
        run_case<uint64_t, uint64_t>("u64", "const", N, bs, 0, 0);
        run_case<uint64_t, uint64_t>("u64", "halfedge", N, bs, 0, 0);
        run_case<KeyHalfEdgeLike, uint64_t>("KeyHalfEdge", "halfedge", N, bs, 0, 0);
        run_case<KeyHalfEdgeLike, uint64_t>("KeyHalfEdge", "u64_24bit", N, bs, 0, 0);
        run_case<KeyHalfEdgeLike, uint64_t>("KeyHalfEdge", "const", N, bs, 0, 0);
      }
    }
    // Stability checks (only guaranteed by radix sort, not std::sort fallback)
    bool st32 = check_stability_u32(10000, 1024);
    bool st64 = check_stability_u64(10000, 1024);
    std::printf("STABILITY u32=%d u64=%d\n", st32 ? 1 : 0, st64 ? 1 : 0);
    if (!st32 || !st64) return 1;
    // Also 1M oracle
    run_case<uint32_t, uint32_t>("u32", "morton30", 1000000, 1024, 0, 0);
    run_case<BuildPrimLike, uint32_t>("BuildPrim", "morton30", 1000000, 1024, 0, 0);
    run_case<uint64_t, uint64_t>("u64", "rand_full", 1000000, 8192, 0, 0);
    run_case<KeyHalfEdgeLike, uint64_t>("KeyHalfEdge", "halfedge", 1000000, 8192, 0, 0);
  } else if (mode == "bench") {
    const int warmup = 5;
    const int rounds = 25;
    const size_t N = 1000000;
    run_case<BuildPrimLike, uint32_t>("BuildPrim", "morton30", N, 1024, warmup, rounds);
    run_case<BuildPrimLike, uint32_t>("BuildPrim", "rand_full", N, 1024, warmup, rounds);
    run_case<BuildPrimLike, uint32_t>("BuildPrim", "skew_24bit", N, 1024, warmup, rounds);
    run_case<BuildPrimLike, uint32_t>("BuildPrim", "skew_16bit", N, 1024, warmup, rounds);
    run_case<BuildPrimLike, uint32_t>("BuildPrim", "const", N, 1024, warmup, rounds);
    run_case<BuildPrimLike, uint32_t>("BuildPrim", "presplit", N, 1024, warmup, rounds);
    run_case<uint32_t, uint32_t>("u32", "morton30", N, 1024, warmup, rounds);
    run_case<uint32_t, uint32_t>("u32", "rand_full", N, 1024, warmup, rounds);
    run_case<uint32_t, uint32_t>("u32", "const", N, 1024, warmup, rounds);
    run_case<uint64_t, uint64_t>("u64", "rand_full", N, 8192, warmup, rounds);
    run_case<uint64_t, uint64_t>("u64", "u64_40bit", N, 8192, warmup, rounds);
    run_case<uint64_t, uint64_t>("u64", "u64_24bit", N, 8192, warmup, rounds);
    run_case<uint64_t, uint64_t>("u64", "const", N, 8192, warmup, rounds);
    run_case<KeyHalfEdgeLike, uint64_t>("KeyHalfEdge", "halfedge", N, 8192, warmup, rounds);
    run_case<KeyHalfEdgeLike, uint64_t>("KeyHalfEdge", "u64_24bit", N, 8192, warmup, rounds);
  }

#if defined(TASKING_INTERNAL) && !defined(TASKING_TBB)
  TaskScheduler::destroy();
#endif
  return 0;
}
