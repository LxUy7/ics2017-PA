#include "cpu/exec.h"
#include "memory/mmu.h"

void raise_intr(uint8_t NO, vaddr_t ret_addr) {
  assert(NO * 8 + 7 <= cpu.idtr.limit);

  /* iret restores EIP, CS, EFLAGS from the interrupted context. */
  rtlreg_t eflags = cpu.eflags;
  rtlreg_t cs = cpu.cs;
  rtlreg_t eip = ret_addr;

  rtl_push(&eflags);
  rtl_push(&cs);
  rtl_push(&eip);

  cpu.eflags &= ~0x200;

  /* IDT 取入口 */
  uint32_t base = cpu.idtr.base + NO * 8;
  uint32_t low  = vaddr_read(base, 4);
  uint32_t high = vaddr_read(base + 4, 4);

  assert(high & 0x00008000);

  vaddr_t target =
      (low & 0x0000ffff) |
      (high & 0xffff0000);

  // printf("[INTR] no=%u ret=0x%08x target=0x%08x esp=0x%08x idt=0x%08x low=0x%08x high=0x%08x frame=[%08x %08x %08x]\n",
  //     NO, ret_addr, target, cpu.esp, cpu.idtr.base, low, high,
  //     vaddr_read(cpu.esp, 4),
  //     vaddr_read(cpu.esp + 4, 4),
  //     vaddr_read(cpu.esp + 8, 4));

  decoding.jmp_eip = target;
  decoding.is_jmp = 1;
}

// void dev_raise_intr() {
//   if (cpu.IF && cpu.idtr.limit >= 32 * 8 + 7) {
//     raise_intr(32, cpu.eip);
//     decoding.is_jmp = 0;
//   }
// }
void dev_raise_intr() {
  cpu.INTR = true; 
}

