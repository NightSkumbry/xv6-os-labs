#include "kernel/types.h"
#include "kernel/stat.h"
#include "kernel/fcntl.h"
#include "kernel/param.h"
#include "kernel/memlayout.h"
#include "kernel/riscv.h"
#include "user/user.h"

static void
fail(const char *name, const char *msg)
{
  printf("FAIL [%s]: %s\n", name, msg);
  exit(1);
}

static int
is_swapped_va(uint64 va)
{
  uint64 pte = pgpte((void *)va, 0);
  return (pte & PTE_V) == 0 && (pte & PTE_SWAP) != 0;
}

static int
start_balloon(const char *name, int keep_ram_pages, int reserve_swap_slots)
{
  int pfd[2];
  if (pipe(pfd) < 0)
    fail(name, "pipe failed");

  int pid = fork();
  if (pid < 0)
    fail(name, "fork balloon failed");

  if (pid == 0) {
    close(pfd[0]);
    if (swap_balloon(keep_ram_pages, reserve_swap_slots) < 0) {
      write(pfd[1], "E", 1);
      close(pfd[1]);
      exit(1);
    }
    write(pfd[1], "R", 1);
    close(pfd[1]);
    for (;;)
      pause(10);
  }

  close(pfd[1]);
  char ch = 0;
  if (read(pfd[0], &ch, 1) != 1 || ch != 'R') {
    close(pfd[0]);
    kill(pid);
    wait(0);
    fail(name, "balloon setup failed");
  }
  close(pfd[0]);
  return pid;
}

static void
stop_balloon(int pid)
{
  int st = 0;
  kill(pid);
  wait(&st);
}

// Allocate npages strictly as 4KB pages (step < SUPERPGSIZE avoids superalloc).
static uint64
alloc_4k_pages(const char *name, int npages)
{
  uint64 base = (uint64)sbrk(0);
  for (int i = 0; i < npages; i++) {
    if (sbrk(PGSIZE) == SBRK_ERROR)
      fail(name, "sbrk(PGSIZE) failed");
  }
  return base;
}

static void
run_in_child(const char *name, void (*fn)(void))
{
  int pid = fork();
  if (pid < 0)
    fail(name, "fork failed");
  if (pid == 0) {
    fn();
    exit(0);
  }
  int st = -1;
  wait(&st);
  if (st != 0)
    fail(name, "child exited with error");
  printf("OK [%s]\n", name);
}

// Isolated 4KB-aligned functions for code-swapping and Clock tests.
__attribute__((noinline, aligned(4096)))
static int
cold_code_fn1(int x)
{
  return x * 3 + 7;
}

__attribute__((noinline, aligned(4096)))
static int
cold_code_fn2(int x)
{
  return (x ^ 0x5a5a) + 19;
}

__attribute__((noinline, aligned(4096)))
static int
code_pad_sentinel(int x)
{
  return x + 1;
}

// 1. Check swap_stats & invalid argument handling.
static void
test_stats_sanity(void)
{
  const char *name = "stats_sanity";
  if (swap_stats(99) != (uint64)-1)
    fail(name, "swap_stats(99) should fail");
  if (swap_balloon(-1, 0) >= 0 || swap_balloon(0, -1) >= 0)
    fail(name, "negative args to swap_balloon should fail");

  uint64 ram = swap_stats(0);
  uint64 swp = swap_stats(1);
  if (ram == 0)
    fail(name, "expected non-zero free RAM");
  if (swp != SWAP_SLOTS)
    fail(name, "expected all swap slots free initially");
  printf("OK [%s]\n", name);
}

