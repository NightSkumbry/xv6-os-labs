#include "param.h"
#include "types.h"
#include "memlayout.h"
#include "elf.h"
#include "riscv.h"
#include "defs.h"
#include "spinlock.h"
#include "proc.h"
#include "fs.h"
#include "swap.h"

/*
 * the kernel's page table.
 */
pagetable_t kernel_pagetable;

extern char etext[]; // kernel.ld sets this to end of kernel code.

extern char trampoline[]; // trampoline.S

// Make a direct-map page table for the kernel.
pagetable_t
kvmmake(void)
{
  pagetable_t kpgtbl;

  kpgtbl = (pagetable_t)kalloc();
  memset(kpgtbl, 0, PGSIZE);

  // uart registers
  kvmmap(kpgtbl, UART0, UART0, PGSIZE, PTE_R | PTE_W);

  // virtio mmio disk interface
  kvmmap(kpgtbl, VIRTIO0, VIRTIO0, PGSIZE, PTE_R | PTE_W);

  // virtio mmio swap disk interface
  kvmmap(kpgtbl, VIRTIO1, VIRTIO1, PGSIZE, PTE_R | PTE_W);

  // PLIC
  kvmmap(kpgtbl, PLIC, PLIC, 0x4000000, PTE_R | PTE_W);

  // map kernel text executable and read-only.
  kvmmap(kpgtbl, KERNBASE, KERNBASE, (uint64)etext - KERNBASE, PTE_R | PTE_X);

  // map kernel data and the physical RAM we'll make use of.
  kvmmap(kpgtbl, (uint64)etext, (uint64)etext, PHYSTOP - (uint64)etext,
         PTE_R | PTE_W);

  // map the trampoline for trap entry/exit to
  // the highest virtual address in the kernel.
  kvmmap(kpgtbl, TRAMPOLINE, (uint64)trampoline, PGSIZE, PTE_R | PTE_X);

  // allocate and map a kernel stack for each process.
  proc_mapstacks(kpgtbl);

  return kpgtbl;
}

// add a mapping to the kernel page table.
// only used when booting.
// does not flush TLB or enable paging.
void
kvmmap(pagetable_t kpgtbl, uint64 va, uint64 pa, uint64 sz, int perm)
{
  if (mappages(kpgtbl, va, sz, pa, perm) != 0)
    panic("kvmmap");
}

// Initialize the kernel_pagetable, shared by all CPUs.
void
kvminit(void)
{
  kernel_pagetable = kvmmake();
}

// Switch the current CPU's h/w page table register to
// the kernel's page table, and enable paging.
void
kvminithart()
{
  // wait for any previous writes to the page table memory to finish.
  sfence_vma();

  w_satp(MAKE_SATP(kernel_pagetable));

  // flush stale entries from the TLB.
  sfence_vma();
}


static pte_t *
walk_internal(pagetable_t pagetable, uint64 va, int alloc, int target_level, int stop_on_super)
{
  if (va >= MAXVA)
    panic("walk");

  for (int level = 2; level > target_level; level--) {
    pte_t *pte = &pagetable[PX(level, va)];

    if (*pte & PTE_V) {
      if (*pte & PTE_SUPER)
        return stop_on_super ? pte : 0;
      pagetable = (pagetable_t)PTE2PA(*pte);
    } else {
      if (!alloc || (pagetable = (pde_t *)kalloc()) == 0)
        return 0;
      memset(pagetable, 0, PGSIZE);
      *pte = PA2PTE(pagetable) | PTE_V;
    }
  }
  return &pagetable[PX(target_level, va)];
}

pte_t *
walk_levels(pagetable_t pagetable, uint64 va, int alloc, int target_level)
{
  return walk_internal(pagetable, va, alloc, target_level, 0);
}

// Return the address of the PTE in page table pagetable
// that corresponds to virtual address va.  If alloc!=0,
// create any required page-table pages.
//
// The risc-v Sv39 scheme has three levels of page-table
// pages. A page-table page contains 512 64-bit PTEs.
// A 64-bit virtual address is split into five fields:
//   39..63 -- must be zero.
//   30..38 -- 9 bits of level-2 index.
//   21..29 -- 9 bits of level-1 index.
//   12..20 -- 9 bits of level-0 index.
//    0..11 -- 12 bits of byte offset within the page.
pte_t *
walk(pagetable_t pagetable, uint64 va, int alloc)
{
  return walk_internal(pagetable, va, alloc, 0, 1);
}

