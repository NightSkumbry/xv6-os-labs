#include "kernel/types.h"
#include "kernel/stat.h"
#include "kernel/fcntl.h"
#include "kernel/param.h"
#include "kernel/memlayout.h"
#include "kernel/riscv.h"
#include "user/user.h"

#define IS_PTE_LEAF(pte) (((pte) & (PTE_R | PTE_W | PTE_X)) != 0)
// Level-1 leaf PTE must have PPN[0] (bits 10..18) == 0
#define PPN0_MASK (0x1FFL << 10)

static void
fail(const char *name, const char *msg)
{
  printf("FAIL [%s]: %s\n", name, msg);
  exit(1);
}

static void
assert_is_superpage(const char *name, uint64 va)
{
  uint64 pte1 = pgpte((void *)va, 1);
  uint64 pte0 = pgpte((void *)va, 0);

  if ((pte1 & PTE_V) == 0 || !IS_PTE_LEAF(pte1))
    fail(name, "expected level-1 leaf PTE (superpage)");
  if ((pte1 & (PTE_R | PTE_W | PTE_U)) != (PTE_R | PTE_W | PTE_U))
    fail(name, "superpage PTE missing R/W/U flags");
  if ((pte1 & PPN0_MASK) != 0)
    fail(name, "superpage PA is not 2MB-aligned (PPN[0] != 0)");
  if (pte0 != 0)
    fail(name, "pgpte(va, 0) should be 0 for a superpage");
}

static void
assert_is_normalpage(const char *name, uint64 va)
{
  uint64 pte1 = pgpte((void *)va, 1);
  uint64 pte0 = pgpte((void *)va, 0);

  if ((pte1 & PTE_V) == 0 || IS_PTE_LEAF(pte1))
    fail(name, "expected non-leaf level-1 PTE for normal 4KB page");
  if ((pte0 & PTE_V) == 0 || !IS_PTE_LEAF(pte0))
    fail(name, "expected valid leaf level-0 PTE for normal 4KB page");
}

static void
fill_and_verify(const char *name, uint64 start, uint64 size, uint64 seed)
{
  for (uint64 a = start; a < start + size; a += PGSIZE) {
    volatile uint64 *p = (volatile uint64 *)a;
    p[0] = a ^ seed;
    p[PGSIZE / sizeof(uint64) - 1] = (a + 1) ^ seed;
  }
  for (uint64 a = start; a < start + size; a += PGSIZE) {
    volatile uint64 *p = (volatile uint64 *)a;
    if (p[0] != (a ^ seed) ||
        p[PGSIZE / sizeof(uint64) - 1] != ((a + 1) ^ seed)) {
      fail(name, "memory pattern mismatch");
    }
  }
}

static uint64
align_sbrk_to_super(const char *name)
{
  uint64 cur = (uint64)sbrk(0);
  uint64 target = SUPERPGROUNDUP(cur);
  int diff = (int)(target - cur);
  if (diff > 0) {
    if (sbrk(diff) == SBRK_ERROR)
      fail(name, "failed to align sbrk to 2MB");
  }
  if ((uint64)sbrk(0) != target)
    fail(name, "sbrk alignment mismatch");
  return target;
}

// 1. Basic superpage allocation with unaligned leading/trailing 4KB tails
static void
test_basic_superpage(void)
{
  const char *name = "basic_superpage";
  uint64 oldsz = (uint64)sbrk(0);
  uint64 first_super = SUPERPGROUNDUP(oldsz);
  if (first_super == oldsz) {
    if (sbrk(PGSIZE) == SBRK_ERROR)
      fail(name, "sbrk(PGSIZE) failed");
    oldsz = (uint64)sbrk(0);
    first_super = SUPERPGROUNDUP(oldsz);
  }

  // Grow across 2MB boundary + one extra 4KB trailing page
  uint64 add = (first_super - oldsz) + SUPERPGSIZE + PGSIZE;
  char *p = sbrk((int)add);
  if (p == SBRK_ERROR)
    fail(name, "sbrk failed");

  // Leading tail must be 4KB
  assert_is_normalpage(name, oldsz);
  assert_is_normalpage(name, first_super - PGSIZE);

  // Aligned 2MB region must be a single level-1 superpage
  assert_is_superpage(name, first_super);
  assert_is_superpage(name, first_super + 256 * PGSIZE);
  assert_is_superpage(name, first_super + SUPERPGSIZE - PGSIZE);

  uint64 pte_start = pgpte((void *)first_super, 1);
  uint64 pte_end = pgpte((void *)(first_super + SUPERPGSIZE - PGSIZE), 1);
  if (pte_start != pte_end)
    fail(name, "pages inside 2MB block have different level-1 PTEs");

  // Trailing page must be 4KB
  assert_is_normalpage(name, first_super + SUPERPGSIZE);

  // Verify zero-initialized memory first, then read/write pattern
  for (uint64 a = oldsz; a < oldsz + add; a += PGSIZE) {
    if (*(volatile uint64 *)a != 0)
      fail(name, "sbrk memory not zero-filled");
  }
  fill_and_verify(name, oldsz, add, 0x12345678ABCDEF01ULL);

  // Shrink everything back and verify unmapped
  if (sbrk(-(int)add) == SBRK_ERROR)
    fail(name, "sbrk shrink failed");
  if (pgpte((void *)first_super, 1) != 0)
    fail(name, "superpage PTE still present after shrink");
}

