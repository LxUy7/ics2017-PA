#ifndef __PROC_H__
#define __PROC_H__

#include "common.h"
#include "memory.h"

#define STACK_SIZE (8 * PGSIZE)
extern int current_game;

// typedef union {
//   uint8_t stack[STACK_SIZE] PG_ALIGN;
//   struct {
//     _RegSet *tf;
//     _Protect as;
//     uintptr_t cur_brk;
//     // we do not free memory, so use `max_brk' to determine when to call _map()
//     uintptr_t max_brk;
//   };
// } PCB;
typedef struct {
  _RegSet *tf;
  _Protect as;

  uintptr_t cur_brk;
  uintptr_t max_brk;

  uint8_t kstack[STACK_SIZE] PG_ALIGN;
  uint8_t ustack[STACK_SIZE] PG_ALIGN;
} PCB;

extern PCB *current;
_RegSet* schedule(_RegSet *prev);

#endif
