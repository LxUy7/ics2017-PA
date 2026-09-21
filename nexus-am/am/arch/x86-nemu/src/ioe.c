// #include <am.h>
// #include <x86.h>
// #include <stdbool.h>
// #include <klib.h>

// #define RTC_PORT 0x48   // Note that this is not standard
// static unsigned long boot_time;
// #define I8042_HASKEY_MASK 0x1

// void _ioe_init() {
//   boot_time = inl(RTC_PORT);
// }

// // unsigned long _uptime() {
// //   return 0;
// // }
// unsigned long _uptime() {
//   uint32_t lo = inl(RTC_PORT);
//   uint32_t hi = inl(RTC_PORT + 4);
//   return ((uint64_t)hi << 32) | lo;
// }

// uint32_t* const fb = (uint32_t *)0x40000;

// _Screen _screen = {
//   .width  = 400,
//   .height = 300,
// };

// // extern void* memcpy(void *, const void *, int);

// void _draw_rect(const uint32_t *pixels, int x, int y, int w, int h) {
//   int i;
//   for (i = 0; i < _screen.width * _screen.height; i++) {
//     fb[i] = i;
//   }
// }

// void _draw_sync() {
// }

// // int _read_key() {
// //   return _KEY_NONE;
// // }

// int _read_key() {
//   #define I8042_DATA_PORT 0x60
//   #define I8042_STATUS_PORT 0x64
//   if(inb(I8042_STATUS_PORT) & 0x1){
//     return inl(I8042_DATA_PORT);
//   }
//   else return _KEY_NONE;
// }

#include <am.h>
#include <x86.h>
#include <stdbool.h>
#include <klib.h>
#define RTC_PORT 0x48
#define I8042_DATA_PORT 0x60
#define I8042_STATUS_PORT 0x64

static unsigned long boot_time;

void _ioe_init() {
  boot_time = inl(RTC_PORT);
}

unsigned long _uptime() {
  unsigned long now=inl(RTC_PORT);
  return now - boot_time;
}

uint32_t* const fb = (uint32_t *)0x40000;

_Screen _screen = {
  .width  = 400,
  .height = 300,
};

void _draw_rect(const uint32_t *pixels, int x, int y, int w, int h) {
  uint32_t *dest = fb + y * _screen.width + x;
  for (int i = 0; i < h; i++) {
      memcpy(dest, pixels + i * w, w * sizeof(uint32_t));
      dest += _screen.width;
  }
}

void _draw_sync() {
  outl(0x104, 1);
}

int _read_key() {
  // 调试信号：只要这个函数被 keytest 调用，终端就会打印一个点
  // _putc('.'); 
  if (inb(I8042_STATUS_PORT) & 0x1) {
    uint32_t code = inl(I8042_DATA_PORT);
    return code;
  }
  return _KEY_NONE;
}