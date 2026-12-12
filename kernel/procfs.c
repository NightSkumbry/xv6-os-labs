#include <stdarg.h>

#include "types.h"
#include "riscv.h"
#include "param.h"
#include "spinlock.h"
#include "sleeplock.h"
#include "fs.h"
#include "file.h"
#include "stat.h"
#include "memlayout.h"
#include "swap.h"
#include "proc.h"
#include "fcntl.h"
#include "procfs.h"
#include "defs.h"

extern struct proc proc[NPROC];

struct procfs_entry {
  const char *name;
  enum proc_node_type node;
  int writable;
};

static const struct procfs_entry global_entries[] = {
  {"meminfo",       PROC_MEMINFO,       0},
  {"swapinfo",      PROC_SWAPINFO,      0},
  {"uptime",        PROC_UPTIME,        0},
  {"shebang_depth", PROC_SHEBANG_DEPTH, 1},
  {"huge_enable",   PROC_HUGE_ENABLE,   1},
  {"swap_enable",   PROC_SWAP_ENABLE,   1},
};

static const struct procfs_entry pid_entries[] = {
  {"status", PROC_PID_STATUS, 0},
  {"smaps",  PROC_PID_SMAPS,  0},
};

// Advance past leading slashes (or "./" when cwd is "/") and return the
// remainder after "proc", or 0 if path is not "/proc" or inside "/proc/...".
static const char *
procfs_strip_prefix(const char *path)
{
  if (*path == '/') {
    while (*path == '/')
      path++;
  } else {
    struct proc *p = myproc();
    if (p == 0 || p->cwd == 0 ||
        p->cwd->dev != ROOTDEV || p->cwd->inum != ROOTINO)
      return 0;
    while (path[0] == '.' && path[1] == '/') {
      path += 2;
      while (*path == '/')
        path++;
    }
  }
  if (strncmp(path, "proc", 4) != 0)
    return 0;
  path += 4;
  if (*path == '\0')
    return path;
  if (*path != '/')
    return 0;
  while (*path == '/')
    path++;
  return path;
}

int
procfs_is_path(const char *path)
{
  return procfs_strip_prefix(path) != 0;
}

// next path part
static const char *
next_elem(const char *s, char *dst)
{
  int len = 0;

  while (*s == '/')
    s++;
  if (*s == '\0')
    return 0;
  while (*s != '\0' && *s != '/') {
    if (len >= DIRSIZ)
      return 0;
    dst[len++] = *s++;
  }
  dst[len] = '\0';
  while (*s == '/')
    s++;
  return s;
}

#define is_ws(c) ((c) == ' ' || (c) == '\t' || (c) == '\n' || (c) == '\r')

static int
parse_uint(const char *s, int len, int strict, int *out)
{
  int i = 0;
  long val = 0;
  long limit = strict ? 1000000L : 0x7fffffffL;

  if (!strict) {
    while (i < len && is_ws(s[i]))
      i++;
  } else if (len <= 0 || s[0] < '1' || s[0] > '9') {
    return -1;
  }

  if (i >= len || s[i] < '0' || s[i] > '9')
    return -1;

  while (i < len && s[i] >= '0' && s[i] <= '9') {
    val = val * 10 + (s[i] - '0');
    if (val > limit)
      return -1;
    i++;
  }

  if (!strict) {
    while (i < len && is_ws(s[i]))
      i++;
  }
  if (i != len)
    return -1;

  *out = (int)val;
  return 0;
}

static int
find_proc_slot(int pid)
{
  for (int i = 0; i < NPROC; i++) {
    acquire(&proc[i].lock);
    int match = (proc[i].state != UNUSED && proc[i].pid == pid);
    release(&proc[i].lock);
    if (match)
      return i;
  }
  return -1;
}

// Stack-based streaming emitter: slices [off, off + cap) on the fly
// without allocating kernel page buffers on open().
struct pstream {
  uint64 dst;
  uint off;
  uint cap;
  uint pos;
  uint copied;
  char buf[128];
  uint blen;
  int err;
};

static void
ps_flush(struct pstream *ps)
{
  if (ps->blen == 0 || ps->err < 0)
    return;
  if (either_copyout(1, ps->dst + ps->copied, ps->buf, ps->blen) < 0) {
    ps->err = -1;
    return;
  }
  ps->copied += ps->blen;
  ps->blen = 0;
}

