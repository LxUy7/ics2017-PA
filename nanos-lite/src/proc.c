#include "proc.h"
#include "fs.h"

#define MAX_NR_PROC 4
#define PAL_SCHEDULE_QUOTA 20

static PCB pcb[MAX_NR_PROC];
static int nr_proc = 0;
PCB *current = NULL;

uintptr_t loader(_Protect *as, const char *filename);

// void load_prog(const char *filename) {
//   int i = nr_proc ++;
//   _protect(&pcb[i].as);

//   uintptr_t entry = loader(&pcb[i].as, filename);
//   int fd = fs_open(filename, 0, 0);
//   uintptr_t brk = PGROUNDUP(entry + fs_filesz(fd));
//   fs_close(fd);

//   _Area stack;
//   stack.start = pcb[i].stack;
//   stack.end = stack.start + sizeof(pcb[i].stack);

//   pcb[i].tf = _umake(&pcb[i].as, stack, stack, (void *)entry, NULL, NULL);
//   pcb[i].cur_brk = brk;
//   pcb[i].max_brk = brk;
// }
void load_prog(const char *filename) {
  int i = nr_proc++;

  Log("load_prog: %s", filename);
  Log("  pcb index = %d", i);

  _protect(&pcb[i].as);

  uintptr_t entry = loader(&pcb[i].as, filename);
  Log("  entry = %p", entry);

  int fd = fs_open(filename, 0, 0);
  uintptr_t brk = PGROUNDUP(entry + fs_filesz(fd));
  fs_close(fd);

  // 正确分离 user / kernel stack
  _Area ustack, kstack;

  ustack.start = pcb[i].ustack;
  ustack.end   = ustack.start + sizeof(pcb[i].ustack);

  kstack.start = pcb[i].kstack;
  kstack.end   = kstack.start + sizeof(pcb[i].kstack);

  pcb[i].tf = _umake(
      &pcb[i].as,
      ustack,
      kstack,
      (void *)entry,
      NULL,
      NULL
  );

  Log("  tf = %p", pcb[i].tf);

  pcb[i].cur_brk = brk;
  pcb[i].max_brk = brk;
}

// _RegSet* schedule(_RegSet *prev) {
//   if (nr_proc == 0) {
//     return prev;
//   }

//   /* 首次调度: 直接启动第一个进程, 不保存内核上下文 */
//   if (current == NULL) {
//     current = &pcb[0];
//     _switch(&current->as);
//     return current->tf;
//   }

//   current->tf = prev;
//   int current_id = current - pcb;
//   current = &pcb[(current_id + 1) % nr_proc];
//   _switch(&current->as);
//   return current->tf;
// }
// _RegSet* schedule(_RegSet *prev) {
//   if (nr_proc == 0) {
//     return prev;
//   }

//   if (current != NULL) {
//     current->tf = prev;
//   } else {
//     current = &pcb[0];
//     _switch(&current->as);
//     return current->tf;
//   }

//   static int pal_quota = 0;
//   if (nr_proc == 1) {
//     current = &pcb[0];
//   } else if (pal_quota < PAL_SCHEDULE_QUOTA) {
//     current = &pcb[0];
//     pal_quota ++;
//   } else {
//     current = &pcb[1];
//     pal_quota = 0;
//     Log("schedule: switch to hello");
//   }

//   _switch(&current->as);
//   return current->tf;
// }
// 

int current_game = 0; // 默认运行 PAL

_RegSet* schedule(_RegSet *prev) {
  if (nr_proc == 0) return prev;

  if (current != NULL) {
    current->tf = prev;
  }

  static int quota = 0;
  static int prev_game = 0;

  if (current == NULL) {
    current = &pcb[0];
    _switch(&current->as);
    return current->tf;
  }

  // F12 切换游戏时重置时间片
  if (current_game != prev_game) {
    quota = 0;
    prev_game = current_game;
  }

  int game_idx = (current_game == 0) ? 0 : 2;   // pcb[0]=PAL, pcb[2]=videotest

  if (quota < PAL_SCHEDULE_QUOTA) {
    current = &pcb[game_idx];   // 当前游戏
    quota++;
  } else {
    current = &pcb[1];          // hello
    quota = 0;
  }

  _switch(&current->as);
  return current->tf;
}