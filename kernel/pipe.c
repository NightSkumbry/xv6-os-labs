#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "spinlock.h"
#include "proc.h"
#include "fs.h"
#include "sleeplock.h"
#include "file.h"

#define PIPESIZE 512

struct pipe {
  struct spinlock lock;
  char data[PIPESIZE];
  uint nread;    // number of bytes read
  uint nwrite;   // number of bytes written
  int readopen;  // read fd is still open
  int writeopen; // write fd is still open
};

int
pipealloc(struct file **f0, struct file **f1)
{
  struct pipe *pi;

  pi = 0;
  *f0 = *f1 = 0;
  if ((*f0 = filealloc()) == 0 || (*f1 = filealloc()) == 0)
    goto bad;
  if ((pi = (struct pipe *)kalloc()) == 0)
    goto bad;
  pi->readopen = 1;
  pi->writeopen = 1;
  pi->nwrite = 0;
  pi->nread = 0;
  initlock(&pi->lock, "pipe");
  (*f0)->type = FD_PIPE;
  (*f0)->readable = 1;
  (*f0)->writable = 0;
  (*f0)->pipe = pi;
  (*f1)->type = FD_PIPE;
  (*f1)->readable = 0;
  (*f1)->writable = 1;
  (*f1)->pipe = pi;
  return 0;

bad:
  if (pi)
    kfree((char *)pi);
  if (*f0)
    fileclose(*f0);
  if (*f1)
    fileclose(*f1);
  return -1;
}

void
pipeclose(struct pipe *pi, int writable)
{
  acquire(&pi->lock);
  if (writable) {
    pi->writeopen = 0;
    wakeup(&pi->nread);
  } else {
    pi->readopen = 0;
    wakeup(&pi->nwrite);
  }
  if (pi->readopen == 0 && pi->writeopen == 0) {
    release(&pi->lock);
    kfree((char *)pi);
  } else
    release(&pi->lock);
}

// Wait under pi->lock until pipe has room for at least 1 byte,
// or return -1 if the read end closed or pr was killed.
static int
pipe_wait_writable(struct pipe *pi, struct proc *pr)
{
  while (pi->nwrite == pi->nread + PIPESIZE) { //DOC: pipewrite-full
    if (pi->readopen == 0 || killed(pr))
      return -1;
    wakeup(&pi->nread);
    sleep_prepare(&pi->nwrite);
    release(&pi->lock);
    sleep();
    acquire(&pi->lock);
  }
  if (pi->readopen == 0 || killed(pr))
    return -1;
  return 0;
}

int
pipewrite(struct pipe *pi, uint64 addr, int n)
{
  int i = 0;
  struct proc *pr = myproc();
  char buf[64];

  acquire(&pi->lock);
  while (i < n) {
    if (pipe_wait_writable(pi, pr) < 0) {
      release(&pi->lock);
      return -1;
    }

    int space = (int)(pi->nread + PIPESIZE - pi->nwrite);
    int chunk = n - i;
    if (chunk > space)
      chunk = space;
    if (chunk > (int)sizeof(buf))
      chunk = sizeof(buf);

    // Copy user data without holding pi->lock so copyin may sleep on swap_in.
    release(&pi->lock);
    int copied = chunk;
    if (copyin(pr->pagetable, pr->sz, buf, addr + i, chunk) == -1) {
      copied = 0;
      while (copied < chunk &&
             copyin(pr->pagetable, pr->sz, &buf[copied], addr + i + copied, 1) == 0) {
        copied++;
      }
    }
    acquire(&pi->lock);

    for (int j = 0; j < copied; j++) {
      if (pipe_wait_writable(pi, pr) < 0) {
        release(&pi->lock);
        return -1;
      }
      pi->data[pi->nwrite++ % PIPESIZE] = buf[j];
      i++;
    }

    if (copied < chunk) {
      if (i == 0)
        i = -1;
      break;
    }
  }
  wakeup(&pi->nread);
  release(&pi->lock);

  return i;
}

int
piperead(struct pipe *pi, uint64 addr, int n)
{
  int i = 0;
  struct proc *pr = myproc();
  char buf[64];

  acquire(&pi->lock);
  while (pi->nread == pi->nwrite && pi->writeopen) { //DOC: pipe-empty
    if (killed(pr)) {
      release(&pi->lock);
      return -1;
    }
    sleep_prepare(&pi->nread); //DOC: piperead-sleep
    release(&pi->lock);
    sleep();
    acquire(&pi->lock);
  }
  while (i < n) { //DOC: piperead-copy
    int avail = (int)(pi->nwrite - pi->nread);
    if (avail == 0)
      break;
    int chunk = n - i;
    if (chunk > avail)
      chunk = avail;
    if (chunk > (int)sizeof(buf))
      chunk = sizeof(buf);

    for (int j = 0; j < chunk; j++)
      buf[j] = pi->data[pi->nread++ % PIPESIZE];
    release(&pi->lock);

    int copied = chunk;
    if (copyout(pr->pagetable, pr->sz, addr + i, buf, chunk) == -1) {
      copied = 0;
      while (copied < chunk &&
             copyout(pr->pagetable, pr->sz, addr + i + copied, &buf[copied], 1) == 0) {
        copied++;
      }
      i += copied;
      if (i == 0)
        i = -1;
      acquire(&pi->lock);
      break;
    }
    i += copied;
    acquire(&pi->lock);
  }
  wakeup(&pi->nwrite); //DOC: piperead-wakeup
  release(&pi->lock);
  return i;
}
