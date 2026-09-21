#ifndef __REG_H__
#define __REG_H__

#include "common.h"
#include "memory/mmu.h"
enum { R_EAX, R_ECX, R_EDX, R_EBX, R_ESP, R_EBP, R_ESI, R_EDI };
enum { R_AX, R_CX, R_DX, R_BX, R_SP, R_BP, R_SI, R_DI };
enum { R_AL, R_CL, R_DL, R_BL, R_AH, R_CH, R_DH, R_BH };

/* TODO: Re-organize the `CPU_state' structure to match the register
 * encoding scheme in i386 instruction format. For example, if we
 * access cpu.gpr[3]._16, we will get the `bx' register; if we access
 * cpu.gpr[1]._8[1], we will get the 'ch' register. Hint: Use `union'.
 * For more details about the register encoding scheme, see i386 manual.
 */

typedef struct {
  // 使用匿名 union 让 gpr 数组和单独命名的寄存器共享内存 
  union {
    // 每一个通用寄存器也使用 union，实现高低位重叠
    union {
      uint32_t _32;
      uint16_t _16;
      uint8_t _8[2];
    } gpr[8];

    /* Do NOT change the order of the GPRs' definitions. */
    /* In NEMU, rtlreg_t is exactly uint32_t. This makes RTL instructions
     * in PA2 able to directly access these registers.
     */
    struct {
      rtlreg_t eax, ecx, edx, ebx, esp, ebp, esi, edi;
    };
  };

  vaddr_t eip;
  CR0 cr0;
  CR3 cr3;
  uint32_t cs;
  uint32_t ss;   // 保存用户态 SS
  bool INTR;

  struct {
    uint32_t base;
    uint16_t limit;
  } idtr;

  union {
    uint32_t eflags;  // 将 EFLAGS 作为一个整体 32 位数字进行读写
    struct {
      uint32_t CF     : 1;  // Bit 0: 进位标志
      uint32_t dummy0 : 5;  // Bit 1-5
      uint32_t ZF     : 1;  // Bit 6: 零标志
      uint32_t SF     : 1;  // Bit 7: 符号标志
      uint32_t dummy1 : 1;  // Bit 8
      uint32_t IF     : 1;  // Bit 9: 中断允许标志
      uint32_t dummy2 : 1;  // Bit 10
      uint32_t OF     : 1;  // Bit 11: 溢出标志
      uint32_t dummy3 : 20; // Bit 12-31: 剩下未使用的位
    };
  };

} CPU_state;

extern CPU_state cpu;

static inline int check_reg_index(int index) {
  assert(index >= 0 && index < 8);
  return index;
}

#define reg_l(index) (cpu.gpr[check_reg_index(index)]._32)
#define reg_w(index) (cpu.gpr[check_reg_index(index)]._16)
#define reg_b(index) (cpu.gpr[check_reg_index(index) & 0x3]._8[index >> 2])

extern const char* regsl[];
extern const char* regsw[];
extern const char* regsb[];

static inline const char* reg_name(int index, int width) {
  assert(index >= 0 && index < 8);
  switch (width) {
    case 4: return regsl[index];
    case 1: return regsb[index];
    case 2: return regsw[index];
    default: assert(0);
  }
}

#endif
