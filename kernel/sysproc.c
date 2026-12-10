#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "proc.h"
#include "vm.h"

uint64
sys_exit(void)
{
  int n;
  argint(0, &n);
  kexit(n);
  return 0; // not reached
}

uint64
sys_getpid(void)
{
  return myproc()->pid;
}

uint64
sys_fork(void)
{
  return kfork();
}

uint64
sys_wait(void)
{
  uint64 p;
  argaddr(0, &p);
  return kwait(p);
}

uint64
sys_sbrk(void)
{
  uint64 addr;
  int t;
  int n;

  argint(0, &n);
  argint(1, &t);
  addr = myproc()->sz;

  if (t == SBRK_EAGER || n < 0) {
    if (growproc(n) < 0) {
      return -1;
    }
  } else {
    // Lazily allocate memory for this process: increase its memory
    // size but don't allocate memory. If the processes uses the
    // memory, vmfault() will allocate it.
    if (addr + n < addr)
      return -1;
    if (addr + n > TRAPFRAME)
      return -1;
    myproc()->sz += n;
  }
  return addr;
}

uint64
sys_pause(void)
{
  int n;
  uint ticks0;

  argint(0, &n);
  if (n < 0)
    n = 0;
  acquire(&tickslock);
  ticks0 = ticks;
  while (ticks - ticks0 < n) {
    if (killed(myproc())) {
      release(&tickslock);
      return -1;
    }
    sleep_prepare(&ticks);
    release(&tickslock);
    sleep();
    acquire(&tickslock);
  }
  release(&tickslock);
  return 0;
}

uint64
sys_kill(void)
{
  int pid;

  argint(0, &pid);
  return kkill(pid);
}

// return how many clock tick interrupts have occurred
// since start.
uint64
sys_uptime(void)
{
  uint xticks;

  acquire(&tickslock);
  xticks = ticks;
  release(&tickslock);
  return xticks;
}

uint64
sys_swap_stats(void)
{
  int what;
  argint(0, &what);

  if (what == 0)
    return free_ram_pages();
  if (what == 1)
    return free_swap_pages();
  return (uint64)-1;
}

uint64
sys_swap_balloon(void)
{
  int keep_ram_pages, reserve_swap_slots;
  argint(0, &keep_ram_pages);
  argint(1, &reserve_swap_slots);

  if (keep_ram_pages < 0 || reserve_swap_slots < 0)
    return -1;

  struct proc *p = myproc();
  uint64 oldsz = p->sz;
  uint64 start_va = PGROUNDUP(oldsz);
  uint64 va = start_va;

  // Reserve swap slots first while RAM is still plentiful for page-table allocations.
  for (int i = 0; i < reserve_swap_slots; i++) {
    if (va + PGSIZE > TRAPFRAME)
      goto bad;
    pte_t *pte = walk(p->pagetable, va, 1);
    if (pte == 0)
      goto bad;
    int slot = slot_alloc();
    if (slot < 0)
      goto bad;
    *pte = ((uint64)slot << 10) | PTE_SWAP;
    va += PGSIZE;
    p->sz = va;
  }

  // Drain free 4KB RAM down to keep_ram_pages with unregistered ballast pages.
  while (free_ram_pages() > (uint64)keep_ram_pages) {
    if (va + PGSIZE > TRAPFRAME)
      goto bad;
    char *mem = kalloc();
    if (mem == 0)
      goto bad;
    if (mappages(p->pagetable, va, PGSIZE, (uint64)mem, PTE_R | PTE_W | PTE_U) != 0) {
      kfree(mem);
      goto bad;
    }
    va += PGSIZE;
    p->sz = va;
  }

  return 0;

bad:
  if (va > start_va)
    uvmunmap(p->pagetable, start_va, (va - start_va) / PGSIZE, 1);
  p->sz = oldsz;
  return -1;
}
