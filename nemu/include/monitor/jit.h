#ifndef __MONITOR_JIT_H__
#define __MONITOR_JIT_H__

#include "common.h"

typedef struct TB {
  vaddr_t pc;
  uint32_t cr3;
  uint8_t *code;
  size_t size;
  uint32_t nr_instr;
  struct TB *next;
} TB;

void init_jit(void);
TB *tb_lookup(vaddr_t pc);
TB *jit_translate(vaddr_t pc);
void jit_exec(TB *tb);

#endif