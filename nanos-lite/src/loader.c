#include "common.h"
#include "fs.h"
#include "memory.h"

#define DEFAULT_ENTRY ((void *)0x4000000)

uintptr_t loader(_Protect *as, const char *filename) {
  assert(filename != NULL);

  int fd = fs_open(filename, 0, 0);
  size_t size = fs_filesz(fd);

  uintptr_t va = (uintptr_t)DEFAULT_ENTRY;
  size_t offset = 0;
  while (offset < size) {
    void *pa = new_page();
    memset(pa, 0, PGSIZE);
    _map(as, (void *)(va + offset), pa);

    size_t len = size - offset;
    if (len > PGSIZE) {
      len = PGSIZE;
    }
    fs_read(fd, pa, len);
    offset += len;
  }

  fs_close(fd);
  return (uintptr_t)DEFAULT_ENTRY;
}