// 2. Hidden trap: sbrk(+4KB) -> sbrk(-4KB) leaves empty l0 table, then sbrk(+2MB)
static void
test_empty_l0_trap(void)
{
  const char *name = "empty_l0_trap";
  uint64 base = align_sbrk_to_super(name);

  for (int iter = 0; iter < 5; iter++) {
    // Allocate 4KB at 2MB boundary -> creates l0 table in level 1
    if (sbrk(PGSIZE) == SBRK_ERROR)
      fail(name, "sbrk(PGSIZE) failed");
    assert_is_normalpage(name, base);

    // Shrink back -> l0 becomes empty, still attached to level 1
    if (sbrk(-PGSIZE) == SBRK_ERROR)
      fail(name, "sbrk(-PGSIZE) failed");

    // Now allocate 2MB -> must free empty l0 and map superpage cleanly
    if (sbrk(SUPERPGSIZE) == SBRK_ERROR)
      fail(name, "sbrk(SUPERPGSIZE) after empty l0 failed");
    assert_is_superpage(name, base);
    fill_and_verify(name, base, SUPERPGSIZE, 0xCAFE0000ULL + iter);

    if (sbrk(-SUPERPGSIZE) == SBRK_ERROR)
      fail(name, "sbrk(-SUPERPGSIZE) failed");
    if (pgpte((void *)base, 1) != 0)
      fail(name, "level-1 PTE not cleared");
  }
}

// 3. Syscalls (copyin, copyout, copyinstr) inside superpage & across 2MB<->4KB boundary
static void
test_syscalls_io(void)
{
  const char *name = "syscalls_io";
  uint64 base = align_sbrk_to_super(name);

  if (sbrk(SUPERPGSIZE + 2 * PGSIZE) == SBRK_ERROR)
    fail(name, "sbrk failed");
  assert_is_superpage(name, base);
  assert_is_normalpage(name, base + SUPERPGSIZE);

  // Place file path inside superpage at non-zero offset (tests copyinstr)
  char *path = (char *)(base + 300 * PGSIZE + 17);
  strcpy(path, "hp_iotest");

  char *wbuf = (char *)(base + 123 * PGSIZE + 55);
  char *rbuf = (char *)(base + 450 * PGSIZE + 77);
  for (int i = 0; i < 128; i++)
    wbuf[i] = (char)('A' + (i % 26));

  int fd = open(path, O_CREATE | O_WRONLY | O_TRUNC);
  if (fd < 0)
    fail(name, "open for write failed (copyinstr)");
  if (write(fd, wbuf, 128) != 128)
    fail(name, "write from superpage failed (copyin)");
  close(fd);

  fd = open(path, O_RDONLY);
  if (fd < 0)
    fail(name, "open for read failed");
  if (read(fd, rbuf, 128) != 128)
    fail(name, "read into superpage failed (copyout)");
  close(fd);
  unlink(path);

  if (memcmp(wbuf, rbuf, 128) != 0)
    fail(name, "superpage file read/write data mismatch");

  // Boundary crossing test: 200 bytes straddling 2MB <-> 4KB edge
  int p[2];
  if (pipe(p) < 0)
    fail(name, "pipe failed");
  char *cross_src = (char *)(base + SUPERPGSIZE - 100);
  for (int i = 0; i < 200; i++)
    cross_src[i] = (char)(i ^ 0x5A);

  if (write(p[1], cross_src, 200) != 200)
    fail(name, "pipe write across 2MB boundary failed");
  // Read back into another spot inside superpage + verify
  char *cross_check = (char *)(base + 10 * PGSIZE);
  if (read(p[0], cross_check, 200) != 200)
    fail(name, "pipe read into superpage failed");
  if (memcmp(cross_src, cross_check, 200) != 0)
    fail(name, "boundary pipe data mismatch");

  // Also test copyout straddling the 2MB <-> 4KB boundary
  if (write(p[1], cross_check, 200) != 200)
    fail(name, "pipe write 2 failed");
  memset(cross_src, 0, 200);
  if (read(p[0], cross_src, 200) != 200)
    fail(name, "pipe read across 2MB boundary failed");
  if (memcmp(cross_src, cross_check, 200) != 0)
    fail(name, "boundary copyout mismatch");

  close(p[0]);
  close(p[1]);
  sbrk(-(SUPERPGSIZE + 2 * PGSIZE));
}

