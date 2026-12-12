#include "kernel/types.h"
#include "kernel/stat.h"
#include "kernel/fcntl.h"
#include "kernel/fs.h"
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
contains(const char *haystack, const char *needle)
{
  int nlen = strlen(needle);
  if (nlen == 0)
    return 1;
  for (int i = 0; haystack[i] != '\0'; i++) {
    int j = 0;
    while (j < nlen && haystack[i + j] == needle[j])
      j++;
    if (j == nlen)
      return 1;
  }
  return 0;
}

static int
read_all(const char *path, char *buf, int max, int chunk)
{
  int fd = open(path, O_RDONLY);
  if (fd < 0)
    return -1;
  int total = 0;
  while (total < max - 1) {
    int want = max - 1 - total;
    if (chunk > 0 && want > chunk)
      want = chunk;
    int r = read(fd, buf + total, want);
    if (r < 0) {
      close(fd);
      return -1;
    }
    if (r == 0)
      break;
    total += r;
  }
  buf[total] = '\0';
  close(fd);
  return total;
}

static int
write_str(const char *path, const char *s, int flags)
{
  int fd = open(path, flags);
  if (fd < 0)
    return -1;
  int len = strlen(s);
  int w = write(fd, s, len);
  close(fd);
  return (w == len) ? 0 : -1;
}