static void
ps_append(struct pstream *ps, const char *data, uint len)
{
  if (ps->err < 0 || len == 0)
    return;

  uint seg_start = ps->pos;
  uint seg_end = seg_start + len;
  ps->pos = seg_end;

  uint req_start = ps->off;
  uint req_end = ps->off + ps->cap;
  if (seg_end <= req_start || seg_start >= req_end)
    return;

  uint lo = (seg_start > req_start) ? seg_start : req_start;
  uint hi = (seg_end < req_end) ? seg_end : req_end;
  const char *src = data + (lo - seg_start);
  uint n = hi - lo;

  for (uint i = 0; i < n; i++) {
    ps->buf[ps->blen++] = src[i];
    if (ps->blen == sizeof(ps->buf)) {
      ps_flush(ps);
      if (ps->err < 0)
        return;
    }
  }
}

static void
ps_putnum(struct pstream *ps, uint64 v, int base, int neg, int width)
{
  static const char digits[] = "0123456789abcdef";
  char tmp[24];
  int i = 0;

  if (neg)
    ps_append(ps, "-", 1);
  if (base == 16)
    ps_append(ps, "0x", 2);

  do {
    tmp[i++] = digits[v % (uint)base];
    v /= (uint)base;
  } while (v != 0 && i < (int)sizeof(tmp));

  while (i < width && i < (int)sizeof(tmp))
    tmp[i++] = '0';

  for (int l = 0, r = i - 1; l < r; l++, r--) {
    char t = tmp[l];
    tmp[l] = tmp[r];
    tmp[r] = t;
  }
  ps_append(ps, tmp, (uint)i);
}

static void
ps_printf(struct pstream *ps, const char *fmt, ...)
{
  va_list ap;
  va_start(ap, fmt);

  const char *lit = fmt;
  for (const char *p = fmt; *p != '\0'; p++) {
    if (*p != '%')
      continue;
    if (p > lit)
      ps_append(ps, lit, (uint)(p - lit));
    p++;
    if (*p == '\0') {
      lit = p;
      break;
    }
    switch (*p) {
    case 's': {
      const char *s = va_arg(ap, const char *);
      if (s == 0)
        s = "(null)";
      ps_append(ps, s, (uint)strlen(s));
      break;
    }
    case 'd': {
      int v = va_arg(ap, int);
      int neg = (v < 0);
      uint64 u = neg ? (uint64)(-(v + 1)) + 1 : (uint64)v;
      ps_putnum(ps, u, 10, neg, 0);
      break;
    }
    case 'u':
      ps_putnum(ps, va_arg(ap, uint64), 10, 0, 0);
      break;
    case 'x':
      ps_putnum(ps, va_arg(ap, uint64), 16, 0, 1);
      break;
    case 'p':
      ps_putnum(ps, va_arg(ap, uint64), 16, 0, 16);
      break;
    case '%':
      ps_append(ps, "%", 1);
      break;
    default:
      ps_append(ps, "%", 1);
      ps_append(ps, p, 1);
      break;
    }
    lit = p + 1;
  }
  if (*lit != '\0')
    ps_append(ps, lit, (uint)strlen(lit));

  va_end(ap);
}

static void
ps_dirent(struct pstream *ps, ushort inum, const char *name)
{
  struct dirent de;

  memset(&de, 0, sizeof(de));
  de.inum = inum;
  strncpy(de.name, name, DIRSIZ);
  ps_append(ps, (const char *)&de, sizeof(de));
}

static ushort
node_inum(enum proc_node_type node, int slot)
{
  if (node == PROC_ROOT)
    return PROC_INO_BASE;
  if (slot >= 0 && slot < NPROC)
    return (ushort)(PROC_INO_BASE + (slot + 1) * PROCFS_PID_SLOT_STRIDE + node);
  return (ushort)(PROC_INO_BASE + node);
}

static const struct procfs_entry *
find_entry(const struct procfs_entry *tbl, int n, const char *name)
{
  for (int i = 0; i < n; i++) {
    if (namecmp(name, tbl[i].name) == 0)
      return &tbl[i];
  }
  return 0;
}