// 4. Fork preserves superpage in child and isolates memory
static void
test_fork_superpage(void)
{
  const char *name = "fork_superpage";
  uint64 base = align_sbrk_to_super(name);

  if (sbrk(SUPERPGSIZE) == SBRK_ERROR)
    fail(name, "sbrk failed");
  assert_is_superpage(name, base);
  fill_and_verify(name, base, SUPERPGSIZE, 0x11112222ULL);

  int pid = fork();
  if (pid < 0)
    fail(name, "fork failed");
  if (pid == 0) {
    assert_is_superpage(name, base);
    // Verify parent's data was copied accurately
    for (uint64 a = base; a < base + SUPERPGSIZE; a += PGSIZE) {
      if (*(volatile uint64 *)a != (a ^ 0x11112222ULL))
        fail(name, "child saw corrupted parent superpage data");
    }
    // Mutate child's copy
    fill_and_verify(name, base, SUPERPGSIZE, 0x99998888ULL);
    exit(0);
  }

  int st = 0;
  wait(&st);
  if (st != 0)
    fail(name, "child failed");

  // Parent's superpage must remain untouched
  for (uint64 a = base; a < base + SUPERPGSIZE; a += PGSIZE) {
    if (*(volatile uint64 *)a != (a ^ 0x11112222ULL))
      fail(name, "parent superpage modified by child");
  }
  sbrk(-SUPERPGSIZE);
}

// 5. Demotion on sbrk(-PGSIZE) + fault on unmapped tail + repeated reuse
static void
test_demotion_suffix(void)
{
  const char *name = "demotion_suffix";
  uint64 base = align_sbrk_to_super(name);

  // Repeat > SUPERPAGESAMOUNT (8) times to prove superfree() returns blocks cleanly
  for (int iter = 0; iter < SUPERPAGESAMOUNT + 2; iter++) {
    if (sbrk(SUPERPGSIZE) == SBRK_ERROR)
      fail(name, "sbrk(SUPERPGSIZE) failed");
    assert_is_superpage(name, base);
    fill_and_verify(name, base, SUPERPGSIZE, 0xDEAD0000ULL + iter);

    // Shrink by 1 page -> triggers demotion into 511 x 4KB pages
    if (sbrk(-PGSIZE) == SBRK_ERROR)
      fail(name, "sbrk(-PGSIZE) demotion failed");
    if ((uint64)sbrk(0) != base + SUPERPGSIZE - PGSIZE)
      fail(name, "unexpected sz after demotion");

    assert_is_normalpage(name, base);
    assert_is_normalpage(name, base + SUPERPGSIZE - 2 * PGSIZE);
    if (pgpte((void *)(base + SUPERPGSIZE - PGSIZE), 0) != 0)
      fail(name, "freed tail page still mapped");

    // Surviving 511 pages must still have intact data
    fill_and_verify(name, base, SUPERPGSIZE - PGSIZE, 0xDEAD0000ULL + iter);

    // On first iteration, verify accessing the unmapped 512th page faults
    if (iter == 0) {
      int pid = fork();
      if (pid < 0)
        fail(name, "fork failed");
      if (pid == 0) {
        volatile char *bad = (volatile char *)(base + SUPERPGSIZE - PGSIZE);
        *bad = 42; // must fault and kill child
        exit(0);
      }
      int st = 0;
      wait(&st);
      if (st == 0)
        fail(name, "access to unmapped tail page did not fault");
    }

    if (sbrk(-(SUPERPGSIZE - PGSIZE)) == SBRK_ERROR)
      fail(name, "shrink remaining pages failed");
  }
}

