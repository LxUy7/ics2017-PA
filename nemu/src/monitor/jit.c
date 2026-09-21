#include "monitor/jit.h"
#include "nemu.h"
#include "cpu/exec.h"

#include <stdlib.h>

// JIT 未启用时的桩实现
#ifndef CONFIG_JIT

void init_jit(void) {
}

TB *tb_lookup(vaddr_t pc) {
  (void)pc;
  return NULL;
}

TB *jit_translate(vaddr_t pc) {
  (void)pc;
  assert(0);
  return NULL;
}

void jit_exec(TB *tb) {
  (void)tb;
  assert(0);
}

#else

#ifdef _WIN32
#include <windows.h>
#elif defined(__linux__)
#include <sys/mman.h>
#endif

// 翻译块缓存配置
#define TB_HASH_SIZE 4096 // 哈希表大小
#define TB_CODE_SIZE 4096  // 每个TB的代码缓冲区大小
#define TB_MAX_INSTR 16     // 每个TB最大指令数
#define IR_MAX 128          // IR指令最大条数
#define JIT_USER_BASE 0x04000000u  // 用户地址空间起始地址

// JIT函数指针类型
typedef void (*JitFunc)(void);
extern void exec_wrapper(bool);

// 翻译块缓存（哈希表）
static TB *tb_cache[TB_HASH_SIZE];
// 临时寄存器（用于IR计算）
static uint32_t jit_tmp[8];

// 代码缓冲区结构
typedef struct {
  uint8_t *buf;
  size_t off;
} CodeBuf;

// IR操作码枚举
typedef enum {
  IR_LI,               // 加载立即数
  IR_LR,               // 加载寄存器
  IR_SR,               // 存储寄存器
  IR_MV,               // 移动
  IR_ADD,              // 加法
  IR_SUB,              // 减法
  IR_AND,              // 与
  IR_OR,               // 或
  IR_XOR,              // 异或
  IR_SHL,              // 左移
  IR_LM,               // 加载内存
  IR_SM,               // 存储内存
  IR_UPDATE_ZFSF,      // 更新ZF/SF标志
  IR_UPDATE_ADD_FLAGS, // 更新加法标志位
  IR_UPDATE_SUB_FLAGS, // 更新减法标志位
  IR_CLEAR_CF_OF,      // 清除CF/OF标志
  IR_PUSH,             // 入栈
  IR_POP,              // 出栈
  IR_EXIT_EIP,         // 退出并设置EIP
  IR_EXIT_TMP,         // 退出并从临时寄存器设置EIP
  IR_EXIT_JCC,         // 条件跳转退出
  IR_FALLBACK,         // 回退到解释器
} IROp;

// IR指令结构
typedef struct {
  IROp op;
  uint32_t a;
  uint32_t b;
  uint32_t c;
  uint32_t d;
} IR;

// IR块（一个翻译块对应的IR序列）
typedef struct {
  IR ir[IR_MAX];
  int nr;
} IRBlock;

// 获取当前ASID（地址空间ID）
static uint32_t current_asid(void) {
  return cpu.cr0.paging ? cpu.cr3.val : 0;
}

// 计算TB哈希键
static uint32_t tb_hash_key(vaddr_t pc, uint32_t cr3) {
  return ((pc >> 2) ^ (cr3 >> 12)) & (TB_HASH_SIZE - 1);
}

// 初始化JIT
void init_jit(void) {
  memset(tb_cache, 0, sizeof(tb_cache));
}

// 查找TB缓存
TB *tb_lookup(vaddr_t pc) {
  uint32_t cr3 = current_asid();
  for (TB *tb = tb_cache[tb_hash_key(pc, cr3)]; tb != NULL; tb = tb->next) {
    if (tb->pc == pc && tb->cr3 == cr3) {
      return tb;
    }
  }
  return NULL;
}

// 将TB插入缓存
static void tb_insert(TB *tb) {
  uint32_t h = tb_hash_key(tb->pc, tb->cr3);
  tb->next = tb_cache[h];
  tb_cache[h] = tb;
}

// 发射IR指令
static void ir_emit(IRBlock *b, IROp op, uint32_t a, uint32_t c, uint32_t d, uint32_t e) {
  assert(b->nr < IR_MAX);
  b->ir[b->nr++] = (IR){op, a, c, d, e};
}

// 发射单字节机器码
static void emit1(CodeBuf *c, uint8_t x) {
  assert(c->off < TB_CODE_SIZE);
  c->buf[c->off++] = x;
}

// 发射4字节数据
static void emit4(CodeBuf *c, uint32_t x) {
  assert(c->off + sizeof(x) <= TB_CODE_SIZE);
  memcpy(c->buf + c->off, &x, sizeof(x));
  c->off += sizeof(x);
}

// 发射返回指令
static void emit_ret(CodeBuf *c) {
  emit1(c, 0xc3);
}

