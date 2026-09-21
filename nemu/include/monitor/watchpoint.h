#ifndef __WATCHPOINT_H__
#define __WATCHPOINT_H__

#include "common.h"

typedef struct watchpoint {
  int NO;
  struct watchpoint *next;

  /* TODO: Add more members if necessary */
  char expr[64];    // 保存被监视的表达式字符串
  uint32_t old_val; // 保存表达式上一次求出的值

} WP;

WP* new_wp();
void free_wp(WP *wp);

void print_wp();         // 打印所有监视点信息 (供 info w 使用)
bool check_wp();         // 检查是否有监视点的值发生变化 (供 cpu_exec 使用)
void delete_wp(int no);  // 根据序号删除监视点 (供 d 命令使用)

#endif
