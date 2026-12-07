/*
** Math library.
** Copyright (C) 2005-2026 Mike Pall. See Copyright Notice in luajit.h
*/

#include <math.h>

#define lib_math_c
#define LUA_LIB

#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"

#include "lj_obj.h"
#include "lj_str.h"
#include "lj_err.h"
#include "lj_lib.h"
#include "lj_vm.h"
#include "lj_prng.h"
#if LJ_55 && LJ_HASFFI
#include "lj_gc.h"
#include "lj_ctype.h"
#include "lj_cdata.h"
#include "lj_carith.h"
#include "lj_ff.h"
#endif

/* ------------------------------------------------------------------------ */

#if LJ_55 && LJ_HASFFI
/* Lua 5.3+ integer semantics for 64 bit integer cdata arguments. */

/* Return an int64_t cdata result from a fast function fallback. */
static int math_retint64(lua_State *L, int64_t v)
{
  GCcdata *cd = lj_cdata_new_(L, CTID_INT64, 8);
  *(int64_t *)cdataptr(cd) = v;
  setcdataV(L, L->base-1-LJ_FR2, cd);
  lj_gc_check(L);
  return FFH_RES(1);
}

/* Get a number or integer cdata argument. Returns 1 for an integer. */
static int math_arg55(lua_State *L, int narg, int64_t *ip, lua_Number *np)
{
  TValue *o = L->base + narg-1;
  lua_Number n;
  if (o < L->top && tviscdata(o)) {
    int k = lj_lib_cdataint(L, o, ip);
    if (k == 2 && *ip < 0) {  /* uint64_t beyond the int64_t range. */
      *np = (lua_Number)(uint64_t)*ip;
      return 0;
    } else if (k) {
      return 1;
    }
  }
  n = lj_lib_checknum(L, narg);
  if (n >= -9223372036854775808.0 && n < 9223372036854775808.0 &&
      (lua_Number)(*ip = (int64_t)n) == n)
    return 1;
  *np = n;
  return 0;
}

/* Exact comparison a < b of arguments. */
static int math_lt55(int ia, int64_t a, lua_Number na,
		     int ib, int64_t b, lua_Number nb)
{
  if (ia && ib) return a < b;
  if (ia) return lj_carith_cmpi64n(a, nb) == -1;
  if (ib) return lj_carith_cmpi64n(b, na) == 1;
  return na < nb;
}

/* math.min/math.max with integer cdata. Returns the original argument. */
static int math_minmax55(lua_State *L, int ismax)
{
  int i, n = (int)(L->top - L->base), best = 1, bint;
  int64_t bi;
  lua_Number bn;
  for (i = 0; i < n; i++)
    if (tviscdata(L->base+i)) break;
  if (i == n) return 0;  /* No cdata: use the regular path. */
  bint = math_arg55(L, 1, &bi, &bn);
  for (i = 2; i <= n; i++) {
    int64_t xi;
    lua_Number xn;
    int xint = math_arg55(L, i, &xi, &xn);
    if (ismax ? math_lt55(bint, bi, bn, xint, xi, xn) :
		math_lt55(xint, xi, xn, bint, bi, bn)) {
      best = i; bint = xint; bi = xi; bn = xn;
    }
  }
  copyTV(L, L->base-1-LJ_FR2, L->base+best-1);
  return 1;
}
#endif

#define LJLIB_MODULE_math

LJLIB_ASM(math_abs)		LJLIB_REC(.)
{
#if LJ_55 && LJ_HASFFI
  int64_t v;
  int k = (L->base < L->top && tviscdata(L->base)) ?
	  lj_lib_cdataint(L, L->base, &v) : 0;
  if (k) {  /* Integer cdata. */
    if (curr_func(L)->c.ffid == FF_math_abs && k == 1)
      return math_retint64(L, v < 0 ? (int64_t)(0u - (uint64_t)v) : v);
    copyTV(L, L->base-1-LJ_FR2, L->base);  /* Return integer unmodified. */
    return FFH_RES(1);
  }
#endif
  lj_lib_checknumber(L, 1);
  return FFH_RETRY;
}
LJLIB_ASM_(math_floor)		LJLIB_REC(math_round IRFPM_FLOOR)
LJLIB_ASM_(math_ceil)		LJLIB_REC(math_round IRFPM_CEIL)