// 6. Pool exhaustion in sbrk() falls back cleanly to 4KB pages
static void
test_pool_exhaustion_sbrk(void)
{
  const char *name = "pool_exhaustion_sbrk";
  uint64 base = align_sbrk_to_super(name);

  int total_blocks = SUPERPAGESAMOUNT + 2; // 10 x 2MB = 20MB (pool has 8)
  for (int i = 0; i < total_blocks; i++) {
    if (sbrk(SUPERPGSIZE) == SBRK_ERROR)
      fail(name, "sbrk fallback failed when superpool exhausted");
  }

  for (int i = 0; i < SUPERPAGESAMOUNT; i++)
    assert_is_superpage(name, base + (uint64)i * SUPERPGSIZE);
  for (int i = SUPERPAGESAMOUNT; i < total_blocks; i++)
    assert_is_normalpage(name, base + (uint64)i * SUPERPGSIZE);

  fill_and_verify(name, base, (uint64)total_blocks * SUPERPGSIZE, 0x55AA1234ULL);

  if (sbrk(-(total_blocks * SUPERPGSIZE)) == SBRK_ERROR)
    fail(name, "sbrk shrink failed");
}

// 7. Pool exhaustion during fork() falls back cleanly to 4KB pages in child
static void
test_pool_exhaustion_fork(void)
{
  const char *name = "pool_exhaustion_fork";
  uint64 base = align_sbrk_to_super(name);

  // Take 6 of 8 superpages in parent -> only 2 remain for child's fork()
  int blocks = SUPERPAGESAMOUNT - 2;
  if (blocks < 2)
    blocks = 2;
  for (int i = 0; i < blocks; i++) {
    if (sbrk(SUPERPGSIZE) == SBRK_ERROR)
      fail(name, "sbrk failed");
    assert_is_superpage(name, base + (uint64)i * SUPERPGSIZE);
  }
  fill_and_verify(name, base, (uint64)blocks * SUPERPGSIZE, 0x77773333ULL);

  int pid = fork();
  if (pid < 0)
    fail(name, "fork fallback failed when superpool exhausted");
  if (pid == 0) {
    // First 2 blocks should be superpages, remaining should fall back to 4KB
    for (int i = 0; i < blocks; i++) {
      uint64 addr = base + (uint64)i * SUPERPGSIZE;
      if (i < SUPERPAGESAMOUNT - blocks)
        assert_is_superpage(name, addr);
      else
        assert_is_normalpage(name, addr);
    }
    for (uint64 a = base; a < base + (uint64)blocks * SUPERPGSIZE; a += PGSIZE) {
      if (*(volatile uint64 *)a != (a ^ 0x77773333ULL))
        fail(name, "child data mismatch in fork fallback");
    }
    fill_and_verify(name, base, (uint64)blocks * SUPERPGSIZE, 0x44446666ULL);
    exit(0);
  }

  int st = 0;
  wait(&st);
  if (st != 0)
    fail(name, "child failed during fork fallback");

  for (uint64 a = base; a < base + (uint64)blocks * SUPERPGSIZE; a += PGSIZE) {
    if (*(volatile uint64 *)a != (a ^ 0x77773333ULL))
      fail(name, "parent data corrupted during fork fallback");
  }
  sbrk(-(blocks * SUPERPGSIZE));
}

// 8. Lazy allocation (sbrklazy) above a superpage
static void
test_lazy_and_super(void)
{
  const char *name = "lazy_and_super";
  uint64 base = align_sbrk_to_super(name);

  if (sbrk(SUPERPGSIZE) == SBRK_ERROR)
    fail(name, "sbrk(SUPERPGSIZE) failed");
  assert_is_superpage(name, base);

  char *lz = sbrklazy(4 * PGSIZE);
  if (lz == SBRK_ERROR)
    fail(name, "sbrklazy failed");
  // Touch the 3rd lazy page -> triggers vmfault()
  volatile uint64 *p = (volatile uint64 *)(lz + 2 * PGSIZE);
  *p = 0xABCD1234ULL;
  if (*p != 0xABCD1234ULL)
    fail(name, "lazy page value mismatch");
  assert_is_normalpage(name, (uint64)(lz + 2 * PGSIZE));
  if (pgpte((void *)lz, 0) != 0)
    fail(name, "untouched lazy page should not be mapped");

  if (sbrk(-(SUPERPGSIZE + 4 * PGSIZE)) == SBRK_ERROR)
    fail(name, "shrink failed");
}