// Look up a virtual address, return the physical address,
// or 0 if not mapped.
// Can only be used to look up user pages.
uint64
walkaddr_pin(pagetable_t pagetable, uint64 va, int perm)
{
  pte_t *pte;
  uint64 pa;
  int req = PTE_U | perm;

  if (va >= MAXVA)
    return 0;

  if ((pte = walk(pagetable, va, 0)) == 0)
    return 0;

  pa = swap_pin_pte(pte);
  if (pa == 0) {
    if ((*pte & PTE_SWAP) == 0 || (*pte & req) != req)
      return 0;
    return swap_in(pagetable, PGROUNDDOWN(va), pte, 1);
  }

  if ((*pte & req) != req) {
    swap_unpin_pa(pa);
    return 0;
  }
  if (*pte & PTE_SUPER)
    return pa | (PGROUNDDOWN(va) & (SUPERPGSIZE - 1));
  return pa;
}

// Create PTEs for virtual addresses starting at va that refer to
// physical addresses starting at pa.
// va and size MUST be page-aligned.
// Returns 0 on success, -1 if walk() couldn't
// allocate a needed page-table page.
int
mappages(pagetable_t pagetable, uint64 va, uint64 size, uint64 pa, int perm)
{
  uint64 a, last;
  pte_t *pte;

  if ((va % PGSIZE) != 0)
    panic("mappages: va not aligned");

  if ((size % PGSIZE) != 0)
    panic("mappages: size not aligned");

  if (size == 0)
    panic("mappages: size");

  a = va;
  last = va + size - PGSIZE;
  for (;;) {
    if ((pte = walk(pagetable, a, 1)) == 0)
      return -1;
    if (*pte & PTE_V)
      panic("mappages: remap");
    *pte = PA2PTE(pa) | perm | PTE_V;
    if (a == last)
      break;
    a += PGSIZE;
    pa += PGSIZE;
  }
  return 0;
}

// Create PTE for virtual address va that refer to
// physical address pa.
// both va and pa MUST be superpage-aligned.
// Returns 0 on success, -1 if walk() couldn't
// allocate a needed page-table page.
int
mapsuperpage(pagetable_t pagetable, uint64 va, uint64 pa, int perm)
{
  pte_t *pte;

  if ((va % SUPERPGSIZE) != 0)
    panic("mapsuperpage: va not aligned");
  if ((pa % SUPERPGSIZE) != 0)
    panic("mapsuperpage: pa not alignet");

  if ((pte = walk_levels(pagetable, va, 1, 1)) == 0)
    return -1;
  if (*pte & PTE_V) {
    if (*pte & PTE_SUPER)
      panic("mapsuperpage: remap");
    pagetable_t l0 = (pagetable_t)PTE2PA(*pte);
    for (int i = 0; i < 512; i++) {
      if (l0[i] & (PTE_V | PTE_SWAP))
        panic("mapsuperpage: remap");
    }
    kfree(l0); // this is an empty table page
  }
  *pte = PA2PTE(pa) | perm | PTE_V | PTE_SUPER;

  return 0;
}

// create an empty user page table.
// returns 0 if out of memory.
pagetable_t
uvmcreate()
{
  pagetable_t pagetable;
  pagetable = (pagetable_t)kalloc();
  if (pagetable == 0)
    return 0;
  memset(pagetable, 0, PGSIZE);
  return pagetable;
}

