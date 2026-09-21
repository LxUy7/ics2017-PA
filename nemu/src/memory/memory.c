#include "nemu.h"
#include "device/mmio.h"
#include "memory/mmu.h"
#include "cpu/reg.h"

#define PMEM_SIZE (128 * 1024 * 1024)

#define pmem_rw(addr, type) *(type *)({\
    Assert(addr < PMEM_SIZE, "physical address(0x%08x) is out of bound", addr); \
    guest_to_host(addr); \
    })

uint8_t pmem[PMEM_SIZE];

/* Memory accessing interfaces */

static uint32_t debug_pmem_read(paddr_t addr, int len) {
  if (addr >= PMEM_SIZE) {
    return 0;
  }
  return *(uint32_t *)guest_to_host(addr) & (~0u >> ((4 - len) << 3));
}

static paddr_t page_translate(vaddr_t addr) {
  uint32_t pdir_base = cpu.cr3.page_directory_base << 12;
  uint32_t pdir_idx = (addr >> 22) & 0x3ff;
  uint32_t ptab_idx = (addr >> 12) & 0x3ff;
  uint32_t offset = addr & 0xfff;

  PDE pde;
  pde.val = paddr_read(pdir_base + pdir_idx * 4, 4);
  Assert(pde.present, "page directory entry not present: vaddr=0x%08x pde=0x%08x", addr, pde.val);

  uint32_t ptab_base = pde.page_frame << 12;
  PTE pte;
  pte.val = paddr_read(ptab_base + ptab_idx * 4, 4);
  Assert(pte.present, "page table entry not present: vaddr=0x%08x pte=0x%08x", addr, pte.val);

  return (pte.page_frame << 12) | offset;
}

static paddr_t vaddr_translate(vaddr_t addr) {
  return cpu.cr0.paging ? page_translate(addr) : addr;
}

// uint32_t paddr_read(paddr_t addr, int len) {
//   return pmem_rw(addr, uint32_t) & (~0u >> ((4 - len) << 3));
// }

// void paddr_write(paddr_t addr, int len, uint32_t data) {
//   memcpy(guest_to_host(addr), &data, len);
// }

uint32_t paddr_read(paddr_t addr, int len) {
  int map_NO = is_mmio(addr);
  if (map_NO == -1) {
    if (addr >= PMEM_SIZE) {
      printf("[OOB READ] addr=0x%08x len=%d eip=0x%08x esp=0x%08x cs=0x%08x eflags=0x%08x idt=0x%08x/%u\n",
          addr, len, cpu.eip, cpu.esp, cpu.cs, cpu.eflags, cpu.idtr.base, cpu.idtr.limit);
      printf("[OOB READ] stack esp+0=0x%08x esp+4=0x%08x esp+8=0x%08x esp+12=0x%08x\n",
          debug_pmem_read(cpu.esp, 4),
          debug_pmem_read(cpu.esp + 4, 4),
          debug_pmem_read(cpu.esp + 8, 4),
          debug_pmem_read(cpu.esp + 12, 4));
    }
    return pmem_rw(addr, uint32_t) & (~0u >> ((4 - len) << 3));
  }
  else
    return mmio_read(addr, len, map_NO);
}

void paddr_write(paddr_t addr, int len, uint32_t data) {
  int map_NO = is_mmio(addr);
  if (map_NO == -1) {
    uint8_t *p = (uint8_t *)guest_to_host(addr);
    while (len--) {
      *p++ = data & 0xff;
      data >>= 8;
    }
  } else {
    mmio_write(addr, len, data, map_NO);
  }
}

uint32_t vaddr_read(vaddr_t addr, int len) {
  assert(len == 1 || len == 2 || len == 4);
  paddr_t paddr = vaddr_translate(addr);
  if ((addr & PAGE_MASK) + len <= PAGE_SIZE) {
    return paddr_read(paddr, len);
  }

  uint32_t data = 0;
  for (int i = 0; i < len; i ++) {
    data |= paddr_read(vaddr_translate(addr + i), 1) << (i * 8);
  }
  return data;
}

void vaddr_write(vaddr_t addr, int len, uint32_t data) {
  assert(len == 1 || len == 2 || len == 4);
  paddr_t paddr = vaddr_translate(addr);
  if ((addr & PAGE_MASK) + len <= PAGE_SIZE) {
    paddr_write(paddr, len, data);
    return;
  }

  for (int i = 0; i < len; i ++) {
    paddr_write(vaddr_translate(addr + i), 1, data & 0xff);
    data >>= 8;
  }
}