#include "nemu.h"
#include "monitor/monitor.h"
#include "monitor/watchpoint.h"
#ifdef CONFIG_JIT
#include "monitor/jit.h"
#endif

/* The assembly code of instructions executed is only output to the screen
 * when the number of instructions executed is less than this value.
 * This is useful when you use the `si' command.
 * You can modify this value as you want.
 */
#define MAX_INSTR_TO_PRINT 10

int nemu_state = NEMU_STOP;

void exec_wrapper(bool);

/* Simulate how the CPU works. */
void cpu_exec(uint64_t n) {
  if (nemu_state == NEMU_END) {
    printf("Program execution has ended. To restart the program, exit NEMU and run again.\n");
    return;
  }
  nemu_state = NEMU_RUNNING;

#ifdef CONFIG_JIT
  static bool jit_banner_printed = false;
  if (!jit_banner_printed) {
#ifdef CONFIG_JIT_SAFE
    printf("[jit] CONFIG_JIT enabled in fallback-safe mode\n");
#else
    printf("[jit] CONFIG_JIT enabled in RTL translation mode\n");
#endif
    jit_banner_printed = true;
  }

  while (n > 0 && nemu_state == NEMU_RUNNING) {
    TB *tb = tb_lookup(cpu.eip);
    if (tb == NULL) {
      tb = jit_translate(cpu.eip);
    }

    jit_exec(tb);
    if (tb->nr_instr > n) {
      n = 0;
    } else {
      n -= tb->nr_instr;
    }

#ifdef DEBUG
    if (check_wp()) {
      nemu_state = NEMU_STOP;
    }
#endif

#ifdef HAS_IOE
    extern void device_update();
    device_update();
#endif
  }

  if (nemu_state == NEMU_RUNNING) { nemu_state = NEMU_STOP; }
  return;
#endif

  bool print_flag = n < MAX_INSTR_TO_PRINT;

  for (; n > 0; n --) {
    /* Execute one instruction, including instruction fetch,
     * instruction decode, and the actual execution. */
    exec_wrapper(print_flag);

#ifdef DEBUG
    /* TODO: check watchpoints here. */
    if (check_wp()) {
      nemu_state = NEMU_STOP; // 触发监视点，挂起 NEMU
    }
#endif

#ifdef HAS_IOE
    extern void device_update();
    device_update();
#endif

    if (nemu_state != NEMU_RUNNING) { return; }
  }

  if (nemu_state == NEMU_RUNNING) { nemu_state = NEMU_STOP; }
}