// Remove npages of mappings starting from va. va must be
// page-aligned. It's OK if the mappings don't exist.
// Optionally free the physical memory.
// returns -1 jnly if demotion is imposible otherwise 0
int
uvmunmap(pagetable_t pagetable, uint64 va, uint64 npages, int do_free)
{
  uint64 a;
  pte_t *pte;

  if ((va % PGSIZE) != 0)
    panic("uvmunmap: not aligned");

  for (a = va; a < va + npages * PGSIZE; a += PGSIZE) {
    if ((pte = walk(pagetable, a, 0)) == 0)
      continue;
    uint64 pa = swap_pin_pte(pte);
    if (pa == 0) {
      if (*pte & PTE_SWAP) {
        if (do_free)
          slot_free(*pte >> 10);
        *pte = 0;
      }
      continue;
    }

    if (*pte & PTE_SUPER) {
      if ((a % SUPERPGSIZE) == 0 && a + SUPERPGSIZE <= va + npages * PGSIZE) { // if full superpage unmap
        if (do_free) {
          superfree((void *)pa);
        }
        *pte = 0;
        a += SUPERPGSIZE - PGSIZE;
        continue;
      }
      // if demotion
      int j;
      char *mem;

      int flags = PTE_FLAGS(*pte) & ~PTE_SUPER;
      int keep = (a % SUPERPGSIZE) / PGSIZE;
      pagetable_t new_table = (pagetable_t)kalloc();
      if (new_table == 0)
        return -1;
      memset(new_table, 0, PGSIZE);

      for (j = 0; j < keep; j++) {
        mem = kalloc();
        if (mem == 0)
          goto bad_superpage;
        memmove(mem, (char *)(pa + j * PGSIZE), PGSIZE);
        new_table[j] = PA2PTE(mem) | flags;
      }
      *pte = PA2PTE(new_table) | PTE_V;
      uint64 super_va = SUPERPGROUNDDOWN(a);
      for (j = 0; j < keep; j++)
        swap_register_addr(PTE2PA(new_table[j]), pagetable, super_va + (uint64)j * PGSIZE, SWAPPABLE);

      if (do_free)
        superfree((void *)pa);

      a = SUPERPGROUNDDOWN(a) + SUPERPGSIZE - PGSIZE;
      continue;

bad_superpage:
      for (uint64 i = 0; i < 512; i++) {
        if (new_table[i] & PTE_V)
          kfree((void *)PTE2PA(new_table[i]));
      }
      kfree(new_table);
      return -1;
    }

    *pte = 0;
    swap_unpin_pa(pa);
    if (do_free) {
      swap_unregister_addr(pa);
      kfree((void *)pa);
    }
    *pte = 0;
  }

  return 0;
}

// Allocate PTEs and physical memory to grow a process from oldsz to
// newsz, which need not be page aligned.  Returns new size or 0 on error.
uint64
uvmalloc(pagetable_t pagetable, uint64 oldsz, uint64 newsz, int xperm)
{
  char *mem;
  uint64 a;

  if (newsz < oldsz)
    return oldsz;

  oldsz = PGROUNDUP(oldsz);
  for (a = oldsz; a < newsz; a += PGSIZE) {
    if (a % SUPERPGSIZE == 0 && a + SUPERPGSIZE <= newsz && (mem = superalloc()) != 0) {
      memset(mem, 0, SUPERPGSIZE);
      if (mapsuperpage(pagetable, a, (uint64)mem,  PTE_R | PTE_U | xperm) != 0) {
        superfree(mem);
        uvmdealloc(pagetable, a, oldsz);
        return 0;
      }
      a += SUPERPGSIZE - PGSIZE;
      continue;
    }

    mem = kalloc();
    if (mem == 0) {
      uvmdealloc(pagetable, a, oldsz);
      return 0;
    }
    memset(mem, 0, PGSIZE);
    if (mappages(pagetable, a, PGSIZE, (uint64)mem, PTE_R | PTE_U | xperm) !=
        0) {
      kfree(mem);
      uvmdealloc(pagetable, a, oldsz);
      return 0;
    }
    swap_register_addr((uint64)mem, pagetable, a, SWAPPABLE);
  }
  return newsz;
}

// Deallocate user pages to bring the process size from oldsz to
// newsz.  oldsz and newsz need not be page-aligned, nor does newsz
// need to be less than oldsz.  oldsz can be larger than the actual
// process size.  Returns the new process size.
uint64
uvmdealloc(pagetable_t pagetable, uint64 oldsz, uint64 newsz)
{
  if (newsz >= oldsz)
    return oldsz;

  if (PGROUNDUP(newsz) < PGROUNDUP(oldsz)) {
    int npages = (PGROUNDUP(oldsz) - PGROUNDUP(newsz)) / PGSIZE;
    if (uvmunmap(pagetable, PGROUNDUP(newsz), npages, 1) < 0)
      return -1;
  }

  return newsz;
}

