#include "types.h"
#include "riscv.h"
#include "memlayout.h"
#include "swap.h"
#include "param.h"
#include "defs.h"
#include "spinlock.h"


static struct {
  struct spinlock lock;
  struct phys_page_info pages[PHYSPAGES];
  uint clock_hand;
  uint64 swap_out_total;
  uint64 swap_in_total;
  uint64 clock_passes;
} coremap;

static struct {
  struct spinlock lock;
  uint64 bitmap[BITMAP_CHUNKS];
  uint free_count;
} slotmap;

void
swapinit(void)
{
  // coremap init
  initlock(&coremap.lock, "coremap");
  memset(coremap.pages, 0, sizeof(coremap.pages));
  coremap.clock_hand = 0;
  coremap.swap_out_total = 0;
  coremap.swap_in_total = 0;
  coremap.clock_passes = 0;

  // slotmap init
  initlock(&slotmap.lock, "slotmap");
  memset(slotmap.bitmap, 0, sizeof(slotmap.bitmap));
  slotmap.free_count = SWAP_SLOTS;
}

// search for free slot in bitmap
// return slot number
// return -1 if can't
int
slot_alloc()
{
  acquire(&slotmap.lock);
  if (slotmap.free_count == 0) {
    release(&slotmap.lock);
    return -1;
  }

  uint64 chunk;

  for (uint i = 0; i < BITMAP_CHUNKS; i++) {
    chunk = slotmap.bitmap[i];

    // check for not having free address in chunk
    if (chunk == ~0ULL)
      continue;

    for (uint b = 0; b < 64; b++) {
      if ((chunk & (1ULL << b)) == 0) {
        slotmap.bitmap[i] = chunk | (1ULL << b);
        slotmap.free_count--;
        release(&slotmap.lock);
        return i * 64 + b;
      }
    }
  }

  release(&slotmap.lock);
  return -1;
}

void
slot_free(int slot)
{
  if (slot < 0 || slot >= SWAP_SLOTS)
    panic("slot_free: range");

  uint i = slot / 64;
  uint64 mask = 1ULL << (slot % 64);

  acquire(&slotmap.lock);
  if ((slotmap.bitmap[i] & mask) == 0)
    panic("slot_free: already free");
  slotmap.bitmap[i] &= ~mask;
  slotmap.free_count++;
  release(&slotmap.lock);
}

void
swap_register_addr(uint64 pa, pagetable_t pt, uint64 va, int perm)
{
  if (pa < KERNBASE || pa >= PGSTOP)
    panic("swap_register_addr: range");
  if ((va % PGSIZE) != 0)
    panic("swap_register_addr: not aligned");

  uint64 pai = PA2IDX(pa);
  acquire(&coremap.lock);

  if (coremap.pages[pai].pagetable != 0) {
    release(&coremap.lock);
    panic("swap_register_addr: reregister");
  }

  coremap.pages[pai].pagetable = pt;
  coremap.pages[pai].va = va | (perm & (SWAPPABLE | PINNED));

  release(&coremap.lock);
}

void
swap_unregister_addr(uint64 pa)
{
  if (pa < KERNBASE || pa >= PGSTOP)
    return;

  uint64 pai = PA2IDX(pa);
  acquire(&coremap.lock);

  while (coremap.pages[pai].va & PINNED) {
    sleep_prepare(&coremap.pages[pai]);
    release(&coremap.lock);
    sleep();
    acquire(&coremap.lock);
  }

  coremap.pages[pai].pagetable = 0;
  coremap.pages[pai].va = 0;
  release(&coremap.lock);
}

// return pa of pte entry or 0 if empty or swapped
uint64
swap_pin_pte(pte_t *pte)
{
  for (;;) {
    acquire(&coremap.lock);
    pte_t entry = *pte;
    if ((entry & PTE_V) == 0) {
      release(&coremap.lock);
      return 0;
    }
    uint64 pa = PTE2PA(entry);
    if ((entry & PTE_SUPER) == 0 && pa >= KERNBASE && pa < PGSTOP &&
        coremap.pages[PA2IDX(pa)].pagetable != 0) {
      struct phys_page_info *page = &coremap.pages[PA2IDX(pa)];
      if (page->va & PINNED) {
        sleep_prepare(page);
        release(&coremap.lock);
        sleep();
        continue;
      }
      page->va |= PINNED;
    }
    release(&coremap.lock);
    return pa;
  }
}

