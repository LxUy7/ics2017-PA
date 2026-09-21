#include "common.h"
#include "proc.h"

extern _RegSet* do_syscall(_RegSet *r);

static _RegSet* do_event(_Event e, _RegSet* r) {
  switch (e.event) {
    case _EVENT_SYSCALL:
      do_syscall(r);
      return r;                            
    case _EVENT_IRQ_TIME:
      return schedule(r);                  // 时钟中断时调度
    case _EVENT_TRAP:
      return schedule(r);                  // 进程退出时也调度
    default:
      panic("Unhandled event ID = %d", e.event);
  }
  return NULL;
}

void init_irq(void) {
  _asye_init(do_event);
}