LJLIB_ASM(math_sqrt)		LJLIB_REC(math_unary IRFPM_SQRT)
{
  lj_lib_checknum(L, 1);
  return FFH_RETRY;
}
LJLIB_ASM_(math_log10)		LJLIB_REC(math_call IRCALL_log10)
LJLIB_ASM_(math_exp)		LJLIB_REC(math_call IRCALL_exp)
LJLIB_ASM_(math_sin)		LJLIB_REC(math_call IRCALL_sin)
LJLIB_ASM_(math_cos)		LJLIB_REC(math_call IRCALL_cos)
LJLIB_ASM_(math_tan)		LJLIB_REC(math_call IRCALL_tan)
LJLIB_ASM_(math_asin)		LJLIB_REC(math_call IRCALL_asin)
LJLIB_ASM_(math_acos)		LJLIB_REC(math_call IRCALL_acos)
LJLIB_ASM_(math_sinh)		LJLIB_REC(math_call IRCALL_sinh)
LJLIB_ASM_(math_cosh)		LJLIB_REC(math_call IRCALL_cosh)
LJLIB_ASM_(math_tanh)		LJLIB_REC(math_call IRCALL_tanh)
LJLIB_ASM_(math_frexp)
LJLIB_ASM_(math_modf)

LJLIB_ASM(math_atan)		LJLIB_REC(.)
{
  double y = lj_lib_checknum(L, 1);
  if (L->base+1 < L->top) {  /* Lua 5.3: math.atan(y [, x]). */
    double x = tvisnil(L->base+1) ? 1.0 : lj_lib_checknum(L, 2);
    setnumV(L->base-1-LJ_FR2, atan2(y, x));
    return FFH_RES(1);
  }
  return FFH_RETRY;
}

LJLIB_ASM(math_log)		LJLIB_REC(math_log)
{
  double x = lj_lib_checknum(L, 1);
  if (L->base+1 < L->top) {
    double y = lj_lib_checknum(L, 2);
#ifdef LUAJIT_NO_LOG2
    x = log(x); y = 1.0 / log(y);
#else
    x = lj_vm_log2(x); y = 1.0 / lj_vm_log2(y);
#endif
    setnumV(L->base-1-LJ_FR2, x*y);  /* Do NOT join the expression to x / y. */
    return FFH_RES(1);
  }
  return FFH_RETRY;
}

LJLIB_LUA(math_deg) /* function(x) return x * 57.29577951308232 end */
LJLIB_LUA(math_rad) /* function(x) return x * 0.017453292519943295 end */

LJLIB_ASM(math_atan2)		LJLIB_REC(.)
{
#if LJ_55 && LJ_HASFFI
  if (curr_func(L)->c.ffid == FF_math_fmod && L->base+1 < L->top &&
      (tviscdata(L->base) || tviscdata(L->base+1))) {
    int64_t a, b;
    lua_Number na, nb;
    int ia = math_arg55(L, 1, &a, &na), ib = math_arg55(L, 2, &b, &nb);
    if (ia && ib) {  /* Integer fmod. */
      if ((uint64_t)b + 1u <= 1u) {  /* Special cases: -1 or 0. */
	if (b == 0) lj_err_callermsg(L, "bad argument #2 to 'fmod' (zero)");
	return math_retint64(L, 0);
      }
      return math_retint64(L, a % b);
    }
    setnumV(L->base-1-LJ_FR2, fmod(ia ? (lua_Number)a : na,
				   ib ? (lua_Number)b : nb));
    return FFH_RES(1);
  }
#endif
  lj_lib_checknum(L, 1);
  lj_lib_checknum(L, 2);
  return FFH_RETRY;
}
LJLIB_ASM_(math_pow)		LJLIB_REC(.)
LJLIB_ASM_(math_fmod)

LJLIB_ASM(math_ldexp)		LJLIB_REC(.)
{
  lj_lib_checknum(L, 1);
#if LJ_DUALNUM && !LJ_TARGET_X86ORX64
  lj_lib_checkint(L, 2);
#else
  lj_lib_checknum(L, 2);
#endif
  return FFH_RETRY;
}

