#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "riscv.h"
#include "spinlock.h"
#include "proc.h"
#include "defs.h"
#include "elf.h"

static int loadseg(pde_t *, uint64, struct inode *, uint, uint);

#define BUF_SIZE 256
#define is_blank(c) (c == ' ' || c == '\t' || c == '\r')

int MAX_DEPTH = 5;

int
get_shebang_depth(void)
{
  return MAX_DEPTH;
}

int
set_shebang_depth(int new_depth)
{
  if (new_depth < 1 || new_depth > 16)
    return -1;
  MAX_DEPTH = new_depth;
  return 0;
}

// map ELF permissions to PTE permission bits.
int
flags2perm(int flags)
{
  int perm = 0;
  if (flags & 0x1)
    perm = PTE_X;
  if (flags & 0x2)
    perm |= PTE_W;
  return perm;
}

//
// the implementation of the exec() system call
//
int
kexec(char *path, char **argv)
{
  char *s, *last;
  int i, off;
  uint64 argc, sz = 0, sp, ustack[MAXARG], stackbase;
  struct elfhdr elf;
  struct inode *ip;
  struct proghdr ph;
  pagetable_t pagetable = 0, oldpagetable;
  struct proc *p = myproc();

  int m;
  char *argv_buf[2][MAXARG];

  char *sbuf_page = kalloc();
  if (sbuf_page == 0)
    return -1;

  for (ushort depth = 0; depth < MAX_DEPTH; depth++) {

    begin_op();

    // Open the executable file.
    if ((ip = namei(path)) == 0) {
      end_op();
      goto bad;
    }

    ilock(ip);

    char *buf = sbuf_page + depth * BUF_SIZE;
    ushort path_begin, opt_begin, path_end;

    // Check for #! at the begining
    if ((m = readi(ip, 0, (uint64)buf, 0, BUF_SIZE - 1)) < 3)
      goto bad;

    if (buf[0] == '#' && buf[1] == '!') {
      i = 2;
      buf[m] = '\n';
      char **new_argv = argv_buf[depth % 2];
      int k = 0;

      // skip spaces
      while (i < m && is_blank(buf[i]))
        i++;

      path_begin = i;

      while (buf[i] != '\n' && !is_blank(buf[i]))
        i++;

      path_end = i;
      if (path_begin == path_end)
        goto bad;

      new_argv[k++] = &buf[path_begin];

      while (i < m && is_blank(buf[i])) {
        i++;
      }

      if (buf[i] != '\n') {
        opt_begin = i;

        while (buf[i] != '\n' && !is_blank(buf[i]))
          i++;

        buf[i] = '\0';

        new_argv[k++] = &buf[opt_begin];
      }

      new_argv[k++] = path;
      for (int j = 1; argv[j] != 0; j++) {
        if (k >= MAXARG - 1)
          goto bad;
        new_argv[k++] = argv[j];
      }
      new_argv[k] = 0;

      buf[path_end] = '\0';
      path = &buf[path_begin];
      argv = new_argv;

      iunlockput(ip);
      end_op();
      ip = 0;

      if (depth == MAX_DEPTH - 1)
        goto bad;

      continue;
    }

    break;
  }

  // Read the ELF header.
  if (readi(ip, 0, (uint64)&elf, 0, sizeof(elf)) != sizeof(elf))
    goto bad; // if it is less than elf header. So need to check it before.

  // Is this really an ELF file?
  if (elf.magic != ELF_MAGIC)
    goto bad;

  if ((pagetable = proc_pagetable(p)) == 0)
    goto bad;

  // Load program into memory.
  for (i = 0, off = elf.phoff; i < elf.phnum; i++, off += sizeof(ph)) {
    if (readi(ip, 0, (uint64)&ph, off, sizeof(ph)) != sizeof(ph))
      goto bad;
    if (ph.type != ELF_PROG_LOAD)
      continue;
    if (ph.memsz < ph.filesz)
      goto bad;
    if (ph.vaddr + ph.memsz < ph.vaddr)
      goto bad;
    if (ph.vaddr % PGSIZE != 0)
      goto bad;
    uint64 sz1;
    if ((sz1 = uvmalloc(pagetable, sz, ph.vaddr + ph.memsz,
                        flags2perm(ph.flags))) == 0)
      goto bad;
    sz = sz1;
    if (loadseg(pagetable, ph.vaddr, ip, ph.off, ph.filesz) < 0)
      goto bad;
  }
  iunlockput(ip);
  end_op();
  ip = 0;

  p = myproc();
  uint64 oldsz = p->sz;

  // Allocate some pages at the next page boundary.
  // Make the first inaccessible as a stack guard.
  // Use the rest as the user stack.
  sz = PGROUNDUP(sz);
  uint64 sz1;
  if ((sz1 = uvmalloc(pagetable, sz, sz + (USERSTACK + 1) * PGSIZE, PTE_W)) ==
      0)
    goto bad;
  sz = sz1;
  uvmclear(pagetable, sz - (USERSTACK + 1) * PGSIZE);
  sp = sz;
  stackbase = sp - USERSTACK * PGSIZE;

  // Copy argument strings into new stack, remember their
  // addresses in ustack[].
  for (argc = 0; argv[argc]; argc++) {
    sp -= strlen(argv[argc]) + 1;
    sp -= sp % 16; // riscv sp must be 16-byte aligned
    if (sp < stackbase)
      goto bad;
    if (copyout(pagetable, sz, sp, argv[argc], strlen(argv[argc]) + 1) < 0)
      goto bad;
    ustack[argc] = sp;
  }
  ustack[argc] = 0;

  // push a copy of ustack[], the array of argv[] pointers.
  sp -= (argc + 1) * sizeof(uint64);
  sp -= sp % 16;
  if (sp < stackbase)
    goto bad;
  if (copyout(pagetable, sz, sp, (char *)ustack, (argc + 1) * sizeof(uint64)) <
      0)
    goto bad;

  // a0 and a1 contain arguments to user main(argc, argv)
  // argc is returned via the system call return
  // value, which goes in a0.
  p->trapframe->a1 = sp;

  // Save program name for debugging.
  for (last = s = path; *s; s++)
    if (*s == '/')
      last = s + 1;
  safestrcpy(p->name, last, sizeof(p->name));

  // Commit to the user image.
  oldpagetable = p->pagetable;
  p->pagetable = pagetable;
  p->sz = sz;
  p->trapframe->epc = elf.entry; // initial program counter = ulib.c:start()
  p->trapframe->sp = sp;         // initial stack pointer
  proc_freepagetable(oldpagetable, oldsz);

  kfree(sbuf_page);
  return argc; // this ends up in a0, the first argument to main(argc, argv)

bad:
  if (sbuf_page)
    kfree(sbuf_page);
  if (pagetable)
    proc_freepagetable(pagetable, sz);
  if (ip) {
    iunlockput(ip);
    end_op();
  }
  return -1;
}

// Load an ELF program segment into pagetable at virtual address va.
// va must be page-aligned
// and the pages from va to va+sz must already be mapped.
// Returns 0 on success, -1 on failure.
static int
loadseg(pagetable_t pagetable, uint64 va, struct inode *ip, uint offset,
        uint sz)
{
  uint i, n;
  uint64 pa;

  for (i = 0; i < sz; i += PGSIZE) {
    pa = walkaddr_pin(pagetable, va + i, 0);
    if (pa == 0)
      panic("loadseg: address should exist");
    if (sz - i < PGSIZE)
      n = sz - i;
    else
      n = PGSIZE;
    if (readi(ip, 0, (uint64)pa, offset + i, n) != n) {
      swap_unpin_pa(pa);
      return -1;
    }
    swap_unpin_pa(pa);
  }

  return 0;
}