static int
resolve_proc_path(const char *path, enum proc_node_type *node_out,
                  int *pid_out, int *writable_out)
{
  const char *rest = procfs_strip_prefix(path);
  char elem1[DIRSIZ + 1];
  char elem2[DIRSIZ + 1];

  if (rest == 0)
    return -1;

  if (*rest == '\0') {
    *node_out = PROC_ROOT;
    *pid_out = 0;
    *writable_out = 0;
    return 0;
  }

  rest = next_elem(rest, elem1);
  if (rest == 0)
    return -1;

  const struct procfs_entry *ge = find_entry(global_entries, NELEM(global_entries), elem1);
  if (ge != 0) {
    if (*rest != '\0')
      return -1;
    *node_out = ge->node;
    *pid_out = 0;
    *writable_out = ge->writable;
    return 0;
  }

  int pid = 0;
  if (namecmp(elem1, "self") == 0) {
    pid = myproc()->pid;
  } else if (parse_uint(elem1, strlen(elem1), 1, &pid) < 0) {
    return -1;
  }

  if (find_proc_slot(pid) < 0)
    return -1;

  if (*rest == '\0') {
    *node_out = PROC_PID_DIR;
    *pid_out = pid;
    *writable_out = 0;
    return 0;
  }

  rest = next_elem(rest, elem2);
  if (rest == 0 || *rest != '\0')
    return -1;

  const struct procfs_entry *pe = find_entry(pid_entries, NELEM(pid_entries), elem2);
  if (pe == 0)
    return -1;

  *node_out = pe->node;
  *pid_out = pid;
  *writable_out = pe->writable;
  return 0;
}

static int
build_root_dir(struct pstream *ps)
{
  for (int i = 0; i < NELEM(global_entries); i++)
    ps_dirent(ps, node_inum(global_entries[i].node, -1), global_entries[i].name);

  int self_slot = find_proc_slot(myproc()->pid);
  ps_dirent(ps, node_inum(PROC_PID_DIR, self_slot), "self");

  for (int slot = 0; slot < NPROC; slot++) {
    acquire(&proc[slot].lock);
    int active = (proc[slot].state != UNUSED && proc[slot].pid > 0);
    int pid = proc[slot].pid;
    release(&proc[slot].lock);

    if (active) {
      char tmp[16], pidbuf[16];
      int i = 0, j = 0;
      uint u = (uint)pid;
      do {
        tmp[i++] = (char)('0' + (u % 10));
        u /= 10;
      } while (u != 0);
      while (--i >= 0)
        pidbuf[j++] = tmp[i];
      pidbuf[j] = '\0';
      ps_dirent(ps, node_inum(PROC_PID_DIR, slot), pidbuf);
    }
  }
  return 0;
}

static int
build_pid_dir(struct file *f, struct pstream *ps)
{
  int slot = find_proc_slot(f->proc_pid);
  if (slot < 0)
    return -1;

  for (int i = 0; i < NELEM(pid_entries); i++)
    ps_dirent(ps, node_inum(pid_entries[i].node, slot), pid_entries[i].name);
  return 0;
}

static int
build_meminfo(struct pstream *ps)
{
  uint64 mem_total_pg = PHYSPAGES;
  uint64 mem_free_pg = free_ram_pages();
  uint64 mem_used_pg = (mem_total_pg > mem_free_pg) ? (mem_total_pg - mem_free_pg) : 0;

  uint64 huge_total_pg = SUPERPAGESAMOUNT;
  uint64 huge_free_pg = free_super_pages();
  uint64 huge_used_pg = (huge_total_pg > huge_free_pg) ? (huge_total_pg - huge_free_pg) : 0;

  ps_printf(ps,
            "MemTotal:  %u kB (%u x 4K)\n"
            "MemFree:   %u kB (%u x 4K)\n"
            "MemUsed:   %u kB (%u x 4K)\n"
            "HugeTotal: %u kB (%u x 2M)\n"
            "HugeFree:  %u kB (%u x 2M)\n"
            "HugeUsed:  %u kB (%u x 2M)\n",
            mem_total_pg * 4, mem_total_pg,
            mem_free_pg * 4, mem_free_pg,
            mem_used_pg * 4, mem_used_pg,
            huge_total_pg * 2048, huge_total_pg,
            huge_free_pg * 2048, huge_free_pg,
            huge_used_pg * 2048, huge_used_pg);
  return 0;
}