// 分配可执行内存
static uint8_t *alloc_code(size_t size) {
#ifdef _WIN32
  void *p = VirtualAlloc(NULL, size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
  assert(p != NULL);
  return p;
#elif defined(__linux__)
  void *p = mmap(NULL, size, PROT_READ | PROT_WRITE | PROT_EXEC,
      MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  assert(p != MAP_FAILED);
  return p;
#else
# error "CONFIG_JIT requires an executable-memory allocator for this host"
#endif
}

// 根据位宽计算掩码
static uint32_t width_mask(uint32_t width) {
  assert(width == 1 || width == 2 || width == 4);
  return width == 4 ? 0xffffffffu : ((1u << (width * 8)) - 1);
}

// 计算符号位位置
static uint32_t sign_bit(uint32_t width) {
  return 1u << (width * 8 - 1);
}

// IR执行函数：加载立即数到临时寄存器
static void rtlh_li(uint32_t dst, uint32_t imm) {
  jit_tmp[dst] = imm;
}

// IR执行函数：从寄存器加载到临时寄存器
static void rtlh_lr(uint32_t dst, uint32_t reg, uint32_t width) {
  assert(reg <= R_EDI);
  switch (width) {
    case 1: jit_tmp[dst] = reg_b(reg); break;
    case 2: jit_tmp[dst] = reg_w(reg); break;
    case 4: jit_tmp[dst] = reg_l(reg); break;
    default: assert(0);
  }
}

// IR执行函数：从临时寄存器存储到寄存器
static void rtlh_sr(uint32_t reg, uint32_t width, uint32_t src) {
  assert(reg <= R_EDI);
  switch (width) {
    case 1: reg_b(reg) = jit_tmp[src]; break;
    case 2: reg_w(reg) = jit_tmp[src]; break;
    case 4: reg_l(reg) = jit_tmp[src]; break;
    default: assert(0);
  }
}

// IR执行函数：移动（临时寄存器间复制）
static void rtlh_mv(uint32_t dst, uint32_t src) {
  jit_tmp[dst] = jit_tmp[src];
}

// IR执行函数：加法
static void rtlh_add(uint32_t dst, uint32_t src1, uint32_t src2) {
  jit_tmp[dst] = jit_tmp[src1] + jit_tmp[src2];
}

// IR执行函数：减法
static void rtlh_sub(uint32_t dst, uint32_t src1, uint32_t src2) {
  jit_tmp[dst] = jit_tmp[src1] - jit_tmp[src2];
}

// IR执行函数：与
static void rtlh_and(uint32_t dst, uint32_t src1, uint32_t src2) {
  jit_tmp[dst] = jit_tmp[src1] & jit_tmp[src2];
}

// IR执行函数：或
static void rtlh_or(uint32_t dst, uint32_t src1, uint32_t src2) {
  jit_tmp[dst] = jit_tmp[src1] | jit_tmp[src2];
}

// IR执行函数：异或
static void rtlh_xor(uint32_t dst, uint32_t src1, uint32_t src2) {
  jit_tmp[dst] = jit_tmp[src1] ^ jit_tmp[src2];
}

// IR执行函数：左移
static void rtlh_shl(uint32_t dst, uint32_t src, uint32_t imm) {
  jit_tmp[dst] = jit_tmp[src] << imm;
}

// IR执行函数：从内存加载到临时寄存器
static void rtlh_lm(uint32_t dst, uint32_t addr, uint32_t width) {
  jit_tmp[dst] = vaddr_read(jit_tmp[addr], width);
}

// IR执行函数：从临时寄存器存储到内存
static void rtlh_sm(uint32_t addr, uint32_t width, uint32_t src) {
  vaddr_write(jit_tmp[addr], width, jit_tmp[src]);
}

// IR执行函数：更新ZF和SF标志位
static void rtlh_update_zfsf(uint32_t src, uint32_t width) {
  uint32_t mask = width_mask(width);
  uint32_t val = jit_tmp[src] & mask;
  cpu.ZF = (val == 0);
  cpu.SF = (val & sign_bit(width)) != 0;
}

// IR执行函数：更新加法相关标志位（CF, OF, ZF, SF）
static void rtlh_update_add_flags(uint32_t src1, uint32_t src2, uint32_t res, uint32_t width) {
  uint32_t mask = width_mask(width);
  uint32_t sign = sign_bit(width);
  uint32_t a = jit_tmp[src1] & mask;
  uint32_t b = jit_tmp[src2] & mask;
  uint32_t r = jit_tmp[res] & mask;

  cpu.CF = (r < a);
  cpu.OF = ((~(a ^ b) & (a ^ r) & sign) != 0);
  cpu.ZF = (r == 0);
  cpu.SF = (r & sign) != 0;
}

// IR执行函数：更新减法相关标志位
static void rtlh_update_sub_flags(uint32_t src1, uint32_t src2, uint32_t res, uint32_t width) {
  uint32_t mask = width_mask(width);
  uint32_t sign = sign_bit(width);
  uint32_t a = jit_tmp[src1] & mask;
  uint32_t b = jit_tmp[src2] & mask;
  uint32_t r = jit_tmp[res] & mask;

  cpu.CF = (a < b);
  cpu.OF = (((a ^ b) & (a ^ r) & sign) != 0);
  cpu.ZF = (r == 0);
  cpu.SF = (r & sign) != 0;
}

// IR执行函数：清除CF和OF标志
static void rtlh_clear_cf_of(void) {
  cpu.CF = 0;
  cpu.OF = 0;
}

// IR执行函数：入栈操作
static void rtlh_push(uint32_t src) {
  cpu.esp -= 4;
  vaddr_write(cpu.esp, 4, jit_tmp[src]);
}

// IR执行函数：出栈操作
static void rtlh_pop(uint32_t dst) {
  jit_tmp[dst] = vaddr_read(cpu.esp, 4);
  cpu.esp += 4;
}

//评估条件码（根据EFLAGS状态判断条件是否满足）
static bool rtlh_eval_cc(uint32_t subcode) {
  bool cc;
  switch (subcode & 0xe) {
    case 0x0: cc = cpu.OF; break;
    case 0x2: cc = cpu.CF; break;
    case 0x4: cc = cpu.ZF; break;
    case 0x6: cc = cpu.CF || cpu.ZF; break;
    case 0x8: cc = cpu.SF; break;
    case 0xa: cc = false; break;
    case 0xc: cc = cpu.SF != cpu.OF; break;
    case 0xe: cc = cpu.ZF || (cpu.SF != cpu.OF); break;
    default: assert(0);
  }
  return (subcode & 1) ? !cc : cc;
}

// IR执行函数：退出并设置EIP为指定地址
static void rtlh_exit_eip(uint32_t pc) {
  cpu.eip = pc;
}

// IR执行函数：退出并从临时寄存器设置EIP
static void rtlh_exit_tmp(uint32_t src) {
  cpu.eip = jit_tmp[src];
}

// IR执行函数：条件跳转退出
static void rtlh_exit_jcc(uint32_t subcode, uint32_t target, uint32_t fallthrough) {
  cpu.eip = rtlh_eval_cc(subcode) ? target : fallthrough;
}

// 回退到解释器执行单条指令
static void jit_fallback_one(void) {
  exec_wrapper(false);
}

// ============ 32位x86平台代码生成 ============
#if defined(__i386__)
// 发射绝对调用指令（调用target指向的函数）
static void emit_call_abs(CodeBuf *c, void *target) {
  emit1(c, 0xe8);
  uintptr_t next = (uintptr_t)(c->buf + c->off + 4);
  intptr_t rel = (intptr_t)target - (intptr_t)next;
  assert(rel >= INT32_MIN && rel <= INT32_MAX);
  emit4(c, (uint32_t)rel);
}

// 发射push立即数指令
static void emit_push_imm(CodeBuf *c, uint32_t imm) {
  emit1(c, 0x68);
  emit4(c, imm);
}

// 发射add esp指令（平衡栈帧）
static void emit_add_esp(CodeBuf *c, uint32_t bytes) {
  if (bytes == 0) {
    return;
  }
  assert(bytes <= 127);
  emit1(c, 0x83);
  emit1(c, 0xc4);
  emit1(c, bytes);
}

// 调用helper函数（通过栈传递参数）
static void emit_call_helper(CodeBuf *c, void *target, const uint32_t *args, int nr_args) {
  for (int i = nr_args - 1; i >= 0; i--) {
    emit_push_imm(c, args[i]);
  }
  emit_call_abs(c, target);
  emit_add_esp(c, nr_args * 4);
}

// ============ 64位x86_64平台代码生成 ============
#elif defined(__x86_64__)
// 发射8字节数据
static void emit8(CodeBuf *c, uint64_t x) {
  assert(c->off + sizeof(x) <= TB_CODE_SIZE);
  memcpy(c->buf + c->off, &x, sizeof(x));
  c->off += sizeof(x);
}

// 发射mov指令将立即数加载到指定参数寄存器
static void emit_mov_arg_imm(CodeBuf *c, int arg, uint32_t imm) {
  static const uint8_t mov_arg[] = {0xbf, 0xbe, 0xba, 0xb9};  // rdi, rsi, rdx, rcx
  assert(arg >= 0 && arg < 4);
  emit1(c, mov_arg[arg]);
  emit4(c, imm);
}

// 发射绝对调用指令（64位使用mov+jmp方式）
static void emit_call_abs(CodeBuf *c, void *target) {
  emit1(c, 0x48);
  emit1(c, 0xb8);
  emit8(c, (uint64_t)(uintptr_t)target);
  emit1(c, 0xff);
  emit1(c, 0xd0);
}

// 调用helper函数（通过寄存器传递参数）
static void emit_call_helper(CodeBuf *c, void *target, const uint32_t *args, int nr_args) {
  assert(nr_args <= 4);
  for (int i = 0; i < nr_args; i++) {
    emit_mov_arg_imm(c, i, args[i]);
  }
  emit1(c, 0x48);
  emit1(c, 0x83);
  emit1(c, 0xec);
  emit1(c, 0x08);  // sub rsp, 8
  emit_call_abs(c, target);
  emit1(c, 0x48);
  emit1(c, 0x83);
  emit1(c, 0xc4);
  emit1(c, 0x08);  // add rsp, 8
}
#else
# error "CONFIG_JIT currently supports native x86 or x86_64 only"
#endif

// 发射调用0参数helper
static void emit_helper0(CodeBuf *c, void *target) {
  emit_call_helper(c, target, NULL, 0);
}

// 发射调用1参数helper
static void emit_helper1(CodeBuf *c, void *target, uint32_t a) {
  uint32_t args[] = {a};
  emit_call_helper(c, target, args, 1);
}

// 发射调用2参数helper
static void emit_helper2(CodeBuf *c, void *target, uint32_t a, uint32_t b) {
  uint32_t args[] = {a, b};
  emit_call_helper(c, target, args, 2);
}

// 发射调用3参数helper
static void emit_helper3(CodeBuf *c, void *target, uint32_t a, uint32_t b, uint32_t d) {
  uint32_t args[] = {a, b, d};
  emit_call_helper(c, target, args, 3);
}

// 发射调用4参数helper
static void emit_helper4(CodeBuf *c, void *target, uint32_t a, uint32_t b, uint32_t d, uint32_t e) {
  uint32_t args[] = {a, b, d, e};
  emit_call_helper(c, target, args, 4);
}

// 将IR块编译为机器码
static void compile_ir(CodeBuf *c, const IRBlock *block) {
  for (int i = 0; i < block->nr; i++) {
    const IR *ir = &block->ir[i];
    switch (ir->op) {
      case IR_LI: emit_helper2(c, rtlh_li, ir->a, ir->b); break;
      case IR_LR: emit_helper3(c, rtlh_lr, ir->a, ir->b, ir->c); break;
      case IR_SR: emit_helper3(c, rtlh_sr, ir->a, ir->b, ir->c); break;
      case IR_MV: emit_helper2(c, rtlh_mv, ir->a, ir->b); break;
      case IR_ADD: emit_helper3(c, rtlh_add, ir->a, ir->b, ir->c); break;
      case IR_SUB: emit_helper3(c, rtlh_sub, ir->a, ir->b, ir->c); break;
      case IR_AND: emit_helper3(c, rtlh_and, ir->a, ir->b, ir->c); break;
      case IR_OR: emit_helper3(c, rtlh_or, ir->a, ir->b, ir->c); break;
      case IR_XOR: emit_helper3(c, rtlh_xor, ir->a, ir->b, ir->c); break;
      case IR_SHL: emit_helper3(c, rtlh_shl, ir->a, ir->b, ir->c); break;
      case IR_LM: emit_helper3(c, rtlh_lm, ir->a, ir->b, ir->c); break;
      case IR_SM: emit_helper3(c, rtlh_sm, ir->a, ir->b, ir->c); break;
      case IR_UPDATE_ZFSF: emit_helper2(c, rtlh_update_zfsf, ir->a, ir->b); break;
      case IR_UPDATE_ADD_FLAGS: emit_helper4(c, rtlh_update_add_flags, ir->a, ir->b, ir->c, ir->d); break;
      case IR_UPDATE_SUB_FLAGS: emit_helper4(c, rtlh_update_sub_flags, ir->a, ir->b, ir->c, ir->d); break;
      case IR_CLEAR_CF_OF: emit_helper0(c, rtlh_clear_cf_of); break;
      case IR_PUSH: emit_helper1(c, rtlh_push, ir->a); break;
      case IR_POP: emit_helper1(c, rtlh_pop, ir->a); break;
      case IR_EXIT_EIP: emit_helper1(c, rtlh_exit_eip, ir->a); break;
      case IR_EXIT_TMP: emit_helper1(c, rtlh_exit_tmp, ir->a); break;
      case IR_EXIT_JCC: emit_helper3(c, rtlh_exit_jcc, ir->a, ir->b, ir->c); break;
      case IR_FALLBACK: emit_helper0(c, jit_fallback_one); break;
      default: assert(0);
    }
  }
  emit_ret(c);
}

// 安全模式：使用解释器执行
#ifndef CONFIG_JIT_SAFE
// 从PC读取1字节
static uint8_t fetch8(vaddr_t pc) {
  return vaddr_read(pc, 1);
}

// 从PC读取4字节
static uint32_t fetch32(vaddr_t pc) {
  return vaddr_read(pc, 4);
}

// 操作数结构（寄存器或内存）
typedef struct {
  bool is_reg; // true=寄存器, false=内存
  uint32_t reg;       // 寄存器编号
  uint32_t addr_tmp;  // 地址临时寄存器编号
} JitOperand;

// 解码ModR/M寻址模式，返回是否成功
static bool decode_rm_addr(IRBlock *block, vaddr_t *pc, uint8_t modrm, uint32_t addr_tmp) {
  uint32_t mod = modrm >> 6;
  uint32_t rm = modrm & 7;

  if (mod == 3) {
    return false;
  }

  if (rm == 4) {
    // 处理SIB字节
    uint8_t sib = fetch8(*pc);
    *pc += 1;
    uint32_t scale = sib >> 6;
    uint32_t index = (sib >> 3) & 7;
    uint32_t base = sib & 7;

    if (mod == 0 && base == 5) {
      // [disp32]寻址
      ir_emit(block, IR_LI, addr_tmp, fetch32(*pc), 0, 0);
      *pc += 4;
    } else {
      ir_emit(block, IR_LR, addr_tmp, base, 4, 0);
    }

    if (index != 4) {
      // 处理index寄存器
      ir_emit(block, IR_LR, 7, index, 4, 0);
      if (scale != 0) {
        ir_emit(block, IR_SHL, 7, 7, scale, 0);
      }
      ir_emit(block, IR_ADD, addr_tmp, addr_tmp, 7, 0);
    }
  } else if (mod == 0 && rm == 5) {
    // [disp32]寻址
    ir_emit(block, IR_LI, addr_tmp, fetch32(*pc), 0, 0);
    *pc += 4;
  } else {
    ir_emit(block, IR_LR, addr_tmp, rm, 4, 0);
  }

  // 处理偏移量
  if (mod == 1) {
    ir_emit(block, IR_LI, 7, (uint32_t)(int32_t)(int8_t)fetch8(*pc), 0, 0);
    ir_emit(block, IR_ADD, addr_tmp, addr_tmp, 7, 0);
    *pc += 1;
  } else if (mod == 2) {
    ir_emit(block, IR_LI, 7, fetch32(*pc), 0, 0);
    ir_emit(block, IR_ADD, addr_tmp, addr_tmp, 7, 0);
    *pc += 4;
  } else if (mod != 0) {
    return false;
  }

  return true;
}

// 解码ModR/M操作数（reg字段和rm字段）
static bool decode_modrm_operand(IRBlock *block, vaddr_t *pc, uint8_t *reg, JitOperand *rmop) {
  uint8_t modrm = fetch8(*pc);
  *pc += 1;

  uint8_t mod = modrm >> 6;
  if ((modrm >> 6) != 3) {
    //内存寻址
    rmop->is_reg = false;
    rmop->addr_tmp = 6;
    if (!decode_rm_addr(block, pc, modrm, rmop->addr_tmp)) {
      return false;
    }
  } else {
    // 寄存器寻址
    rmop->is_reg = true;
    rmop->reg = modrm & 7;
  }

  *reg = (modrm >> 3) & 7;
  (void)mod;
  return true;
}

// 发射加载操作数到临时寄存器
static void emit_operand_load(IRBlock *block, const JitOperand *op, uint32_t dst, uint32_t width) {
  if (op->is_reg) {
    ir_emit(block, IR_LR, dst, op->reg, width, 0);
  } else {
    ir_emit(block, IR_LM, dst, op->addr_tmp, width, 0);
  }
}

// 发射存储操作数到目标
static void emit_operand_store(IRBlock *block, const JitOperand *op, uint32_t width, uint32_t src) {
  if (op->is_reg) {
    ir_emit(block, IR_SR, op->reg, width, src, 0);
  } else {
    ir_emit(block, IR_SM, op->addr_tmp, width, src, 0);
  }
}

// 发射：寄存器->操作数（reg to r/m）
static void emit_mov_r2op(IRBlock *block, const JitOperand *dst, uint32_t src, uint32_t width) {
  ir_emit(block, IR_LR, 0, src, width, 0);
  emit_operand_store(block, dst, width, 0);
}

// 发射：操作数->寄存器（r/m to reg）
static void emit_mov_op2r(IRBlock *block, uint32_t dst, const JitOperand *src, uint32_t width) {
  emit_operand_load(block, src, 0, width);
  ir_emit(block, IR_SR, dst, width, 0, 0);
}

// 发射二元运算（加载操作数、执行运算、更新标志、写回）
static void emit_binary_op(IRBlock *block, IROp op, JitOperand *dst, uint32_t src_tmp, uint32_t width, bool write_back) {
  emit_operand_load(block, dst, 0, width);
  ir_emit(block, op, 2, 0, 1, 0);
  if (op == IR_ADD) {
    ir_emit(block, IR_UPDATE_ADD_FLAGS, 0, 1, 2, width);
  } else if (op == IR_SUB) {
    ir_emit(block, IR_UPDATE_SUB_FLAGS, 0, 1, 2, width);
  } else {
    ir_emit(block, IR_UPDATE_ZFSF, 2, width, 0, 0);
    ir_emit(block, IR_CLEAR_CF_OF, 0, 0, 0, 0);
  }
  if (write_back) {
    emit_operand_store(block, dst, width, 2);
  }
  (void)src_tmp;
}

// 发射：立即数/寄存器到操作数的二元运算
static void emit_binary_r2op_width(IRBlock *block, IROp op, JitOperand *dst, uint32_t src, uint32_t width, bool write_back) {
  ir_emit(block, IR_LR, 1, src, width, 0);
  emit_binary_op(block, op, dst, 1, width, write_back);
}

// 发射：操作数到寄存器的二元运算
static void emit_binary_op2r_width(IRBlock *block, IROp op, uint32_t dst, const JitOperand *src, uint32_t width, bool write_back) {
  JitOperand dstop = {
    .is_reg = true,
    .reg = dst,
  };
  emit_operand_load(block, src, 1, width);
  emit_binary_op(block, op, &dstop, 1, width, write_back);
}

// 发射：立即数到操作数的二元运算
static void emit_binary_i2op_width(IRBlock *block, IROp op, JitOperand *dst, uint32_t imm, uint32_t width, bool write_back) {
  ir_emit(block, IR_LI, 1, imm, 0, 0);
  emit_binary_op(block, op, dst, 1, width, write_back);
}

// 默认4字节宽度的二元运算发射函数
static void emit_binary_r2op(IRBlock *block, IROp op, JitOperand *dst, uint32_t src, bool write_back) {
  emit_binary_r2op_width(block, op, dst, src, 4, write_back);
}

static void emit_binary_op2r(IRBlock *block, IROp op, uint32_t dst, const JitOperand *src, bool write_back) {
  emit_binary_op2r_width(block, op, dst, src, 4, write_back);
}

// Group1操作码映射（ADD/OR/SUB/AND/XOR/CMP）
static bool group1_op(uint32_t ext, IROp *op, bool *write_back) {
  *write_back = true;
  switch (ext) {
    case 0: *op = IR_ADD; return true;
    case 1: *op = IR_OR; return true;
    case 4: *op = IR_AND; return true;
    case 5: *op = IR_SUB; return true;
    case 6: *op = IR_XOR; return true;
    case 7: *op = IR_SUB; *write_back = false; return true;
    default: return false;
  }
}

// 发射TEST指令（与运算并更新ZF/SF）
static void emit_test_i2op(IRBlock *block, JitOperand *op, uint32_t imm, uint32_t width) {
  emit_operand_load(block, op, 0, width);
  ir_emit(block, IR_LI, 1, imm, 0, 0);
  ir_emit(block, IR_AND, 2, 0, 1, 0);
  ir_emit(block, IR_UPDATE_ZFSF, 2, width, 0, 0);
  ir_emit(block, IR_CLEAR_CF_OF, 0, 0, 0, 0);
}

// 翻译Group1指令（0x80/0x81/0x83）
static bool translate_group1(IRBlock *block, vaddr_t *pc, uint32_t width, bool sign_ext_imm8) {
  uint8_t ext;
  JitOperand rmop;
  vaddr_t p = *pc + 1;
  if (!decode_modrm_operand(block, &p, &ext, &rmop)) {
    return false;
  }

  IROp op;
  bool write_back;
  if (!group1_op(ext, &op, &write_back)) {
    return false;
  }

  uint32_t imm;
  if (width == 1) {
    imm = fetch8(p);
    p += 1;
  } else if (sign_ext_imm8) {
    imm = (uint32_t)(int32_t)(int8_t)fetch8(p);
    p += 1;
  } else {
    imm = fetch32(p);
    p += 4;
  }

  emit_binary_i2op_width(block, op, &rmop, imm, width, write_back);
  *pc = p;
  return true;
}
#endif

// 翻译单条x86指令，返回是否成功
static bool translate_one(IRBlock *block, vaddr_t *pc, bool *end_tb) {
#ifdef CONFIG_JIT_SAFE
  (void)block;
  (void)pc;
  (void)end_tb;
  return false;
#else
  // 仅翻译用户地址空间的指令
  if (*pc < JIT_USER_BASE) {
    return false;
  }

  uint8_t op = fetch8(*pc);

  // NOP指令
  if (op == 0x90) {
    *pc += 1;
    return true;
  }

  // MOV reg, imm32 (0xb8-0xbf)
  if (op >= 0xb8 && op <= 0xbf) {
    uint32_t reg = op - 0xb8;
    uint32_t imm = fetch32(*pc + 1);
    ir_emit(block, IR_LI, 0, imm, 0, 0);
    ir_emit(block, IR_SR, reg, 4, 0, 0);
    *pc += 5;
    return true;
  }

  // MOV reg, imm8 (0xb0-0xb7)
  if (op >= 0xb0 && op <= 0xb7) {
    uint32_t reg = op - 0xb0;
    uint32_t imm = fetch8(*pc + 1);
    ir_emit(block, IR_LI, 0, imm, 0, 0);
    ir_emit(block, IR_SR, reg, 1, 0, 0);
    *pc += 2;
    return true;
  }

  // PUSH reg (0x50-0x57)
  if (op >= 0x50 && op <= 0x57) {
    ir_emit(block, IR_LR, 0, op - 0x50, 4, 0);
    ir_emit(block, IR_PUSH, 0, 0, 0, 0);
    *pc += 1;
    return true;
  }

  // POP reg (0x58-0x5f)
  if (op >= 0x58 && op <= 0x5f) {
    ir_emit(block, IR_POP, 0, 0, 0, 0);
    ir_emit(block, IR_SR, op - 0x58, 4, 0, 0);
    *pc += 1;
    return true;
  }

  // PUSH imm32 (0x68)
  if (op == 0x68) {
    ir_emit(block, IR_LI, 0, fetch32(*pc + 1), 0, 0);
    ir_emit(block, IR_PUSH, 0, 0, 0, 0);
    *pc += 5;
    return true;
  }

  // PUSH imm8 (0x6a)
  if (op == 0x6a) {
    ir_emit(block, IR_LI, 0, (uint32_t)(int32_t)(int8_t)fetch8(*pc + 1), 0, 0);
    ir_emit(block, IR_PUSH, 0, 0, 0, 0);
    *pc += 2;
    return true;
  }

  // LEAVE指令 (0xc9)
  if (op == 0xc9) {
    ir_emit(block, IR_LR, 0, R_EBP, 4, 0);
    ir_emit(block, IR_SR, R_ESP, 4, 0, 0);
    ir_emit(block, IR_POP, 0, 0, 0, 0);
    ir_emit(block, IR_SR, R_EBP, 4, 0, 0);
    *pc += 1;
    return true;
  }

  // MOV [addr], EAX / MOV EAX, [addr] (0xa0-0xa3)
  if (op >= 0xa0 && op <= 0xa3) {
    uint32_t addr = fetch32(*pc + 1);
    uint32_t width = (op == 0xa0 || op == 0xa2) ? 1 : 4;
    ir_emit(block, IR_LI, 6, addr, 0, 0);
    if (op == 0xa0 || op == 0xa1) {
      ir_emit(block, IR_LM, 0, 6, width, 0);
      ir_emit(block, IR_SR, R_EAX, width, 0, 0);
    } else {
      ir_emit(block, IR_LR, 0, R_EAX, width, 0);
      ir_emit(block, IR_SM, 6, width, 0, 0);
    }
    *pc += 5;
    return true;
  }

  // MOV r/m, reg / MOV r/m8, reg8 等 (0x88-0x8b)
  if (op == 0x88 || op == 0x89 || op == 0x8a || op == 0x8b) {
    uint8_t reg;
    JitOperand rmop;
    vaddr_t p = *pc + 1;
    if (!decode_modrm_operand(block, &p, &reg, &rmop)) {
      return false;
    }
    uint32_t width = (op == 0x88 || op == 0x8a) ? 1 : 4;
    if (op == 0x88 || op == 0x89) {
      emit_mov_r2op(block, &rmop, reg, width);
    } else {
      emit_mov_op2r(block, reg, &rmop, width);
    }
    *pc = p;
    return true;
  }

  // POP r/m (0x8f)
  if (op == 0x8f) {
    uint8_t ext;
    JitOperand rmop;
    vaddr_t p = *pc + 1;
    if (!decode_modrm_operand(block, &p, &ext, &rmop) || ext != 0) {
      return false;
    }
    ir_emit(block, IR_POP, 0, 0, 0, 0);
    emit_operand_store(block, &rmop, 4, 0);
    *pc = p;
    return true;
  }

  // LEA reg, [mem] (0x8d)
  if (op == 0x8d) {
    uint8_t reg;
    JitOperand rmop;
    vaddr_t p = *pc + 1;
    if (!decode_modrm_operand(block, &p, &reg, &rmop) || rmop.is_reg) {
      return false;
    }
    ir_emit(block, IR_SR, reg, 4, rmop.addr_tmp, 0);
    *pc = p;
    return true;
  }

  // MOV r/m, imm (0xc6/0xc7)
  if (op == 0xc6 || op == 0xc7) {
    uint8_t ext;
    JitOperand rmop;
    vaddr_t p = *pc + 1;
    if (!decode_modrm_operand(block, &p, &ext, &rmop) || ext != 0) {
      return false;
    }
    uint32_t width = (op == 0xc6) ? 1 : 4;
    uint32_t imm = (width == 1) ? fetch8(p) : fetch32(p);
    ir_emit(block, IR_LI, 0, imm, 0, 0);
    emit_operand_store(block, &rmop, width, 0);
    *pc = p + width;
    return true;
  }

  // ADD/SUB/CMP指令 (0x01/0x03/0x29/0x2b/0x39/0x3b)
  if (op == 0x01 || op == 0x03 || op == 0x29 || op == 0x2b || op == 0x39 || op == 0x3b) {
    uint8_t reg;
    JitOperand rmop;
    vaddr_t p = *pc + 1;
    if (!decode_modrm_operand(block, &p, &reg, &rmop)) {
      return false;
    }
    bool is_add = (op == 0x01 || op == 0x03);
    bool is_cmp = (op == 0x39 || op == 0x3b);
    IROp irop = is_add ? IR_ADD : IR_SUB;
    if (op == 0x01 || op == 0x29 || op == 0x39) {
      emit_binary_r2op(block, irop, &rmop, reg, !is_cmp);
    } else {
      emit_binary_op2r(block, irop, reg, &rmop, !is_cmp);
    }
    *pc = p;
    return true;
  }

  // OR/AND/XOR指令 (0x08-0x0b, 0x20-0x23, 0x30-0x33, 0x84-0x85)
  if (op == 0x08 || op == 0x09 || op == 0x0a || op == 0x0b ||
      op == 0x20 || op == 0x21 || op == 0x22 || op == 0x23 ||
      op == 0x30 || op == 0x31 || op == 0x32 || op == 0x33 ||
      op == 0x84 || op == 0x85) {
    uint8_t reg;
    JitOperand rmop;
    vaddr_t p = *pc + 1;
    if (!decode_modrm_operand(block, &p, &reg, &rmop)) {
      return false;
    }
    uint32_t width = ((op & 1) == 0) ? 1 : 4;
    IROp irop = ((op & 0xfe) == 0x08) ? IR_OR : (((op & 0xfe) == 0x20 || op == 0x84 || op == 0x85) ? IR_AND : IR_XOR);
    bool write_back = (op != 0x84 && op != 0x85);
    if (op == 0x0a || op == 0x0b || op == 0x22 || op == 0x23 || op == 0x32 || op == 0x33) {
      emit_binary_op2r_width(block, irop, reg, &rmop, width, write_back);
    } else {
      emit_binary_r2op_width(block, irop, &rmop, reg, width, write_back);
    }
    *pc = p;
    return true;
  }

  // Group1立即数指令 (0x80/0x81/0x83)
  if (op == 0x80 || op == 0x81 || op == 0x83) {
    uint32_t width = (op == 0x80) ? 1 : 4;
    bool sign_ext_imm8 = (op == 0x83);
    return translate_group1(block, pc, width, sign_ext_imm8);
  }

  // TEST指令 (0xf6/0xf7)
  if (op == 0xf6 || op == 0xf7) {
    uint8_t ext;
    JitOperand rmop;
    vaddr_t p = *pc + 1;
    if (!decode_modrm_operand(block, &p, &ext, &rmop)) {
      return false;
    }
    if (ext != 0) {
      return false;
    }
    uint32_t width = (op == 0xf6) ? 1 : 4;
    uint32_t imm = (width == 1) ? fetch8(p) : fetch32(p);
    p += width;
    emit_test_i2op(block, &rmop, imm, width);
    *pc = p;
    return true;
  }

  // CALL rel32 (0xe8)
  if (op == 0xe8) {
    uint32_t fallthrough = *pc + 5;
    uint32_t target = fallthrough + fetch32(*pc + 1);
    ir_emit(block, IR_LI, 0, fallthrough, 0, 0);
    ir_emit(block, IR_PUSH, 0, 0, 0, 0);
    ir_emit(block, IR_EXIT_EIP, target, 0, 0, 0);
    *pc = fallthrough;
    *end_tb = true;
    return true;
  }

  // RET指令 (0xc3)
  if (op == 0xc3) {
    ir_emit(block, IR_POP, 0, 0, 0, 0);
    ir_emit(block, IR_EXIT_TMP, 0, 0, 0, 0);
    *pc += 1;
    *end_tb = true;
    return true;
  }

  // CALL/JMP r/m (0xff)
  if (op == 0xff) {
    uint8_t ext;
    JitOperand rmop;
    vaddr_t p = *pc + 1;
    if (!decode_modrm_operand(block, &p, &ext, &rmop)) {
      return false;
    }
    if (ext == 2 || ext == 4 || ext == 6) {
      emit_operand_load(block, &rmop, 0, 4);
      if (ext == 6) {
        // PUSH r/m
        ir_emit(block, IR_PUSH, 0, 0, 0, 0);
      } else {
        // CALL/JMP r/m
        if (ext == 2) {
          ir_emit(block, IR_LI, 1, p, 0, 0);
          ir_emit(block, IR_PUSH, 1, 0, 0, 0);
        }
        ir_emit(block, IR_EXIT_TMP, 0, 0, 0, 0);
        *end_tb = true;
      }
      *pc = p;
      return true;
    }
    return false;
  }

  // 条件跳转指令 (0x70-0x7f)
  if (op >= 0x70 && op <= 0x7f) {
    uint32_t target = *pc + 2 + (int8_t)fetch8(*pc + 1);
    uint32_t fallthrough = *pc + 2;
    ir_emit(block, IR_EXIT_JCC, op & 0xf, target, fallthrough, 0);
    *pc = fallthrough;
    *end_tb = true;
    return true;
  }

  // 两字节指令前缀 (0x0f)
  if (op == 0x0f) {
    uint8_t op2 = fetch8(*pc + 1);
    // MOVZX/MOVSX (0x0f0xb6/0xb7)
    if (op2 == 0xb6 || op2 == 0xb7) {
      uint8_t reg;
      JitOperand rmop;
      vaddr_t p = *pc + 2;
      if (!decode_modrm_operand(block, &p, &reg, &rmop)) {
        return false;
      }
      uint32_t width = (op2 == 0xb6) ? 1 : 2;
      emit_operand_load(block, &rmop, 0, width);
      ir_emit(block, IR_SR, reg, 4, 0, 0);
      *pc = p;
      return true;
    }

    // 条件跳转扩展指令 (0x0f 0x80-0x8f)
    if (op2 >= 0x80 && op2 <= 0x8f) {
      uint32_t target = *pc + 6 + fetch32(*pc + 2);
      uint32_t fallthrough = *pc + 6;
      ir_emit(block, IR_EXIT_JCC, op2 & 0xf, target, fallthrough, 0);
      *pc = fallthrough;
      *end_tb = true;
      return true;
    }
    return false;
  }

  // JMP rel8 (0xeb)
  if (op == 0xeb) {
    uint32_t target = *pc + 2 + (int8_t)fetch8(*pc + 1);
    ir_emit(block, IR_EXIT_EIP, target, 0, 0, 0);
    *pc += 2;
    *end_tb = true;
    return true;
  }

  // JMP rel32 (0xe9)
  if (op == 0xe9) {
    uint32_t target = *pc + 5 + fetch32(*pc + 1);
    ir_emit(block, IR_EXIT_EIP, target, 0, 0, 0);
    *pc += 5;
    *end_tb = true;
    return true;
  }

  return false;
#endif
}

// 翻译函数：将Guest PC处的指令编译为TB
TB *jit_translate(vaddr_t start_pc) {
  //分配新的TB
  TB *tb = malloc(sizeof(*tb));
  assert(tb != NULL);

  tb->pc = start_pc;
  tb->cr3 = current_asid();
  tb->code = alloc_code(TB_CODE_SIZE);
  tb->size = 0;
  tb->nr_instr = 0;
  tb->next = NULL;

  // IR块初始化
  IRBlock block;
  memset(&block, 0, sizeof(block));

  // 循环翻译指令直到达到最大条数或遇到控制流指令
  vaddr_t pc = start_pc;
  int translated = 0;
  bool end_tb = false;

  while (translated < TB_MAX_INSTR && !end_tb) {
    if (!translate_one(&block, &pc, &end_tb)) {
      // 翻译失败：发射回退指令并结束TB
      if (translated > 0) {
        ir_emit(&block, IR_EXIT_EIP, pc, 0, 0, 0);
      }
      ir_emit(&block, IR_FALLBACK, 0, 0, 0, 0);
      translated++;
      end_tb = true;
      break;
    }
    translated++;
  }

  // 正常结束TB但未翻译满：发射跳转到下一TB
  if (!end_tb) {
    ir_emit(&block, IR_EXIT_EIP, pc, 0, 0, 0);
  }

  // 编译IR为机器码
  CodeBuf cb = {
    .buf = tb->code,
    .off = 0,
  };
  compile_ir(&cb, &block);

  // 保存编译结果并插入缓存
  tb->size = cb.off;
  tb->nr_instr = translated;
  tb_insert(tb);
  return tb;
}

// 执行翻译块
void jit_exec(TB *tb) {
  assert(tb != NULL && tb->code != NULL);
  ((JitFunc)tb->code)();
}

#endif // CONFIG_JIT