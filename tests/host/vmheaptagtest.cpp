// SPDX-License-Identifier: GPL-3.0-or-later

// Heap-tagged reservations that cannot fit the iOS heap window, on a macOS guest.
// malloc cages reserve their heap with a heap VM tag (VM_MEMORY_TCMALLOC = 53) and a fixed
// alignment: Bun's MarkedBlockCage asks for 64 MiB at 32 GiB alignment and halves the size,
// never the alignment. [kHeapRangeLo, kHeapRangeHi) is 10 GiB, so it holds no 32 GiB-aligned
// address and every attempt returned KERN_NO_SPACE on a macOS guest; Claude Code could not
// start (issue #4975). The heap window is an iOS construct, so on macOS a heap-tagged request
// that cannot fit it falls back to the macOS ranges, exactly as a non-heap request already
// does, while a request that does fit stays in the heap window.
//   scripts/test-host.sh
#include <sys/mman.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

#include "../../kernel/identity.h"
#include "../../kernel/log.h"
#include "../../kernel/memobj.h"
#include "../../kernel/vm.h"

static bool g_test_mac = true;

namespace idroid {

uint32_t g_log_mask = 0;
void logf(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vfprintf(stderr, fmt, ap);
  va_end(ap);
  fputc('\n', stderr);
}
[[noreturn]] void fatal(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vfprintf(stderr, fmt, ap);
  va_end(ap);
  fputc('\n', stderr);
  abort();
}

namespace identity {
bool mac() { return g_test_mac; }
}  // namespace identity

namespace memobj {
bool prepare_write(uint64_t, uint64_t) { return false; }
void forget_region(uint64_t, uint64_t) {}
void note_fresh(uint64_t, uint64_t) {}
void on_unmap(uint64_t, uint64_t) {}
void on_protect(uint64_t, uint64_t, int) {}
void reset_local() {}
bool region(uint64_t, Region*) { return false; }
}  // namespace memobj

}  // namespace idroid

using namespace idroid;

static int failures;

static void check(bool ok, const char* what) {
  printf("%s %s\n", ok ? "ok" : "FAIL", what);
  if (!ok) ++failures;
}

static constexpr uint32_t kAnywhere = 0x1;
static constexpr uint32_t kTagMalloc = 53u << 24;   // VM_MEMORY_TCMALLOC
static constexpr uint64_t kAlign32G = 1ull << 35;   // Bun's cage alignment
static constexpr uint64_t kCageSize = 64ull << 20;  // the size Bun falls back to

// An iOS guest keeps the restriction: the same tag and alignment have nowhere to go, and the
// request is still refused rather than placed outside the heap window.
static void test_ios_refuses_aligned_heap_tag() {
  g_test_mac = false;  // the iOS path, with no range above the heap window
  uint64_t addr = 0;
  int kr = vm::map_anon(&addr, kCageSize, kAlign32G - 1, kAnywhere | kTagMalloc,
                        PROT_READ | PROT_WRITE);
  g_test_mac = true;
  check(kr == 3, "an iOS guest still refuses a heap tag at 32 GiB alignment (KERN_NO_SPACE)");
}

// The request Bun makes: 64 MiB, 32 GiB alignment, tag 53. It must be placed, not refused.
static void test_aligned_heap_tag_falls_back_on_mac() {
  uint64_t addr = 0;
  int kr = vm::map_anon(&addr, kCageSize, kAlign32G - 1, kAnywhere | kTagMalloc,
                        PROT_READ | PROT_WRITE);
  check(kr == 0, "a 64 MiB heap-tagged reservation at 32 GiB alignment is placed on macOS");
  if (kr != 0) return;
  check(addr % kAlign32G == 0, "and it lands on a 32 GiB boundary");
  check(vm::in_guest(addr) && vm::range_in_guest(addr, kCageSize), "and inside the guest");
  vm::deallocate(addr, kCageSize);
}

// The same tag with no alignment and a size that fits: the heap window still takes it, so the
// iOS layout is unchanged for every request that can use it.
static void test_unaligned_heap_tag_stays_in_heap_window() {
  uint64_t addr = 0;
  int kr = vm::map_anon(&addr, 2 * vm::kPage, 0, kAnywhere | kTagMalloc, PROT_READ | PROT_WRITE);
  check(kr == 0, "a small heap-tagged reservation is placed");
  if (kr != 0) return;
  check(addr >= vm::kHeapRangeLo && addr < vm::kHeapRangeHi,
        "and stays in the heap window [kHeapRangeLo, kHeapRangeHi)");
  vm::deallocate(addr, 2 * vm::kPage);
}

// A heap-tagged reservation larger than the window cannot fit it either.
static void test_oversized_heap_tag_falls_back_on_mac() {
  constexpr uint64_t kBig = 12ull << 30;  // 12 GiB, above the 10 GiB window
  uint64_t addr = 0;
  int kr = vm::map_anon(&addr, kBig, 0, kAnywhere | kTagMalloc, PROT_NONE);
  check(kr == 0, "a heap-tagged reservation larger than the heap window is placed on macOS");
  if (kr == 0) {
    check(vm::in_guest(addr) && vm::range_in_guest(addr, kBig), "and inside the guest");
    vm::deallocate(addr, kBig);
  }
}

// The macOS non-heap path must keep working: the fallback is shared, not replaced.
static void test_non_heap_aligned_reservation_on_mac() {
  uint64_t addr = 0;
  int kr = vm::map_anon(&addr, kCageSize, kAlign32G - 1, kAnywhere, PROT_READ | PROT_WRITE);
  check(kr == 0, "a non-heap 32 GiB-aligned reservation is placed on macOS");
  if (kr == 0) {
    check(addr % kAlign32G == 0, "and lands on a 32 GiB boundary");
    vm::deallocate(addr, kCageSize);
  }
}

int main() {
  setvbuf(stdout, nullptr, _IONBF, 0);
  vm::reserve_all();
  test_ios_refuses_aligned_heap_tag();
  test_aligned_heap_tag_falls_back_on_mac();
  test_unaligned_heap_tag_stays_in_heap_window();
  test_oversized_heap_tag_falls_back_on_mac();
  test_non_heap_aligned_reservation_on_mac();
  printf("%s\n", failures ? "FAIL" : "done");
  return failures ? 1 : 0;
}