// 2. Overcommit RAM, verify PTE_SWAP, reverse-read (scause 13), rewrite (scause 15), forward-read.
static void
do_overcommit(void)
{
  const char *name = "overcommit";
  int bpid = start_balloon(name, 512, 0);

  int npages = 1024; // 4 MB > 2 MB free RAM left by balloon
  uint64 base = alloc_4k_pages(name, npages);
  uint64 pid = (uint64)getpid();

  for (int i = 0; i < npages; i++) {
    volatile uint64 *p = (volatile uint64 *)(base + (uint64)i * PGSIZE);
    p[0] = (pid << 20) ^ (uint64)i;
    p[PGSIZE / sizeof(uint64) - 1] = ((pid << 20) ^ (uint64)i) + 0x12345ULL;
  }

  int swapped = 0;
  for (int i = 0; i < npages; i++) {
    if (is_swapped_va(base + (uint64)i * PGSIZE))
      swapped++;
  }
  if (swapped == 0)
    fail(name, "expected at least some pages to have PTE_SWAP");

  // Reverse pass: triggers swap_in on pages evicted at the start.
  for (int i = npages - 1; i >= 0; i--) {
    volatile uint64 *p = (volatile uint64 *)(base + (uint64)i * PGSIZE);
    uint64 expect0 = (pid << 20) ^ (uint64)i;
    uint64 expect1 = expect0 + 0x12345ULL;
    if (p[0] != expect0 || p[PGSIZE / sizeof(uint64) - 1] != expect1)
      fail(name, "reverse read mismatch");
    // Write fault (scause 15) / modification check.
    p[1] = expect0 ^ 0xabcdefULL;
  }

  // Forward verification pass.
  for (int i = 0; i < npages; i++) {
    volatile uint64 *p = (volatile uint64 *)(base + (uint64)i * PGSIZE);
    uint64 expect0 = (pid << 20) ^ (uint64)i;
    if (p[0] != expect0 || p[1] != (expect0 ^ 0xabcdefULL))
      fail(name, "forward read mismatch after write");
  }

  stop_balloon(bpid);
}

// 3. Clock priority: hot (PTE_A=1) data stays in RAM longer than cold data.
static void
do_clock_priority(void)
{
  const char *name = "clock_priority";
  int bpid = start_balloon(name, 360, 0);

  int cold_n = 128;
  int hot_n = 128;
  int press_n = 280;

  uint64 cold_va = alloc_4k_pages(name, cold_n);
  uint64 hot_va = alloc_4k_pages(name, hot_n);

  for (int i = 0; i < cold_n; i++) {
    volatile uint64 *p = (volatile uint64 *)(cold_va + (uint64)i * PGSIZE);
    *p = 0x100000ULL + (uint64)i;
  }
  for (int i = 0; i < hot_n; i++) {
    volatile uint64 *p = (volatile uint64 *)(hot_va + (uint64)i * PGSIZE);
    *p = 0x200000ULL + (uint64)i;
  }

  uint64 press_va = alloc_4k_pages(name, press_n);
  for (int i = 0; i < press_n; i++) {
    // Keep touching hot pages periodically during pressure growth.
    if ((i % 32) == 0) {
      for (int h = 0; h < hot_n; h++) {
        volatile uint64 *hp = (volatile uint64 *)(hot_va + (uint64)h * PGSIZE);
        if (*hp != 0x200000ULL + (uint64)h)
          fail(name, "hot page corrupted");
      }
    }
    volatile uint64 *pp = (volatile uint64 *)(press_va + (uint64)i * PGSIZE);
    *pp = 0x300000ULL + (uint64)i;
  }

  int cold_swapped = 0;
  int hot_swapped = 0;
  for (int i = 0; i < cold_n; i++) {
    if (is_swapped_va(cold_va + (uint64)i * PGSIZE))
      cold_swapped++;
  }
  for (int i = 0; i < hot_n; i++) {
    if (is_swapped_va(hot_va + (uint64)i * PGSIZE))
      hot_swapped++;
  }

  if (cold_swapped == 0)
    fail(name, "expected cold pages to be evicted");
  if (cold_swapped <= hot_swapped)
    fail(name, "expected more cold pages evicted than hot pages");

  // Verify data integrity across all three regions.
  for (int i = 0; i < cold_n; i++) {
    volatile uint64 *p = (volatile uint64 *)(cold_va + (uint64)i * PGSIZE);
    if (*p != 0x100000ULL + (uint64)i)
      fail(name, "cold data mismatch");
  }
  for (int i = 0; i < hot_n; i++) {
    volatile uint64 *p = (volatile uint64 *)(hot_va + (uint64)i * PGSIZE);
    if (*p != 0x200000ULL + (uint64)i)
      fail(name, "hot data mismatch");
  }
  for (int i = 0; i < press_n; i++) {
    volatile uint64 *p = (volatile uint64 *)(press_va + (uint64)i * PGSIZE);
    if (*p != 0x300000ULL + (uint64)i)
      fail(name, "pressure data mismatch");
  }

  stop_balloon(bpid);
}