// Recursively free page-table pages.
// All leaf mappings must already have been removed.
void
freewalk(pagetable_t pagetable)
{
  // there are 2^9 = 512 PTEs in a page table.
  for (int i = 0; i < 512; i++) {
    pte_t pte = pagetable[i];
    if ((pte & PTE_V) && (pte & (PTE_R | PTE_W | PTE_X)) == 0) {
      // this PTE points to a lower-level page table.
      uint64 child = PTE2PA(pte);
      freewalk((pagetable_t)child);
      pagetable[i] = 0;
    } else if (pte & PTE_V) {
      panic("freewalk: leaf");
    }
  }
  kfree((void *)pagetable);
}

// Free user memory pages,
// then free page-table pages.
void
uvmfree(pagetable_t pagetable, uint64 sz)
{
  if (sz > 0)
    uvmunmap(pagetable, 0, PGROUNDUP(sz) / PGSIZE, 1);
  freewalk(pagetable);
}

// Given a parent process's page table, copy
// its memory into a child's page table.
// Copies both the page table and the
// physical memory.
// returns 0 on success, -1 on failure.
// frees any allocated pages on failure.
int
uvmcopy(pagetable_t old, pagetable_t new, uint64 sz)
{
  pte_t *pte;
  uint64 pa, i;
  uint flags;
  char *mem;

  for (i = 0; i < sz; i += PGSIZE) {
    if ((pte = walk(old, i, 0)) == 0)
      continue; // page table entry hasn't been allocated
    pa = swap_pin_pte(pte);
    if (pa == 0) {
      if (!(*pte & PTE_SWAP))
        continue; // emty page
      int slot = *pte >> 10;
      flags = PTE_FLAGS(*pte) & (PTE_R | PTE_W | PTE_X | PTE_U);
      mem = kalloc();
      virtio_disk_rw_page((uint64)mem, slot, 0);
      if (flags & PTE_X)
        icache_fence();
      mappages(new, i, PGSIZE, (uint64)mem, flags);
      swap_register_addr((uint64)mem, new, i, SWAPPABLE);
      continue;
    }
    if (i % SUPERPGSIZE == 0 && (*pte & PTE_SUPER) && (mem = superalloc()) != 0) {
      // so it is superpage and we can superalloc
      flags = PTE_FLAGS(*pte) & ~PTE_SUPER;
      memmove(mem, (char *)pa, SUPERPGSIZE);
      if (mapsuperpage(new, i, (uint64)mem, flags) != 0) {
        superfree(mem);
        goto err;
      }

      i += SUPERPGSIZE - PGSIZE;
      continue;
    }
    if (*pte & PTE_SUPER) {
      // so it is superpage in origin but couldnt superalloc so fallback needed
      pa |= (PGROUNDDOWN(i) & (SUPERPGSIZE - 1));
    }

    flags = PTE_FLAGS(*pte) & ~PTE_SUPER;
    if ((mem = kalloc()) == 0) {
      swap_unpin_pa(pa);
      goto err;
    }
    memmove(mem, (char *)pa, PGSIZE);
    swap_unpin_pa(pa);
    if (mappages(new, i, PGSIZE, (uint64)mem, flags) != 0) {
      kfree(mem);
      goto err;
    }
    swap_register_addr((uint64)mem, new, i, SWAPPABLE);
  }
  return 0;

err:
  uvmunmap(new, 0, i / PGSIZE, 1);
  return -1;
}

// mark a PTE invalid for user access.
// used by exec for the user stack guard page.
void
uvmclear(pagetable_t pagetable, uint64 va)
{
  pte_t *pte;

  pte = walk(pagetable, va, 0);
  if (pte == 0)
    panic("uvmclear");
  *pte &= ~PTE_U;
}

// Copy from kernel to user.
// Copy len bytes from src to virtual address dstva in a given page table.
// Return 0 on success, -1 on error.
int
copyout(pagetable_t pagetable, uint64 psz, uint64 dstva, char *src, uint64 len)
{
  uint64 n, va0, pa0;

  while (len > 0) {
    va0 = PGROUNDDOWN(dstva);
    if (va0 >= MAXVA)
      return -1;

    pa0 = walkaddr_pin(pagetable, va0, PTE_W);
    if (pa0 == 0) {
      if ((pa0 = vmfault(pagetable, psz, va0, 0, 1)) == 0) {
        return -1;
      }
    }

    n = PGSIZE - (dstva - va0);
    if (n > len)
      n = len;
    memmove((void *)(pa0 + (dstva - va0)), src, n);
    swap_unpin_pa(pa0);

    len -= n;
    src += n;
    dstva = va0 + PGSIZE;
  }
  return 0;
}