// 9. Integration with shebang: path & argv strings stored inside a 2MB superpage
static void
test_shebang_from_superpage(void)
{
  const char *name = "shebang_from_superpage";
  uint64 base = align_sbrk_to_super(name);

  if (sbrk(SUPERPGSIZE) == SBRK_ERROR)
    fail(name, "sbrk failed");
  assert_is_superpage(name, base);

  char *sc_path = (char *)(base + 100 * PGSIZE + 11);
  char *arg1 = (char *)(base + 250 * PGSIZE + 22);
  char *arg2 = (char *)(base + 400 * PGSIZE + 33);
  strcpy(sc_path, "hp_shb_sc");
  strcpy(arg1, "hp_shb_sc");
  strcpy(arg2, "from_huge");

  int fd = open(sc_path, O_CREATE | O_WRONLY | O_TRUNC);
  if (fd < 0)
    fail(name, "cannot create shebang test script");
  const char *content = "#!/echo sp_opt\n";
  int len = strlen(content);
  if (write(fd, content, len) != len)
    fail(name, "cannot write script");
  close(fd);

  int p[2];
  if (pipe(p) < 0)
    fail(name, "pipe failed");

  int pid = fork();
  if (pid < 0)
    fail(name, "fork failed");
  if (pid == 0) {
    close(p[0]);
    close(1);
    dup(p[1]);
    close(p[1]);
    char *av[] = {arg1, arg2, 0};
    exec(sc_path, av);
    exit(127);
  }

  close(p[1]);
  char out[128];
  int tot = 0, n;
  while (tot < (int)sizeof(out) - 1 &&
         (n = read(p[0], out + tot, sizeof(out) - 1 - tot)) > 0)
    tot += n;
  out[tot] = '\0';
  close(p[0]);

  int st = 0;
  wait(&st);
  unlink(sc_path);
  sbrk(-SUPERPGSIZE);

  if (st != 0)
    fail(name, "shebang exec from superpage failed");
  if (strcmp(out, "sp_opt hp_shb_sc from_huge\n") != 0)
    fail(name, "unexpected shebang output from superpage");
}

struct test_entry {
  const char *name;
  void (*fn)(void);
};

static struct test_entry tests[] = {
    {"basic_superpage", test_basic_superpage},
    {"empty_l0_trap", test_empty_l0_trap},
    {"syscalls_io", test_syscalls_io},
    {"fork_superpage", test_fork_superpage},
    {"demotion_suffix", test_demotion_suffix},
    {"pool_exhaustion_sbrk", test_pool_exhaustion_sbrk},
    {"pool_exhaustion_fork", test_pool_exhaustion_fork},
    {"lazy_and_super", test_lazy_and_super},
    {"shebang_from_superpage", test_shebang_from_superpage},
};

static void
run_isolated(struct test_entry *t)
{
  int pid = fork();
  if (pid < 0)
    fail(t->name, "fork failed");
  if (pid == 0) {
    t->fn();
    exit(0);
  }
  int st = 0;
  wait(&st);
  if (st != 0) {
    printf("FAIL [%s]: exited with %d\n", t->name, st);
    exit(1);
  }
  printf("OK [%s]\n", t->name);
}

int
main(int argc, char *argv[])
{
  int ntests = sizeof(tests) / sizeof(tests[0]);

  if (argc > 1) {
    for (int i = 0; i < ntests; i++) {
      if (strcmp(argv[1], tests[i].name) == 0) {
        run_isolated(&tests[i]);
        exit(0);
      }
    }
    printf("hugepagetest: unknown test '%s'\n", argv[1]);
    exit(1);
  }

  printf("hugepagetest: start (%d tests)\n", ntests);
  for (int i = 0; i < ntests; i++)
    run_isolated(&tests[i]);
  printf("hugepagetest: ALL PASSED\n");
  exit(0);
}