// Helper to sweep pressure pages until target VA becomes PTE_SWAP.
static void
evict_va(const char *name, uint64 target_va, uint64 press_va, int press_n)
{
  for (int round = 0; round < 6 && !is_swapped_va(target_va); round++) {
    for (int i = 0; i < press_n; i++) {
      volatile uint64 *p = (volatile uint64 *)(press_va + (uint64)i * PGSIZE);
      *p = *p + 1;
    }
  }
  if (!is_swapped_va(target_va))
    fail(name, "failed to evict target VA to swap");
}

// 4. Transparent kernel copyin/copyout/copyinstr via pipe and exec on PTE_SWAP pages.
static void
do_swap_syscalls(void)
{
  const char *name = "swap_syscalls";
  int bpid = start_balloon(name, 256, 0);

  uint64 buf_in = alloc_4k_pages(name, 4);
  uint64 buf_out = alloc_4k_pages(name, 4);
  uint64 path_page = alloc_4k_pages(name, 1);

  for (int i = 0; i < 4 * PGSIZE; i++) {
    ((char *)buf_in)[i] = (char)((i * 13 + 7) & 0xff);
    ((char *)buf_out)[i] = 0;
  }
  strcpy((char *)path_page, "/echo");

  int press_n = 320;
  uint64 press_va = alloc_4k_pages(name, press_n);
  for (int i = 0; i < press_n; i++)
    *(volatile uint64 *)(press_va + (uint64)i * PGSIZE) = i;

  evict_va(name, buf_in, press_va, press_n);
  evict_va(name, buf_out, press_va, press_n);
  evict_va(name, path_page, press_va, press_n);

  int pfd[2];
  if (pipe(pfd) < 0)
    fail(name, "pipe failed");

  int pid = fork();
  if (pid < 0)
    fail(name, "fork writer failed");
  if (pid == 0) {
    close(pfd[0]);
    // copyin from swapped-out buf_in
    for (int off = 0; off < 4 * PGSIZE; off += 512) {
      if (write(pfd[1], (char *)buf_in + off, 512) != 512)
        exit(1);
    }
    close(pfd[1]);
    exit(0);
  }

  close(pfd[1]);
  int got = 0;
  // copyout into swapped-out buf_out
  while (got < 4 * PGSIZE) {
    int n = read(pfd[0], (char *)buf_out + got, 4 * PGSIZE - got);
    if (n <= 0)
      fail(name, "short pipe read");
    got += n;
  }
  close(pfd[0]);

  int st = -1;
  wait(&st);
  if (st != 0)
    fail(name, "pipe writer failed");

  for (int i = 0; i < 4 * PGSIZE; i++) {
    if (((char *)buf_out)[i] != (char)((i * 13 + 7) & 0xff))
      fail(name, "pipe swap copyin/copyout mismatch");
  }

  // Test copyinstr via exec() on a swapped-out path string page.
  evict_va(name, path_page, press_va, press_n);
  int epfd[2];
  if (pipe(epfd) < 0)
    fail(name, "exec pipe failed");

  int epid = fork();
  if (epid < 0)
    fail(name, "fork exec failed");
  if (epid == 0) {
    close(epfd[0]);
    close(1);
    dup(epfd[1]);
    close(epfd[1]);
    char *argv[] = {(char *)path_page, "swap_exec_ok", 0};
    exec((char *)path_page, argv);
    exit(1);
  }

  close(epfd[1]);
  char out[32];
  int r = read(epfd[0], out, sizeof(out) - 1);
  close(epfd[0]);
  wait(&st);
  if (st != 0 || r <= 0)
    fail(name, "exec on swapped path failed");
  out[r] = 0;
  if (strcmp(out, "swap_exec_ok\n") != 0)
    fail(name, "unexpected exec output");

  stop_balloon(bpid);
}

