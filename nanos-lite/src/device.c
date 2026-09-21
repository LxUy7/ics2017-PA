#include "common.h"
#include "proc.h"

#define NAME(key) \
  [_KEY_##key] = #key,

static const char *keyname[256] __attribute__((used)) = {
  [_KEY_NONE] = "NONE",
  _KEYS(NAME)
};

#define KEYDOWN_MASK 0x8000

size_t events_read(void *buf, size_t len) {
  // char event[64];
  // int key = _read_key();

  // if (key != _KEY_NONE) {
  //   int keycode = key & ~KEYDOWN_MASK;
  //   assert(keycode > _KEY_NONE && keycode < 256);
  //   snprintf(event, sizeof(event), "%s %s\n",
  //       (key & KEYDOWN_MASK) ? "kd" : "ku", keyname[keycode]);
  // }
  // else {
  //   // 微调：强制转换为 uint32_t 并使用 %u，避免 32/64 位下 %lu 的未定义行为
  //   snprintf(event, sizeof(event), "t %u\n", (uint32_t)_uptime());
  // }
  char event[64];
  int key = _read_key();

  if (key != _KEY_NONE) {
    int keycode = key & ~KEYDOWN_MASK;
    assert(keycode > _KEY_NONE && keycode < 256);

      // F12 按下时切换游戏
    if (keycode == _KEY_F12 && (key & KEYDOWN_MASK)) {
      current_game ^= 1;   // 0↔1 切换
      Log("F12 pressed: switch to %s",
          current_game == 0 ? "PAL" : "videotest");
    }

    snprintf(event, sizeof(event), "%s %s\n",
      (key & KEYDOWN_MASK) ? "kd" : "ku", keyname[keycode]);
    }
    else {
      snprintf(event, sizeof(event), "t %u\n", (uint32_t)_uptime());
    }

  size_t event_len = strlen(event);
  if (event_len > len) {
    event_len = len;
  }
  memcpy(buf, event, event_len);
  _draw_sync(); 
  return event_len;
}
static char dispinfo[128] __attribute__((used));

size_t dispinfo_read(void *buf, off_t offset, size_t len) {
  size_t size = strlen(dispinfo);
  if (offset < 0 || (size_t)offset >= size) {
    return 0;
  }
  size_t start = offset;
  if (start + len > size) {
    len = size - start;
  }
  memcpy(buf, dispinfo + start, len);
  return len;
}

size_t fb_write(const void *buf, off_t offset, size_t len) {
  
  assert(offset >= 0);
  assert(offset % sizeof(uint32_t) == 0);
  assert(len % sizeof(uint32_t) == 0);

  const uint32_t *pixels = buf;

  size_t pixel_offset = offset / sizeof(uint32_t);
  size_t nr_pixels = len / sizeof(uint32_t);
  size_t total_pixels = _screen.width * _screen.height;

  if (pixel_offset >= total_pixels) {
    return 0;
  }

  if (pixel_offset + nr_pixels > total_pixels) {
    nr_pixels = total_pixels - pixel_offset;
  }

  size_t written_pixels = nr_pixels;

  int x = pixel_offset % _screen.width;
  int y = pixel_offset / _screen.width;

  while (nr_pixels > 0 && y < _screen.height) {
    int line_pixels = _screen.width - x;

    if ((size_t)line_pixels > nr_pixels) {
      line_pixels = nr_pixels;
    }

    _draw_rect(pixels, x, y, line_pixels, 1);

    pixels += line_pixels;
    nr_pixels -= line_pixels;
    x = 0;
    y++;
  }

  return written_pixels * sizeof(uint32_t);
}

void init_device() { 
  _ioe_init();

  snprintf(dispinfo, sizeof(dispinfo), "WIDTH:%d\nHEIGHT:%d\n",
      _screen.width, _screen.height);
}