static void
fmt_int(char *dst, int v)
{
  char tmp[16];
  int i = 0, j = 0;
  do {
    tmp[i++] = (char)('0' + (v % 10));
    v /= 10;
  } while (v != 0);
  while (--i >= 0)
    dst[j++] = tmp[i];
  dst[j] = '\0';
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

static void
test_ls_and_stat(void)
{
  const char *name = "ls_and_stat";
  struct stat st, st_self, st_pid;
  struct dirent de;

  // 1. "/" must list "proc" with PROC_INO_BASE.
  int fd = open("/", O_RDONLY);
  if (fd < 0)
    fail(name, "open / failed");
  int found_proc = 0;
  while (read(fd, &de, sizeof(de)) == sizeof(de)) {
    if (de.inum == 0)
      continue;
    if (strcmp(de.name, "proc") == 0 && de.inum == PROC_INO_BASE)
      found_proc = 1;
  }
  close(fd);
  if (!found_proc)
    fail(name, "/ missing virtual proc entry");

  // 2. stat("/proc"), stat("//proc"), and stat("./proc") from "/" must return PROCDEV & T_DIR.
  if (stat("/proc", &st) < 0 || stat("//proc", &st_self) < 0 || stat("./proc", &st_pid) < 0)
    fail(name, "stat /proc failed");
  if (st.dev != PROCDEV || st.ino != PROC_INO_BASE || st.type != T_DIR)
    fail(name, "bad stat for /proc");
  if (st_self.ino != st.ino || st_self.dev != PROCDEV ||
      st_pid.ino != st.ino || st_pid.dev != PROCDEV || st_pid.type != T_DIR)
    fail(name, "//proc or ./proc mismatch");

  // 3. /proc directory listing.
  fd = open("/proc", O_RDONLY);
  if (fd < 0)
    fail(name, "open /proc failed");
  int saw_mem = 0, saw_swap = 0, saw_self = 0, saw_my_pid = 0;
  char mypid[16];
  fmt_int(mypid, getpid());
  while (read(fd, &de, sizeof(de)) == sizeof(de)) {
    if (de.inum == 0)
      continue;
    if (de.inum < PROC_INO_BASE)
      fail(name, "proc dirent inum < PROC_INO_BASE");
    if (strcmp(de.name, "meminfo") == 0)
      saw_mem = 1;
    if (strcmp(de.name, "swapinfo") == 0)
      saw_swap = 1;
    if (strcmp(de.name, "self") == 0)
      saw_self = 1;
    if (strcmp(de.name, mypid) == 0)
      saw_my_pid = 1;
  }
  close(fd);
  if (!saw_mem || !saw_swap || !saw_self || !saw_my_pid)
    fail(name, "missing expected entries in /proc");

  // 4. /proc/self must match /proc/<pid>.
  char pid_path[32];
  strcpy(pid_path, "/proc/");
  strcpy(pid_path + 6, mypid);
  if (stat("/proc/self", &st_self) < 0 || stat(pid_path, &st_pid) < 0)
    fail(name, "stat /proc/self or /proc/<pid> failed");
  if (st_self.ino != st_pid.ino || st_self.dev != PROCDEV || st_self.type != T_DIR)
    fail(name, "/proc/self inum mismatch");

  // 5. /proc/self listing.
  fd = open("/proc/self", O_RDONLY);
  if (fd < 0)
    fail(name, "open /proc/self failed");
  int saw_status = 0, saw_smaps = 0;
  while (read(fd, &de, sizeof(de)) == sizeof(de)) {
    if (de.inum == 0)
      continue;
    if (strcmp(de.name, "status") == 0)
      saw_status = 1;
    if (strcmp(de.name, "smaps") == 0)
      saw_smaps = 1;
  }
  close(fd);
  if (!saw_status || !saw_smaps)
    fail(name, "missing entries in /proc/self");

  // 6. Negative checks: nonexistent, removed nodes, O_CREATE, RO write, unlink, mkdir, chdir.
  if (open("/proc/nonexistent", O_RDONLY) >= 0 ||
      open("/proc/cpuinfo", O_RDONLY) >= 0 ||
      open("/proc/self/reclaim", O_RDONLY) >= 0 ||
      open("/proc/self/cmdline", O_RDONLY) >= 0)
    fail(name, "opened nonexistent /proc file");
  if (open("/proc/nonexistent", O_WRONLY | O_CREATE) >= 0)
    fail(name, "O_CREATE succeeded in /proc");
  if (open("/proc/999999/status", O_RDONLY) >= 0)
    fail(name, "opened nonexistent pid");
  if (open("/proc/meminfo", O_WRONLY) >= 0 || open("/proc", O_WRONLY) >= 0)
    fail(name, "opened RO/DIR node for write");
  if (unlink("/proc/meminfo") >= 0 || mkdir("/proc/foo") >= 0 || chdir("/proc") >= 0)
    fail(name, "mutation/chdir unexpectedly succeeded in /proc");

  printf("OK [%s]\n", name);
}

static void
test_global_ro(void)
{
  const char *name = "global_ro";
  char buf[512];

  if (read_all("/proc/meminfo", buf, sizeof(buf), 0) < 0 ||
      !contains(buf, "MemTotal:") || !contains(buf, "MemFree:") ||
      !contains(buf, "HugeTotal:") || !contains(buf, "HugeFree:"))
    fail(name, "bad /proc/meminfo");

  if (read_all("/proc/swapinfo", buf, sizeof(buf), 0) < 0 ||
      !contains(buf, "SwapTotal:") || !contains(buf, "SwapFree:") ||
      !contains(buf, "ClockHand:") || !contains(buf, "ClockPasses:"))
    fail(name, "bad /proc/swapinfo");

  char u1[64], u2[64];
  if (read_all("/proc/uptime", u1, sizeof(u1), 0) < 0 || !contains(u1, "ticks)"))
    fail(name, "bad /proc/uptime");
  pause(2);
  if (read_all("/proc/uptime", u2, sizeof(u2), 0) < 0 || !contains(u2, "ticks)"))
    fail(name, "bad /proc/uptime after pause");

  printf("OK [%s]\n", name);
}

static void
test_shebang_depth_rw(void)
{
  const char *name = "shebang_depth_rw";
  char buf[32];

  if (read_all("/proc/shebang_depth", buf, sizeof(buf), 0) < 0 ||
      strcmp(buf, "5\n") != 0)
    fail(name, "expected initial depth 5");

  // Shell ">" uses O_WRONLY | O_CREATE | O_TRUNC.
  if (write_str("/proc/shebang_depth", "10\n", O_WRONLY | O_CREATE | O_TRUNC) < 0)
    fail(name, "failed writing 10");
  if (read_all("/proc/shebang_depth", buf, sizeof(buf), 0) < 0 ||
      strcmp(buf, "10\n") != 0)
    fail(name, "expected updated depth 10");

  if (write_str("/proc/shebang_depth", "0\n", O_WRONLY) == 0 ||
      write_str("/proc/shebang_depth", "17\n", O_WRONLY) == 0 ||
      write_str("/proc/shebang_depth", "abc\n", O_WRONLY) == 0)
    fail(name, "accepted invalid shebang_depth");

  if (write_str("/proc/shebang_depth", "5\n", O_WRONLY) < 0)
    fail(name, "failed restoring depth 5");
  if (read_all("/proc/shebang_depth", buf, sizeof(buf), 0) < 0 ||
      strcmp(buf, "5\n") != 0)
    fail(name, "expected restored depth 5");

  printf("OK [%s]\n", name);
}

static void
check_huge_disabled(void)
{
  uint64 cur = (uint64)sbrk(0);
  uint64 align = SUPERPGROUNDUP(cur);
  if (align > cur && sbrk((int)(align - cur)) == SBRK_ERROR)
    exit(1);
  char *p = sbrk(SUPERPGSIZE);
  if (p == SBRK_ERROR)
    exit(1);
  p[0] = 42;
  uint64 l1 = pgpte(p, 1);
  uint64 l0 = pgpte(p, 0);
  if ((l1 & PTE_SUPER) != 0 || (l0 & PTE_V) == 0)
    exit(2);
}

static void
check_huge_enabled(void)
{
  uint64 cur = (uint64)sbrk(0);
  uint64 align = SUPERPGROUNDUP(cur);
  if (align > cur && sbrk((int)(align - cur)) == SBRK_ERROR)
    exit(1);
  char *p = sbrk(SUPERPGSIZE);
  if (p == SBRK_ERROR)
    exit(1);
  p[0] = 42;
  uint64 l1 = pgpte(p, 1);
  if ((l1 & PTE_V) == 0 || (l1 & PTE_SUPER) == 0)
    exit(2);
}

static void
test_toggles_rw(void)
{
  const char *name = "toggles_rw";
  char buf[32];

  if (read_all("/proc/huge_enable", buf, sizeof(buf), 0) < 0 || strcmp(buf, "1\n") != 0)
    fail(name, "expected initial huge_enable=1");
  if (write_str("/proc/huge_enable", "0\n", O_WRONLY | O_CREATE | O_TRUNC) < 0)
    fail(name, "write 0 to huge_enable failed");
  if (read_all("/proc/huge_enable", buf, sizeof(buf), 0) < 0 || strcmp(buf, "0\n") != 0)
    fail(name, "expected huge_enable=0");

  int pid = fork();
  if (pid < 0)
    fail(name, "fork failed");
  if (pid == 0) {
    check_huge_disabled();
    exit(0);
  }
  int st = -1;
  wait(&st);
  if (st != 0)
    fail(name, "huge_enable=0 still allocated superpage");

  if (write_str("/proc/huge_enable", "1\n", O_WRONLY) < 0)
    fail(name, "restore huge_enable=1 failed");
  pid = fork();
  if (pid < 0)
    fail(name, "fork 2 failed");
  if (pid == 0) {
    check_huge_enabled();
    exit(0);
  }
  wait(&st);
  if (st != 0)
    fail(name, "huge_enable=1 did not allocate superpage");

  if (read_all("/proc/swap_enable", buf, sizeof(buf), 0) < 0 || strcmp(buf, "1\n") != 0)
    fail(name, "expected initial swap_enable=1");
  if (write_str("/proc/swap_enable", "0\n", O_WRONLY) < 0)
    fail(name, "write 0 to swap_enable failed");
  if (read_all("/proc/swap_enable", buf, sizeof(buf), 0) < 0 || strcmp(buf, "0\n") != 0)
    fail(name, "expected swap_enable=0");
  if (write_str("/proc/swap_enable", "2\n", O_WRONLY) == 0 ||
      write_str("/proc/swap_enable", "x\n", O_WRONLY) == 0)
    fail(name, "accepted invalid swap_enable");
  if (write_str("/proc/swap_enable", "1\n", O_WRONLY) < 0)
    fail(name, "restore swap_enable=1 failed");

  printf("OK [%s]\n", name);
}

static void
test_status(void)
{
  const char *name = "status";
  char buf[256];

  if (read_all("/proc/self/status", buf, sizeof(buf), 0) < 0 ||
      !contains(buf, "Name:   proctest") ||
      !contains(buf, "State:  RUNNING") ||
      !contains(buf, "OpenFD:"))
    fail(name, "bad /proc/self/status");

  printf("OK [%s]\n", name);
}

static void
do_smaps(void)
{
  const char *name = "smaps";
  static char sbuf[4096];

  // Allocate 16 4KB pages and touch them so they show up as 4K RAM.
  for (int i = 0; i < 16; i++) {
    char *p = sbrk(PGSIZE);
    if (p == SBRK_ERROR)
      fail(name, "4K sbrk failed");
    p[0] = (char)i;
  }

  // Align to 2MB and allocate one superpage.
  uint64 cur = (uint64)sbrk(0);
  uint64 aligned = SUPERPGROUNDUP(cur);
  while (cur < aligned) {
    char *p = sbrk(PGSIZE);
    if (p == SBRK_ERROR)
      fail(name, "align sbrk failed");
    p[0] = 1;
    cur += PGSIZE;
  }
  char *sp = sbrk(SUPERPGSIZE);
  if (sp == SBRK_ERROR)
    fail(name, "superpage sbrk failed");
  sp[0] = 7;

  // Add untouched lazy pages.
  if (sbrklazy(4 * PGSIZE) == SBRK_ERROR)
    fail(name, "sbrklazy failed");

  // Read smaps in small 17-byte chunks to verify streaming offset slicing.
  if (read_all("/proc/self/smaps", sbuf, sizeof(sbuf), 17) < 0)
    fail(name, "read smaps failed");

  if (!contains(sbuf, "4K") || !contains(sbuf, "2M") ||
      !contains(sbuf, "GUARD") || !contains(sbuf, "RAM") ||
      !contains(sbuf, "LAZY") || !contains(sbuf, "Summary:")) {
    printf("SMAPS:\n%s\n", sbuf);
    fail(name, "smaps missing expected region types/states");
  }
}

int
main(int argc, char *argv[])
{
  printf("proctest: start\n");

  uint64 total_before = swap_stats(0) + swap_stats(1);

  test_ls_and_stat();
  test_global_ro();
  test_shebang_depth_rw();
  test_toggles_rw();
  test_status();
  run_in_child("smaps", do_smaps);

  uint64 total_after = swap_stats(0) + swap_stats(1);
  if (total_before != total_after) {
    printf("FAIL [leak_check]: total %lu -> %lu\n", total_before, total_after);
    exit(1);
  }
  printf("OK [leak_check]: total=%lu\n", total_after);
  printf("proctest: ALL PASSED\n");
  exit(0);
}