// 5. Evict executable (PTE_X) code page and execute it (scause 12 + icache_fence).
static void
do_swap_code(void)
{
  const char *name = "swap_code";
  if (cold_code_fn1(10) != 37 || cold_code_fn2(10) != (10 ^ 0x5a5a) + 19 ||
      code_pad_sentinel(1) != 2) {
    fail(name, "pre-check failed");
  }

  int bpid = start_balloon(name, 8, 0);

  // Allocate one page at a time and refresh PTE_A only on pages currently in
  // RAM (!is_swapped_va causes no faults/swap_ins), so Pass 0 finds no cold
  // !PTE_X victims and Pass 1 sweeps coremap to evict cold_code_fn1.
  uint64 fn1_va = PGROUNDDOWN((uint64)cold_code_fn1);
  uint64 hot_base = (uint64)sbrk(0);
  for (int k = 0; k < 256 && !is_swapped_va(fn1_va); k++) {
    uint64 p = (uint64)sbrk(PGSIZE);
    if (p == (uint64)SBRK_ERROR)
      fail(name, "sbrk(PGSIZE) failed");
    *(volatile uint64 *)p = (uint64)k;
    for (int j = 0; j <= k; j++) {
      uint64 vj = hot_base + (uint64)j * PGSIZE;
      if (!is_swapped_va(vj))
        *(volatile uint64 *)vj += 1;
    }
  }

  if (!is_swapped_va(fn1_va))
    fail(name, "code page not in PTE_SWAP");

  // Call swapped-out code page -> scause 12 -> swap_in + icache_fence.
  int res1 = cold_code_fn1(42);
  int res2 = cold_code_fn2(123);
  if (res1 != 42 * 3 + 7 || res2 != ((123 ^ 0x5a5a) + 19))
    fail(name, "swapped code returned wrong value");

  stop_balloon(bpid);
}

// 6. Fork with PTE_SWAP and PTE_V pages, memory isolation, zero leaks.
static void
do_fork_and_leaks(void)
{
  const char *name = "fork_and_leaks";
  int bpid = start_balloon(name, 300, 0);

  int npages = 384;
  uint64 base = alloc_4k_pages(name, npages);
  for (int i = 0; i < npages; i++) {
    volatile uint64 *p = (volatile uint64 *)(base + (uint64)i * PGSIZE);
    p[0] = (uint64)i ^ 0xdeadbeefcafebabeULL;
  }

  int swapped = 0;
  for (int i = 0; i < npages; i++) {
    if (is_swapped_va(base + (uint64)i * PGSIZE))
      swapped++;
  }
  if (swapped == 0)
    fail(name, "expected swapped pages before fork");

  int pid = fork();
  if (pid < 0)
    fail(name, "fork failed");

  if (pid == 0) {
    for (int i = 0; i < npages; i++) {
      volatile uint64 *p = (volatile uint64 *)(base + (uint64)i * PGSIZE);
      if (p[0] != ((uint64)i ^ 0xdeadbeefcafebabeULL))
        exit(1);
      p[0] = ~(uint64)i;
    }
    for (int i = npages - 1; i >= 0; i--) {
      volatile uint64 *p = (volatile uint64 *)(base + (uint64)i * PGSIZE);
      if (p[0] != ~(uint64)i)
        exit(2);
    }
    exit(0);
  }

  int st = -1;
  wait(&st);
  if (st != 0)
    fail(name, "fork child failed verification");

  // Parent's pages must still hold the original pattern.
  for (int i = 0; i < npages; i++) {
    volatile uint64 *p = (volatile uint64 *)(base + (uint64)i * PGSIZE);
    if (p[0] != ((uint64)i ^ 0xdeadbeefcafebabeULL))
      fail(name, "parent page mutated by child");
  }

  stop_balloon(bpid);
}