void
swap_unpin_pa(uint64 pa)
{
  if (pa < KERNBASE || pa >= PGSTOP)
    return;

  uint64 pai = PA2IDX(pa);
  acquire(&coremap.lock);

  if (coremap.pages[pai].pagetable == 0) {
    release(&coremap.lock);
    return;
  }

  if ((coremap.pages[pai].va & PINNED) == 0) {
    release(&coremap.lock);
    panic("swap_unpin_pa: unpinned");
  }

  coremap.pages[pai].va &= ~PINNED;
  wakeup(&coremap.pages[pai]);
  release(&coremap.lock);
}

void *
swap_out(void)
{
  int pass, step;
  uint idx = 0;
  struct phys_page_info *page = 0;
  pte_t *pte = 0;
  int slot;
  uint64 pa, flags;

  acquire(&coremap.lock);

  // 3-pass Clock:
  // pass 0: non-executable pages with PTE_A == 0 (clear PTE_A on hot data)
  // pass 1: any swappable page with PTE_A == 0 (clear stale PTE_A on PTE_X too)
  // pass 2: fallback, first available swappable page
  for (pass = 0; pass < 3; pass++) {
    coremap.clock_passes++;
    for (step = 0; step < PHYSPAGES; step++) {
      idx = (coremap.clock_hand + step) % PHYSPAGES;
      page = &coremap.pages[idx];
      if (!(page->va & SWAPPABLE) || (page->va & PINNED))
        continue;

      pte = walk(page->pagetable, PGROUNDDOWN(page->va), 0);
      if (!pte || !(*pte & PTE_V) || (*pte & PTE_SUPER))
        continue;
      if (pass == 0 && (*pte & PTE_X))
        continue;
      if (pass < 2 && (*pte & PTE_A)) {
        *pte &= ~PTE_A;
        sfence_vma();
        continue;
      }

      goto found;
    }
  }

  release(&coremap.lock);
  return 0;

found:
  if ((slot = slot_alloc()) < 0) {
    release(&coremap.lock);
    return 0;
  }

  coremap.clock_hand = (idx + 1) % PHYSPAGES;
  coremap.swap_out_total++;
  page->va |= PINNED;
  pa = PTE2PA(*pte);
  flags = PTE_FLAGS(*pte) & (PTE_R | PTE_W | PTE_X | PTE_U);
  *pte = ((uint64)slot << 10) | flags | PTE_SWAP;
  sfence_vma();
  release(&coremap.lock);

  virtio_disk_rw_page(pa, slot, 1);

  acquire(&coremap.lock);
  page->va = 0;
  page->pagetable = 0;
  wakeup(page);
  release(&coremap.lock);

  return (void *)pa;
}

uint64
swap_in(pagetable_t pagetable, uint64 va, pte_t *pte, int pin) {
  if (pte == 0 || (*pte & PTE_V) || !(*pte & PTE_SWAP)) {
    return 0;
  }
  va = PGROUNDDOWN(va);
  uint64 slot = *pte >> 10;
  uint64 flags = PTE_FLAGS(*pte) & (PTE_R | PTE_W | PTE_X | PTE_U);
  char *mem;
  if ((mem = kalloc()) == 0)
    return 0;

  virtio_disk_rw_page((uint64)mem, slot, 0);

  if (flags & PTE_X)
    icache_fence();
  *pte = PA2PTE(mem) | flags | PTE_V | PTE_A; sfence_vma();
  slot_free(slot);
  swap_register_addr((uint64)mem, pagetable, va, SWAPPABLE | (pin ? PINNED : 0));

  acquire(&coremap.lock);
  coremap.swap_in_total++;
  release(&coremap.lock);

  return (uint64)mem;
}

void
swap_get_stats(struct swap_stats *st)
{
  st->swap_total = SWAP_SLOTS;
  st->swap_free = free_swap_pages();
  st->swap_used = st->swap_total - st->swap_free;
  st->coremap_pages = PHYSPAGES;

  uint64 swappable = 0;
  uint64 pinned = 0;

  acquire(&coremap.lock);
  for (uint i = 0; i < PHYSPAGES; i++) {
    if (coremap.pages[i].pagetable != 0) {
      if (coremap.pages[i].va & SWAPPABLE)
        swappable++;
      if (coremap.pages[i].va & PINNED)
        pinned++;
    }
  }
  st->swappable = swappable;
  st->pinned = pinned;
  st->clock_hand = coremap.clock_hand;
  st->swap_out_total = coremap.swap_out_total;
  st->swap_in_total = coremap.swap_in_total;
  st->clock_passes = coremap.clock_passes;
  release(&coremap.lock);
}

uint64
free_swap_pages(void)
{
  uint64 n;

  acquire(&slotmap.lock);
  n = slotmap.free_count;
  release(&slotmap.lock);
  return n;
}
