#include "common.h"
#include "fs.h"
#include "syscall.h"
#include <sys/time.h>

int mm_brk(uint32_t new_brk);

_RegSet* do_syscall(_RegSet *r) {
  uintptr_t a[4];
  a[0] = SYSCALL_ARG1(r);
  a[1] = SYSCALL_ARG2(r);
  a[2] = SYSCALL_ARG3(r);
  a[3] = SYSCALL_ARG4(r);

  switch (a[0]) {
    case SYS_none:
      SYSCALL_ARG1(r) = 1;
      break;
    case SYS_exit:
      _halt(a[1]);
      break;
    case SYS_open:
      SYSCALL_ARG1(r) = fs_open((const char *)a[1], a[2], a[3]);
      break;
    case SYS_read:
      SYSCALL_ARG1(r) = fs_read(a[1], (void *)a[2], a[3]);
      break;
    case SYS_write:
      SYSCALL_ARG1(r) = fs_write(a[1], (const void *)a[2], a[3]);
      break;
    case SYS_close:
      SYSCALL_ARG1(r) = fs_close(a[1]);
      break;
    case SYS_lseek:
      SYSCALL_ARG1(r) = fs_lseek(a[1], a[2], a[3]);
      break;
    case SYS_brk:
      SYSCALL_ARG1(r) = mm_brk(a[1]);
      break;
    case SYS_gettimeofday: {
      struct timeval *tv = (struct timeval *)a[1];
      if (tv) {
        uint32_t ms = _uptime();
        tv->tv_sec = ms / 1000;
        tv->tv_usec = (ms % 1000) * 1000;
      }
      SYSCALL_ARG1(r) = 0;
      break;
    }
    default: panic("Unhandled syscall ID = %d", a[0]);
  }

  return r;
}