// 7. Lazy allocation (sbrklazy) mixed with swap_out / swap_in.
static void
do_lazy_and_swap(void)
{
  const char *name = "lazy_and_swap";
  int bpid = start_balloon(name, 280, 0);

  int total_n = 480;
  int touched_n = 384;
  uint64 base = (uint64)sbrklazy(total_n * PGSIZE);
  if ((void *)base == SBRK_ERROR)
    fail(name, "sbrklazy failed");

  for (int i = 0; i < touched_n; i++) {
    volatile uint64 *p = (volatile uint64 *)(base + (uint64)i * PGSIZE);
    p[0] = 0x77770000ULL + (uint64)i;
  }

  int swapped = 0;
  for (int i = 0; i < touched_n; i++) {
    if (is_swapped_va(base + (uint64)i * PGSIZE))
      swapped++;
  }
  if (swapped == 0)
    fail(name, "expected lazy touched pages to swap out");

  // Untouched tail must still fault in cleanly as zero.
  for (int i = touched_n; i < total_n; i++) {
    volatile uint64 *p = (volatile uint64 *)(base + (uint64)i * PGSIZE);
    if (p[0] != 0)
      fail(name, "untouched lazy page non-zero");
  }

  // Previously touched (and swapped) pages must keep their pattern.
  for (int i = 0; i < touched_n; i++) {
    volatile uint64 *p = (volatile uint64 *)(base + (uint64)i * PGSIZE);
    if (p[0] != 0x77770000ULL + (uint64)i)
      fail(name, "swapped lazy page overwritten with zeros");
  }

  stop_balloon(bpid);
}

// 8. Exhaust both RAM and swap without kernel panic (both eager sbrk and lazy OOM).
static void
do_out_of_swap(void)
{
  const char *name = "out_of_swap";
  uint64 total_swap = swap_stats(1);
  if (total_swap < 256)
    fail(name, "unexpectedly low free swap");

  int reserve = (int)(total_swap - 128);
  int bpid = start_balloon(name, 256, reserve);

  // Case A: eager sbrk must eventually fail cleanly with SBRK_ERROR.
  int pid1 = fork();
  if (pid1 < 0)
    fail(name, "fork eager failed");
  if (pid1 == 0) {
    int oom = 0;
    for (int i = 0; i < 1024; i++) {
      if (sbrk(PGSIZE) == SBRK_ERROR) {
        oom = 1;
        break;
      }
    }
    exit(oom ? 0 : 1);
  }
  int st1 = -1;
  wait(&st1);
  if (st1 != 0)
    fail(name, "eager sbrk did not return OOM cleanly");

  // Case B: lazy sbrk touching beyond RAM + swap capacity must kill process safely (no panic).
  int pid2 = fork();
  if (pid2 < 0)
    fail(name, "fork lazy failed");
  if (pid2 == 0) {
    char *p = sbrklazy(1024 * PGSIZE);
    if (p == SBRK_ERROR)
      exit(0);
    for (int i = 0; i < 1024; i++)
      p[i * PGSIZE] = (char)i;
    exit(1);
  }
  int st2 = 0;
  wait(&st2);
  if (st2 == 1)
    fail(name, "lazy OOM unexpectedly succeeded for 1024 pages");

  stop_balloon(bpid);
}

int
main(int argc, char *argv[])
{
  printf("swaptest: start\n");

  uint64 ram_before = swap_stats(0);
  uint64 swap_before = swap_stats(1);

  test_stats_sanity();
  run_in_child("overcommit", do_overcommit);
  run_in_child("clock_priority", do_clock_priority);
  run_in_child("swap_syscalls", do_swap_syscalls);
  run_in_child("swap_code", do_swap_code);
  run_in_child("fork_and_leaks", do_fork_and_leaks);
  run_in_child("lazy_and_swap", do_lazy_and_swap);
  run_in_child("out_of_swap", do_out_of_swap);

  uint64 ram_after = swap_stats(0);
  uint64 swap_after = swap_stats(1);
  if (swap_after > swap_before ||
      ram_after + swap_after != ram_before + swap_before) {
    printf("FAIL [leak_check]: ram %lu->%lu, swap %lu->%lu\n",
           ram_before, ram_after, swap_before, swap_after);
    exit(1);
  }
  printf("OK [leak_check]: ram=%lu swap=%lu (bg_swapped=%lu)\n",
         ram_after, swap_after, swap_before - swap_after);

  printf("swaptest: ALL PASSED\n");
  exit(0);
}
