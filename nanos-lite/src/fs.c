#include "fs.h"

typedef struct {
  char *name;
  size_t size;
  off_t disk_offset;
  off_t open_offset;
} Finfo;

enum {FD_STDIN, FD_STDOUT, FD_STDERR, FD_FB, FD_EVENTS, FD_DISPINFO, FD_NORMAL};

/* This is the information about all files in disk. */
static Finfo file_table[] __attribute__((used)) = {
  {"stdin (note that this is not the actual stdin)", 0, 0},
  {"stdout (note that this is not the actual stdout)", 0, 0},
  {"stderr (note that this is not the actual stderr)", 0, 0},
  [FD_FB] = {"/dev/fb", 0, 0},
  [FD_EVENTS] = {"/dev/events", 0, 0},
  [FD_DISPINFO] = {"/proc/dispinfo", 128, 0},
#include "files.h"
};

#define NR_FILES (sizeof(file_table) / sizeof(file_table[0]))

void ramdisk_read(void *buf, off_t offset, size_t len);
void ramdisk_write(const void *buf, off_t offset, size_t len);
size_t events_read(void *buf, size_t len);
size_t dispinfo_read(void *buf, off_t offset, size_t len);
size_t fb_write(const void *buf, off_t offset, size_t len);

void init_fs() {
  // file_table[FD_FB].size = _screen.width * _screen.height * sizeof(uint32_t);
  file_table[FD_FB].size = _screen.width * _screen.height * 4; 
}

int fs_open(const char *pathname, int flags, int mode) {
  (void)flags;
  (void)mode;

  for (size_t i = 0; i < NR_FILES; i++) {
    if (strcmp(file_table[i].name, pathname) == 0) {
      file_table[i].open_offset = 0;
      return (int)i;
    }
  }

  assert(0);
  return -1;
}

size_t fs_filesz(int fd) {
  assert(fd >= 0 && (size_t)fd < NR_FILES);
  return file_table[fd].size;
}

size_t fs_read(int fd, void *buf, size_t len) {
  assert(fd >= 0 && (size_t)fd < NR_FILES);

  if (fd == FD_EVENTS) {
    return events_read(buf, len);
  }

  if (fd == FD_DISPINFO) {
    Finfo *file = &file_table[fd];
    size_t ret = dispinfo_read(buf, file->open_offset, len);
    file->open_offset += (off_t)ret;
    return ret;
  }

  if (fd < FD_NORMAL) {
    return 0;
  }

  Finfo *file = &file_table[fd];
  assert(file->open_offset >= 0);
  size_t offset = file->open_offset;
  if (offset >= file->size) {
    return 0;
  }
  if (len > file->size - offset) {
    len = file->size - offset;
  }

  ramdisk_read(buf, file->disk_offset + (off_t)offset, len);
  file->open_offset += (off_t)len;
  return len;
}

size_t fs_write(int fd, const void *buf, size_t len) {

  assert(fd >= 0 && (size_t)fd < NR_FILES);

  if (fd == FD_STDOUT || fd == FD_STDERR) {
    const char *p = buf;
    for (size_t i = 0; i < len; i++) {
      _putc(p[i]);
    }
    return len;
  }

  if (fd == FD_FB) {
    Finfo *file = &file_table[fd];
    assert(file->open_offset >= 0);
    size_t offset = file->open_offset;
    if (offset >= file->size) {
      return 0;
    }
    if (len > file->size - offset) {
      len = file->size - offset;
    }
    size_t ret = fb_write(buf, (off_t)offset, len);
    file->open_offset += (off_t)ret;
    return ret;
  }

  if (fd < FD_NORMAL) {
    return 0;
  }

  Finfo *file = &file_table[fd];
  assert(file->open_offset >= 0);
  size_t offset = file->open_offset;
  if (offset >= file->size) {
    return 0;
  }
  if (len > file->size - offset) {
    len = file->size - offset;
  }

  ramdisk_write(buf, file->disk_offset + (off_t)offset, len);
  file->open_offset += (off_t)len;
  return len;
}

off_t fs_lseek(int fd, off_t offset, int whence) {
  assert(fd >= 0 && (size_t)fd < NR_FILES);

  Finfo *file = &file_table[fd];
  off_t new_offset = 0;
  switch (whence) {
    case SEEK_SET: new_offset = offset; break;
    case SEEK_CUR: new_offset = file->open_offset + offset; break;
    case SEEK_END: new_offset = file->size + offset; break;
    default: assert(0);
  }

  assert(new_offset >= 0 && (size_t)new_offset <= file->size);
  file->open_offset = new_offset;
  return new_offset;
}

int fs_close(int fd) {
  assert(fd >= 0 && (size_t)fd < NR_FILES);
  return 0;
}