static int
build_swapinfo(struct pstream *ps)
{
  struct swap_stats st;
  swap_get_stats(&st);

  ps_printf(ps,
            "SwapTotal:    %u kB (%u slots)\n"
            "SwapFree:     %u kB (%u slots)\n"
            "SwapUsed:     %u kB (%u slots)\n"
            "CoremapPages: %u\n"
            "Swappable:    %u\n"
            "Pinned:       %u\n"
            "ClockHand:    %u\n"
            "SwapOutTotal: %u\n"
            "SwapInTotal:  %u\n"
            "ClockPasses:  %u\n",
            st.swap_total * 4, st.swap_total,
            st.swap_free * 4, st.swap_free,
            st.swap_used * 4, st.swap_used,
            st.coremap_pages, st.swappable, st.pinned,
            st.clock_hand, st.swap_out_total, st.swap_in_total,
            st.clock_passes);
  return 0;
}

static int
build_uptime(struct pstream *ps)
{
  uint t;

  acquire(&tickslock);
  t = ticks;
  release(&tickslock);

  ps_printf(ps, "%u.%us (%u ticks)\n", (uint64)(t / 10), (uint64)(t % 10), (uint64)t);
  return 0;
}

static const char *
proc_state_name(int st)
{
  switch (st) {
  case UNUSED:   return "UNUSED";
  case USED:     return "USED";
  case SLEEPING: return "SLEEPING";
  case RUNNABLE: return "RUNNABLE";
  case RUNNING:  return "RUNNING";
  case ZOMBIE:   return "ZOMBIE";
  default:       return "UNKNOWN";
  }
}

static int
build_pid_status(struct file *f, struct pstream *ps)
{
  struct proc_status_info info;
  if (proc_get_status(f->proc_pid, &info) < 0)
    return -1;

  ps_printf(ps,
            "Name:   %s\n"
            "Pid:    %d\n"
            "PPid:   %d\n"
            "State:  %s\n"
            "Killed: %d\n"
            "Size:   %u B (%u pages)\n"
            "OpenFD: %d\n"
            "Chan:   %x\n",
            info.name, info.pid, info.ppid, proc_state_name(info.state),
            info.killed, info.sz, PGROUNDUP(info.sz) / PGSIZE,
            info.open_fds, info.chan);
  return 0;
}

static int
build_pid_smaps(struct file *f, struct pstream *ps)
{
  int max_regs = PGSIZE / (int)sizeof(struct smap_region);
  struct smap_region *regs = (struct smap_region *)kalloc();
  if (regs == 0)
    return -1;

  struct smap_summary sum;
  if (proc_collect_smaps(f->proc_pid, regs, max_regs, &sum) < 0) {
    kfree(regs);
    return -1;
  }

  ps_printf(ps, "VA_START           VA_END             SIZE_K  TYPE  STATE  PERM\n");

  for (int i = 0; i < sum.count; i++) {
    uint64 kb = (regs[i].end - regs[i].start) / 1024;
    const char *tstr = regs[i].is_super ? "2M  " : "4K  ";
    const char *sstr = "LAZY ";
    if (regs[i].state == SMAP_RAM)
      sstr = "RAM  ";
    else if (regs[i].state == SMAP_SWAP)
      sstr = "SWAP ";
    else if (regs[i].state == SMAP_GUARD)
      sstr = "GUARD";

    char pstr[5];
    pstr[0] = (regs[i].perms & PTE_R) ? 'R' : '-';
    pstr[1] = (regs[i].perms & PTE_W) ? 'W' : '-';
    pstr[2] = (regs[i].perms & PTE_X) ? 'X' : '-';
    pstr[3] = (regs[i].perms & PTE_U) ? 'U' : '-';
    pstr[4] = '\0';

    char szbuf[16], tmp[16];
    int n = 0, j = 0;
    uint64 v = kb;
    do {
      tmp[n++] = (char)('0' + (v % 10));
      v /= 10;
    } while (v != 0);
    while (--n >= 0)
      szbuf[j++] = tmp[n];
    szbuf[j++] = 'K';
    while (j < 7)
      szbuf[j++] = ' ';
    szbuf[j] = '\0';

    ps_printf(ps, "%p %p %s %s  %s  %s\n",
              regs[i].start, regs[i].end, szbuf, tstr, sstr, pstr);
  }

  kfree(regs);

  if (sum.truncated)
    ps_printf(ps, "... (truncated)\n");

  ps_printf(ps, "\nSummary: Total=%uK RSS=%uK Huge=%uK Swapped=%uK Lazy=%uK\n",
            sum.total_kb, sum.rss_kb, sum.huge_kb, sum.swap_kb, sum.lazy_kb);
  return 0;
}

