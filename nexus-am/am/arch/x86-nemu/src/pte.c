#include <x86.h>

#define PG_ALIGN __attribute((aligned(PGSIZE)))

static PDE kpdirs[NR_PDE] PG_ALIGN;
static PTE kptabs[PMEM_SIZE / PGSIZE] PG_ALIGN;
static void* (*palloc_f)();
static void (*pfree_f)(void*);

_Area segments[] = {
  {.start = (void*)0,          .end = (void*)PMEM_SIZE}
};

#define NR_KSEG_MAP (sizeof(segments) / sizeof(segments[0]))

void _pte_init(void* (*palloc)(), void (*pfree)(void*)) {
  palloc_f = palloc;
  pfree_f = pfree;

  int i;

  for (i = 0; i < NR_PDE; i ++) {
    kpdirs[i] = 0;
  }

  PTE *ptab = kptabs;
  for (i = 0; i < NR_KSEG_MAP; i ++) {
    uint32_t pdir_idx = (uintptr_t)segments[i].start / (PGSIZE * NR_PTE);
    uint32_t pdir_idx_end = (uintptr_t)segments[i].end / (PGSIZE * NR_PTE);
    for (; pdir_idx < pdir_idx_end; pdir_idx ++) {
      kpdirs[pdir_idx] = (uintptr_t)ptab | PTE_P;

      PTE pte = PGADDR(pdir_idx, 0, 0) | PTE_P;
      PTE pte_end = PGADDR(pdir_idx + 1, 0, 0) | PTE_P;
      for (; pte < pte_end; pte += PGSIZE) {
        *ptab = pte;
        ptab ++;
      }
    }
  }

  set_cr3(kpdirs);
  set_cr0(get_cr0() | CR0_PG);
}

void _protect(_Protect *p) {
  if (palloc_f == NULL) {
    p->ptr = NULL;
    p->area.start = NULL;
    p->area.end = NULL;
    return;
  }

  PDE *updir = (PDE*)(palloc_f());
  p->ptr = updir;
  for (int i = 0; i < NR_PDE; i ++) {
    updir[i] = kpdirs[i];
  }

  p->area.start = (void*)0x8000000;
  p->area.end = (void*)0xc0000000;
}

void _release(_Protect *p) {
}

void _switch(_Protect *p) {
  if (p == NULL || p->ptr == NULL) {
    return;
  }

  set_cr3(p->ptr);
}

void _map(_Protect *p, void *va, void *pa) {
  if (p == NULL || p->ptr == NULL) {
    return;
  }

  uintptr_t vaddr = (uintptr_t)va;
  uintptr_t paddr = (uintptr_t)pa;
  //assert(OFF(vaddr) == 0);
  //assert(OFF(paddr) == 0);

  PDE *pdir = (PDE *)p->ptr;
  uint32_t pdir_idx = PDX(vaddr);
  uint32_t ptab_idx = PTX(vaddr);

  if ((pdir[pdir_idx] & PTE_P) == 0) {
    PTE *ptab = (PTE *)palloc_f();
    //assert(ptab != NULL);
    for (int i = 0; i < NR_PTE; i ++) {
      ptab[i] = 0;
    }
    pdir[pdir_idx] = (uintptr_t)ptab | PTE_P | PTE_W | PTE_U;
  } else if (pdir[pdir_idx] == kpdirs[pdir_idx]) {
    PTE *old_ptab = (PTE *)PTE_ADDR(pdir[pdir_idx]);
    PTE *new_ptab = (PTE *)palloc_f();
    for (int i = 0; i < NR_PTE; i ++) {
      new_ptab[i] = old_ptab[i];
    }
    pdir[pdir_idx] = (uintptr_t)new_ptab | PTE_P | PTE_W | PTE_U;
  }

  PTE *ptab = (PTE *)PTE_ADDR(pdir[pdir_idx]);
  ptab[ptab_idx] = paddr | PTE_P | PTE_W | PTE_U;
}

void _unmap(_Protect *p, void *va) {
  if (p == NULL || p->ptr == NULL) {
    return;
  }

  uintptr_t vaddr = (uintptr_t)va;
  //assert(OFF(vaddr) == 0);

  PDE *pdir = (PDE *)p->ptr;
  PDE pde = pdir[PDX(vaddr)];
  if ((pde & PTE_P) == 0) {
    return;
  }

  PTE *ptab = (PTE *)PTE_ADDR(pde);
  ptab[PTX(vaddr)] = 0;
}

_RegSet *_umake(_Protect *p, _Area ustack, _Area kstack, void *entry,
  char *const argv[], char *const envp[]) {
  _RegSet *tf = (_RegSet *)((uint8_t *)kstack.end - sizeof(_RegSet));

  tf->edi = 0;
  tf->esi = 0;
  tf->ebp = 0;
  tf->esp = (uintptr_t)ustack.end;   /* popal skips this slot. */
  tf->ebx = 0;
  tf->edx = 0;
  tf->ecx = 0;
  tf->eax = 0;
  tf->irq = 0;
  tf->error_code = 0;
  tf->eip = (uintptr_t)entry;
  tf->cs = KSEL(SEG_KCODE);
  tf->eflags = FL_IF | 0x2;

  for (uintptr_t va = (uintptr_t)ustack.start; va < (uintptr_t)ustack.end; va += PGSIZE) {
    _map(p, (void *)va, (void *)va);
  }
  return tf;
}