LJLIB_ASM(math_min)		LJLIB_REC(math_minmax IR_MIN)
{
  int i = 0;
#if LJ_55 && LJ_HASFFI
  if (math_minmax55(L, curr_func(L)->c.ffid == FF_math_max))
    return FFH_RES(1);
#endif
  do { lj_lib_checknumber(L, ++i); } while (L->base+i < L->top);
  return FFH_RETRY;
}
LJLIB_ASM_(math_max)		LJLIB_REC(math_minmax IR_MAX)

LJLIB_PUSH(3.14159265358979323846) LJLIB_SET(pi)
LJLIB_PUSH(1e310) LJLIB_SET(huge)

/* ------------------------------------------------------------------------ */

/* This implements a Tausworthe PRNG with period 2^223. Based on:
**   Tables of maximally-equidistributed combined LFSR generators,
**   Pierre L'Ecuyer, 1991, table 3, 1st entry.
** Full-period ME-CF generator with L=64, J=4, k=223, N1=49.
*/

/* Union needed for bit-pattern conversion between uint64_t and double. */
typedef union { uint64_t u64; double d; } U64double;

/* PRNG seeding function. */
static void random_seed(PRNGState *rs, double d)
{
  uint32_t r = 0x11090601;  /* 64-k[i] as four 8 bit constants. */
  int i;
  for (i = 0; i < 4; i++) {
    U64double u;
    uint32_t m = 1u << (r&255);
    r >>= 8;
    u.d = d = d * 3.14159265358979323846 + 2.7182818284590452354;
    if (u.u64 < m) u.u64 += m;  /* Ensure k[i] MSB of u[i] are non-zero. */
    rs->u[i] = u.u64;
  }
  for (i = 0; i < 10; i++)
    (void)lj_prng_u64(rs);
}

/* PRNG extract function. */
LJLIB_PUSH(top-2)  /* Upvalue holds userdata with PRNGState. */
LJLIB_CF(math_random)		LJLIB_REC(.)
{
  int n = (int)(L->top - L->base);
  PRNGState *rs = (PRNGState *)(uddata(udataV(lj_lib_upvalue(L, 1))));
  U64double u;
  double d;
#if LJ_55
  if (n > 0) {  /* Integer arguments, like Lua 5.5. */
    int64_t lo = 1, up;
    uint64_t lim, rv;
    if (n > 2) lj_err_caller(L, LJ_ERR_NARGS);
    if (n == 1) {
      up = lj_lib_checkint64(L, 1);
      if (up == 0) {  /* Random 64 bit integer. */
	lj_lib_pushint64(L, (int64_t)lj_prng_u64(rs));
	return 1;
      }
    } else {
      lo = lj_lib_checkint64(L, 1);
      up = lj_lib_checkint64(L, 2);
    }
    if (lo > up) lj_err_arg(L, 1, LJ_ERR_RNDEMPTY);
    if (lo >= -((int64_t)1 << 53) && up <= ((int64_t)1 << 53)) {
      /* Same as below and in the JIT compiler. */
      u.u64 = lj_prng_u64d(rs);
      d = lj_vm_floor((u.d - 1.0) * ((lua_Number)up - (lua_Number)lo + 1.0)) +
	  (lua_Number)lo;
      setint64V(L->top-1, (int64_t)d);
      return 1;
    }
    /* Project a 64 bit random integer to [lo, up], like Lua 5.5. */
    lim = (uint64_t)up - (uint64_t)lo;
    rv = lj_prng_u64(rs);
    if ((lim & (lim + 1)) > 0) {  /* lim+1 is not a power of 2? */
      uint64_t m = lim;
      m |= m >> 1; m |= m >> 2; m |= m >> 4; m |= m >> 8; m |= m >> 16;
      m |= m >> 32;  /* Smallest 2^b-1 not less than lim. */
      while ((rv &= m) > lim)
	rv = lj_prng_u64(rs);
    } else {
      rv &= lim;
    }
    lj_lib_pushint64(L, (int64_t)((uint64_t)lo + rv));
    return 1;
  }
#endif
  u.u64 = lj_prng_u64d(rs);
  d = u.d - 1.0;
  if (n > 0) {
#if LJ_DUALNUM
    int isint = 1;
    double r1;
    lj_lib_checknumber(L, 1);
    if (tvisint(L->base)) {
      r1 = (lua_Number)intV(L->base);
    } else {
      isint = 0;
      r1 = numV(L->base);
    }
#else
    double r1 = lj_lib_checknum(L, 1);
#endif
    if (n == 1) {
      d = lj_vm_floor(d*r1) + 1.0;  /* d is an int in range [1, r1] */
    } else {
#if LJ_DUALNUM
      double r2;
      lj_lib_checknumber(L, 2);
      if (tvisint(L->base+1)) {
	r2 = (lua_Number)intV(L->base+1);
      } else {
	isint = 0;
	r2 = numV(L->base+1);
      }
#else
      double r2 = lj_lib_checknum(L, 2);
#endif
      d = lj_vm_floor(d*(r2-r1+1.0)) + r1;  /* d is an int in range [r1, r2] */
    }
#if LJ_DUALNUM
    if (isint) {
      setintV(L->top-1, lj_num2int(d));
      return 1;
    }
#endif
  }  /* else: d is a double in range [0, 1] */
  setnumV(L->top++, d);
  return 1;
}

