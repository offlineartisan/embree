# TARGET_SHEET — `RenderKit/embree`

## 1. Integration & Policy Rules
- **Upstream repo:** `RenderKit/embree` (base branch: `master`, commit `cee974a`).
- **Root license:** Apache-2.0 (`LICENSE.txt`).
- **Target file licenses:**
  - `common/algorithms/parallel_sort.h`: `SPDX-License-Identifier: Apache-2.0`
  - `tutorials/embree_tests/common/algorithms/parallel_sort.cpp`: `SPDX-License-Identifier: Apache-2.0`
- **Copyleft check:** Permissive (`Apache-2.0`). `rattle-opt` may be pushed after `sanitize_rattle_opt.py`.
- **AI policy:** No `CONTRIBUTING.md`, `AGENTS.md`, `CLAUDE.md`, or AI ban found in `README.md`, `SECURITY.md`, `.editorconfig`, or `.github/`.
- **CLA / DCO:** None detected.
- **Formatting:** `.editorconfig` (LF, final newline, spaces, indent_size=2). Match surrounding Embree indentation.
- **PR template:** None in `.github/`.
- **Open overlapping PRs:** None touching `parallel_sort.h` (per scout notes: #670, #669, #664, #640, #639, #624 touch unrelated files).

## 2. Target & Callers
- **Target file:** `common/algorithms/parallel_sort.h` (lines 253–431, `embree::ParallelRadixSort::tbbRadixSort` and helpers).
- **Shipped callers:**
  - `kernels/builders/bvh_builder_morton.h:450` -> `radix_sort_u32(src, tmp, numPrimitives, singleThreadThreshold)` (`BuildPrim`: 8-byte struct, 30-bit Morton codes, `singleThreadThreshold = 1024`).
  - `kernels/builders/primrefgen_presplit.h:327` -> `radix_sort_u32(preSplitItem0.data() + center, preSplitItem1.data() + center, numPrimitivesToSplit, 1024)` (`PresplitItem`: 8-byte struct, small power-of-two `data` in 1..MAX_PRESPLITS).
  - `kernels/common/scene_subdiv_mesh.cpp:473` -> `radix_sort_u64(halfEdges1.data(), halfEdges0.data(), numHalfEdges)` (`KeyHalfEdge`: 16-byte struct, `uint64_t` packed vertex-pair keys + `UINT64_MAX` holes).
  - `common/algorithms/parallel_map.h:56` -> `radix_sort<KeyValue, Key>(...)`
  - `common/algorithms/parallel_set.h:36` -> `radix_sort<T>(...)`
  - `tutorials/embree_tests/common/algorithms/parallel_sort.cpp:34` (note: line 54 tests `uint64_t` twice instead of `uint32_t`).

## 3. Execution Targets, Backends & Compiler Flags
- **Default tasking system:** `TBB` (`EMBREE_TASKING_SYSTEM=TBB`, TBB 2023.2.0 installed); `INTERNAL` also built and verified.
- **Compiler (this host):** GCC 16.2.1 (`c++`), x86-64 Linux, AMD Ryzen 9 7900X3D 12-Core Processor.
- **Shipped Release flags (`common/`):**
  `-std=c++11 -Wall -Wformat -Wformat-security -Wno-class-memaccess -fno-strict-overflow -fno-delete-null-pointer-checks -fwrapv -fsigned-char -fPIE -fPIC -fvisibility=hidden -fvisibility-inlines-hidden -fno-strict-aliasing -fno-tree-vectorize -D_FORTIFY_SOURCE=2 -DNDEBUG -O3 -msse2`
- **Important constraint:** Must stay valid C++11 and portable (no AVX2-only intrinsics in `common/`).
- **Stack budget:** Keep per-thread stack arrays small (u32 histogram: 4 KB, u64 histogram: 8 KB, scatter offset: 1 KB). Audit with `-fstack-usage`.

## 4. Numerical Contract
- **Regime A (Exact integer / permutation / stability):**
  - Strictly preserves exact sorted output element-for-element (including stability of equal keys for `KeyValue` structs).
  - Output MUST always reside in `src` even when an odd number of passes are skipped.
  - Zero ULP/integer drift; exact SHA-256 oracle parity against unmodified `upstream/master`.

## 5. Planned Optimization (Surgical, Single Topic)
1. Fuse per-byte histogram counting into a single read pass over `src` for all 4 (`uint32_t`) or 8 (`uint64_t`) bytes at once (eliminating 3/7 full read passes and barriers).
2. Compute global bucket totals and per-thread exclusive start offsets in one pass per digit (removing the redundant per-thread `total[]` + `offset[]` summation loops inside every thread of `tbbRadixIteration1`).
3. Skip any digit pass where a single bucket holds all `N` elements (copy `tmp -> src` in parallel only if an odd number of passes ran).
4. Extract `(Key)elt` from the already-loaded `elt` in the scatter loop instead of loading `src[i]` twice.
5. Allocate `PASSES * numTasks` counts instead of `MAX_TASKS` (smaller allocation when `numTasks < 64`).
6. Avoid task-scheduler barrier overhead when `numTasks == 1`.

*(No changes to `quicksort_ascending` — keep PR surgical and focused on `ParallelRadixSort`.)*