// Copy from user to kernel.
// Copy len bytes to dst from virtual address srcva in a given page table.
// Return 0 on success, -1 on error.
int
copyin(pagetable_t pagetable, uint64 psz, char *dst, uint64 srcva, uint64 len)
{
  uint64 n, va0, pa0;

  while (len > 0) {
    va0 = PGROUNDDOWN(srcva);
    pa0 = walkaddr_pin(pagetable, va0, PTE_R);
    if (pa0 == 0) {
      if ((pa0 = vmfault(pagetable, psz, va0, 1, 1)) == 0) {
        return -1;
      }
    }
    n = PGSIZE - (srcva - va0);
    if (n > len)
      n = len;
    memmove(dst, (void *)(pa0 + (srcva - va0)), n);
    swap_unpin_pa(pa0);

    len -= n;
    dst += n;
    srcva = va0 + PGSIZE;
  }
  return 0;
}

// Copy a null-terminated string from user to kernel.
// Copy bytes to dst from virtual address srcva in a given page table,
// until a '\0', or max.
// Return 0 on success, -1 on error.
int
copyinstr(pagetable_t pagetable, uint64 psz, char *dst, uint64 srcva,
          uint64 max)
{
  uint64 n, va0, pa0;
  int got_null = 0;

  while (got_null == 0 && max > 0) {
    va0 = PGROUNDDOWN(srcva);
    pa0 = walkaddr_pin(pagetable, va0, PTE_R);
    if (pa0 == 0) {
      if ((pa0 = vmfault(pagetable, psz, va0, 1, 1)) == 0) {
        return -1;
      }
    }
    n = PGSIZE - (srcva - va0);
    if (n > max)
      n = max;

    char *p = (char *)(pa0 + (srcva - va0));
    while (n > 0) {
      if (*p == '\0') {
        *dst = '\0';
        got_null = 1;
        break;
      } else {
        *dst = *p;
      }
      --n;
      --max;
      p++;
      dst++;
    }
    swap_unpin_pa(pa0);

    srcva = va0 + PGSIZE;
  }
  if (got_null) {
    return 0;
  } else {
    return -1;
  }
}

// allocate and map user memory if process is referencing a page
// that was lazily allocated in sys_sbrk().
// returns 0 if va is invalid or already mapped, or if
// out of physical memory, and physical address if successful.
uint64
vmfault(pagetable_t pagetable, uint64 psz, uint64 va, int read, int pin)
{
  uint64 mem;

  if (va >= psz)
    return 0;
  va = PGROUNDDOWN(va);
  pte_t *pte = walk(pagetable, va, 0);
  if (pte != 0) {
    if (*pte & PTE_V)
      return 0;
    if (*pte & PTE_SWAP) {
  	  int perm = PTE_U | (read ? PTE_R : PTE_W);
      if ((*pte & perm) != perm)
        return 0;
      return swap_in(pagetable, va, pte, pin);
	  }
  }
  if (ismapped(pagetable, va)) {
    return 0;
  }
  mem = (uint64)kalloc();
  if (mem == 0)
    return 0;
  memset((void *)mem, 0, PGSIZE);
  if (mappages(pagetable, va, PGSIZE, mem, PTE_W | PTE_U | PTE_R) != 0) {
    kfree((void *)mem);
    return 0;
  }
  swap_register_addr(mem, pagetable, va, SWAPPABLE | (pin ? PINNED : 0));
  return mem;
}

int
ismapped(pagetable_t pagetable, uint64 va)
{
  pte_t *pte = walk(pagetable, va, 0);
  return (pte != 0 && ((*pte & PTE_V) || (*pte & PTE_SWAP)));
}


// syscall sys_pgpte

uint64
sys_pgpte(void) {
  uint64 va;
  int level;

  argaddr(0, &va);
  argint(1, &level);

  if (va >= MAXVA || level < 0 || level > 2)
    return 0;

  pte_t *pte = walk_levels(myproc()->pagetable, va, 0, level);
  if (pte == 0)
    return 0;
  return *pte;
}