/* PRNG seed function. */
LJLIB_PUSH(top-2)  /* Upvalue holds userdata with PRNGState. */
LJLIB_CF(math_randomseed)
{
  PRNGState *rs = (PRNGState *)(uddata(udataV(lj_lib_upvalue(L, 1))));
  if (L->base != L->top)
    random_seed(rs, lj_lib_checknum(L, 1));
  else if (!lj_prng_seed_secure(rs))
    lj_err_caller(L, LJ_ERR_PRNGSD);
  return 0;
}

/* -- Lua 5.3+ integer functions ----------------------------------------- */

/* Integers are emulated with integral numbers and 64 bit integer cdata. */

LJLIB_CF(math_type)
{
  cTValue *o = lj_lib_checkany(L, 1);
  int64_t v;
  if (tvisnumber(o) || (LJ_HASFFI && tviscdata(o))) {
    int r = lj_lib_toint64(L, o, &v, 0);
    if (r > 0)
      setstrV(L, L->top-1, lj_str_newlit(L, "integer"));
    else if (r == 0 || !tviscdata(o))
      setstrV(L, L->top-1, lj_str_newlit(L, "float"));
    else
      setnilV(L->top-1);
  } else {
    setnilV(L->top-1);
  }
  return 1;
}

LJLIB_CF(math_tointeger)
{
  cTValue *o = lj_lib_checkany(L, 1);
  int64_t v;
  if (lj_lib_toint64(L, o, &v, 1) > 0) {
    if (tvisnumber(o) && !(LJ_55 && tvismzero(o)))
      copyTV(L, L->top-1, o);  /* Keep the number. It's exact. */
    else
      lj_lib_pushint64(L, v);
  } else {
    setnilV(L->top-1);
  }
  return 1;
}

LJLIB_CF(math_ult)
{
  uint64_t a = (uint64_t)lj_lib_checkint64(L, 1);
  uint64_t b = (uint64_t)lj_lib_checkint64(L, 2);
  setboolV(L->top-1, a < b);
  return 1;
}

/* ------------------------------------------------------------------------ */

#include "lj_libdef.h"

LUALIB_API int luaopen_math(lua_State *L)
{
  PRNGState *rs = (PRNGState *)lua_newuserdata(L, sizeof(PRNGState));
  lj_prng_seed_fixed(rs);
  LJ_LIB_REG(L, LUA_MATHLIBNAME, math);
#if LJ_HASFFI
  lj_lib_pushint64(L, (int64_t)U64x(7fffffff,ffffffff));
  lua_setfield(L, -2, "maxinteger");
  lj_lib_pushint64(L, (int64_t)U64x(80000000,00000000));
  lua_setfield(L, -2, "mininteger");
#else  /* Largest range of exact integers. */
  lua_pushnumber(L, 9007199254740991.0);
  lua_setfield(L, -2, "maxinteger");
  lua_pushnumber(L, -9007199254740991.0);
  lua_setfield(L, -2, "mininteger");
#endif
  return 1;
}

