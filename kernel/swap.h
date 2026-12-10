// pagetable can be zero in two cases: if it is kernel table or free
// since va must be PGSIZE aligned, last two bits carry swap flags:
// bit 0 - swappable (can be chosen as Clock victim)
// bit 1 - pinned / busy (for example during swap_out / copyin / copyout)
struct phys_page_info {
  pagetable_t pagetable; // pagetable of the owner proc
  uint64 va;             // virtual address in pagetable | flags
};

#define SWAPPABLE 1L
#define PINNED    2L

#define BITMAP_CHUNKS (SWAP_SLOTS / 64)
#define PHYSPAGES     ((PGSTOP - KERNBASE) / PGSIZE)

#define PA2IDX(pa)  (((uint64)(pa) - KERNBASE) / PGSIZE)
#define IDX2PA(idx) (KERNBASE + (uint64)(idx) * PGSIZE)
