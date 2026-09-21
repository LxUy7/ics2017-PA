#include "FLOAT.h"
#include <stdint.h>
#include <assert.h>

FLOAT F_mul_F(FLOAT a, FLOAT b) {
  /* 记录结果符号 */
  int sign = ((a < 0) != (b < 0));

  /* 转为绝对值进行无符号运算 */
  uint32_t ua = (a < 0) ? -(uint32_t)a : (uint32_t)a;
  uint32_t ub = (b < 0) ? -(uint32_t)b : (uint32_t)b;

  /* 分离整数部分与小数部分 */
  uint32_t a_int = ua >> FLOAT_SHIFT;
  uint32_t a_frac = ua & (FLOAT_SCALE - 1);

  uint32_t b_int = ub >> FLOAT_SHIFT;
  uint32_t b_frac = ub & (FLOAT_SCALE - 1);

  /* 根据乘法展开式计算 Q16.16 结果 */
  uint32_t result =
    (a_int * b_int << FLOAT_SHIFT) +
    a_int * b_frac +
    b_int * a_frac +
    ((a_frac * b_frac) >> FLOAT_SHIFT);

  return sign ? -(FLOAT)result : (FLOAT)result;
}

FLOAT F_div_F(FLOAT a, FLOAT b) {
  assert(b != 0);

  /* 记录结果符号 */
  int sign = ((a < 0) != (b < 0));

  /* 转为绝对值进行无符号运算 */
  uint32_t ua = (a < 0) ? -(uint32_t)a : (uint32_t)a;
  uint32_t ub = (b < 0) ? -(uint32_t)b : (uint32_t)b;

  /* 整数部分 */
  uint32_t quotient = ua / ub;

  /* 余数用于继续计算小数部分 */
  uint32_t rem = ua % ub;

  /* 整数部分放到 Q16.16 的高 16 位 */
  uint32_t result = quotient << FLOAT_SHIFT;

  /*
   * 二进制长除法：每次将余数左移一位，相当于继续求下一位小数。
   */
  for (int i = FLOAT_SHIFT - 1; i >= 0; i--) {
    rem <<= 1;

    if (rem >= ub) {
      rem -= ub;
      result |= (1u << i);
    }
  }

  return sign ? -(FLOAT)result : (FLOAT)result;
}

FLOAT f2F(float a) {
  /* 取得 float 的原始位模式 */
  uint32_t bits = *(uint32_t *)(void *)&a;

  int sign = bits >> 31;
  int raw_exp = (bits >> 23) & 0xff;
  uint32_t mantissa = bits & 0x7fffff;

  /* 非规格化数直接按 0 处理 */
  if (raw_exp == 0) {
    return 0;
  }

  /* 去除指数偏置 */
  int exp = raw_exp - 127;

  /* 补上 IEEE754 隐含的最高位 1 */
  uint32_t frac = mantissa | 0x800000;

  uint32_t result;

  /*
   * float:frac × 2^(exp-23)
   *
   * Q16.16:value × 2^16
   *
   * 因此：frac × 2^(exp-7)
   */
  if (exp >= 7)
      result = frac << (exp - 7);
  else
      result = frac >> (7 - exp);

  /* 恢复符号 */
  return sign ? -(FLOAT)result : (FLOAT)result;
}

FLOAT Fabs(FLOAT a) {
  /* 取 Q16.16 定点数的绝对值 */
  return (a < 0) ? -a : a;
}

/* Functions below are already implemented */

FLOAT Fsqrt(FLOAT x) {
  FLOAT dt, t = int2F(2);

  do {
    dt = F_div_int((F_div_F(x, t) - t), 2);
    t += dt;
  } while(Fabs(dt) > 6);

  return t;
}

FLOAT Fpow(FLOAT x, FLOAT y) {
  /* we only compute x^0.333 */
  FLOAT t2, dt, t = int2F(2);

  do {
    t2 = F_mul_F(t, t);
    dt = (F_div_F(x, t2) - t) / 3;
    t += dt;
  } while(Fabs(dt) > 6);

  return t;
}

