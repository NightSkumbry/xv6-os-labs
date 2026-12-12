#ifndef KERNEL_PROCFS_H
#define KERNEL_PROCFS_H

#define PROCFS_PID_SLOT_STRIDE 16

enum proc_node_type {
  PROC_NONE = 0,
  PROC_ROOT,
  PROC_MEMINFO,
  PROC_SWAPINFO,
  PROC_UPTIME,
  PROC_SHEBANG_DEPTH,
  PROC_HUGE_ENABLE,
  PROC_SWAP_ENABLE,
  PROC_PID_DIR,
  PROC_PID_STATUS,
  PROC_PID_SMAPS,
};

#define SMAP_MAX_REGIONS 128

enum smap_state {
  SMAP_LAZY = 0,
  SMAP_RAM = 1,
  SMAP_SWAP = 2,
  SMAP_GUARD = 3,
};

struct smap_region {
  uint64 start;
  uint64 end;
  short is_super;
  short state;
  short perms;
};

struct smap_summary {
  uint64 total_kb;
  uint64 rss_kb;
  uint64 huge_kb;
  uint64 swap_kb;
  uint64 lazy_kb;
  int count;
  int truncated;
};

struct proc_status_info {
  char name[16];
  int pid;
  int ppid;
  int state;
  int killed;
  uint64 sz;
  uint64 chan;
  int open_fds;
};

#endif