static int
procfs_emit(struct file *f, struct pstream *ps)
{
  switch (f->proc_node) {
  case PROC_ROOT:          return build_root_dir(ps);
  case PROC_PID_DIR:       return build_pid_dir(f, ps);
  case PROC_MEMINFO:       return build_meminfo(ps);
  case PROC_SWAPINFO:      return build_swapinfo(ps);
  case PROC_UPTIME:        return build_uptime(ps);
  case PROC_SHEBANG_DEPTH: ps_printf(ps, "%d\n", get_shebang_depth()); return 0;
  case PROC_HUGE_ENABLE:   ps_printf(ps, "%d\n", huge_enable ? 1 : 0); return 0;
  case PROC_SWAP_ENABLE:   ps_printf(ps, "%d\n", swap_enable ? 1 : 0); return 0;
  case PROC_PID_STATUS:    return build_pid_status(f, ps);
  case PROC_PID_SMAPS:     return build_pid_smaps(f, ps);
  default:                 return -1;
  }
}

int
procfs_open(const char *path, int omode, struct file *f)
{
  enum proc_node_type node = PROC_NONE;
  int pid = 0;
  int node_writable = 0;
  int acc = omode & 3;

  if (resolve_proc_path(path, &node, &pid, &node_writable) < 0)
    return -1;

  if ((acc == O_WRONLY || acc == O_RDWR) && !node_writable)
    return -1;

  f->type = FD_PROC;
  f->readable = (char)(acc == O_RDONLY || acc == O_RDWR);
  f->writable = (char)(acc == O_WRONLY || acc == O_RDWR);
  f->off = 0;
  f->ip = 0;
  f->pipe = 0;
  f->major = 0;
  f->proc_node = (short)node;
  f->proc_pid = pid;
  return 0;
}

int
procfs_stat(struct file *f, struct stat *st)
{
  int slot = (f->proc_pid > 0) ? find_proc_slot(f->proc_pid) : -1;

  st->dev = PROCDEV;
  st->ino = node_inum((enum proc_node_type)f->proc_node, slot);
  st->nlink = 1;
  st->type = (f->proc_node == PROC_ROOT || f->proc_node == PROC_PID_DIR) ? T_DIR : T_FILE;
  st->size = 0;
  return 0;
}

int
procfs_read(struct file *f, uint64 addr, int n)
{
  if (n == 0)
    return 0;

  struct pstream ps = {
    .dst = addr,
    .off = f->off,
    .cap = (uint)n,
  };

  if (procfs_emit(f, &ps) < 0)
    return -1;
  ps_flush(&ps);
  if (ps.err < 0)
    return -1;

  f->off += ps.copied;
  return (int)ps.copied;
}

int
procfs_write(struct file *f, uint64 addr, int n)
{
  char kbuf[64];

  if (n < 0 || n >= (int)sizeof(kbuf))
    return -1;
  if (n > 0 && either_copyin(kbuf, 1, addr, (uint64)n) < 0)
    return -1;
  kbuf[n] = '\0';

  int val;
  switch (f->proc_node) {
  case PROC_SHEBANG_DEPTH:
    if (parse_uint(kbuf, n, 0, &val) < 0 || set_shebang_depth(val) < 0)
      return -1;
    return n;
  case PROC_HUGE_ENABLE:
    if (parse_uint(kbuf, n, 0, &val) < 0 || (val != 0 && val != 1))
      return -1;
    huge_enable = val;
    return n;
  case PROC_SWAP_ENABLE:
    if (parse_uint(kbuf, n, 0, &val) < 0 || (val != 0 && val != 1))
      return -1;
    swap_enable = val;
    return n;
  default:
    return -1;
  }
}
