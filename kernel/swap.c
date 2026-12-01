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

  // slotmap init
  initlock(&slotmap.lock, "slotmap");
  memset(slotmap.bitmap, 0, sizeof(slotmap.bitmap));
  slotmap.free_count = SWAP_SLOTS;
}

// search for free slot in bitmap
// return slot number
// return -1 if can't
static int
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

static void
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
swap_register(uint64 pa, pagetable_t pt, uint64 va, int swappable)
{
  if (pa < KERNBASE || pa >= PGSTOP)
    panic("swap_register: range");
  if ((va % PGSIZE) != 0)
    panic("swap_register: not aligned");

  uint64 pai = PA2IDX(pa);
  acquire(&coremap.lock);

  if (coremap.pages[pai].pagetable != 0) {
    release(&coremap.lock);
    panic("swap_register: reregister");
  }

  coremap.pages[pai].pagetable = pt;
  if (swappable)
    va |= SWAPPABLE;
  coremap.pages[pai].va = va;

  release(&coremap.lock);
}

void
swap_unregister(uint64 pa)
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

void
swap_pin(uint64 pa)
{
  if (pa < KERNBASE || pa >= PGSTOP)
    return;

  uint64 pai = PA2IDX(pa);
  acquire(&coremap.lock);

  if (coremap.pages[pai].pagetable == 0) {
    release(&coremap.lock);
    return;
  }

  if (coremap.pages[pai].va & PINNED) {
    release(&coremap.lock);
    panic("swap_pin: pinned");
  }

  coremap.pages[pai].va |= PINNED;
  release(&coremap.lock);
}

void
swap_unpin(uint64 pa)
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
    panic("swap_unpin: unpinned");
  }

  coremap.pages[pai].va &= ~PINNED;
  wakeup(&coremap.pages[pai]);
  release(&coremap.lock);
}
