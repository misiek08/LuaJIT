/*
** Metamethod handling.
** Copyright (C) 2005-2026 Mike Pall. See Copyright Notice in luajit.h
**
** Portions taken verbatim or adapted from the Lua interpreter.
** Copyright (C) 1994-2008 Lua.org, PUC-Rio. See Copyright Notice in lua.h
*/

#define lj_meta_c
#define LUA_CORE

#include <math.h>

#include "lj_obj.h"
#include "lj_gc.h"
#include "lj_err.h"
#include "lj_buf.h"
#include "lj_str.h"
#include "lj_tab.h"
#include "lj_meta.h"
#include "lj_frame.h"
#include "lj_bc.h"
#include "lj_vm.h"
#include "lj_strscan.h"
#include "lj_strfmt.h"
#include "lj_lib.h"
#include "lj_func.h"
#include "lj_state.h"
#include "lj_debug.h"
#if LJ_HASFFI
#include "lj_ctype.h"
#include "lj_cdata.h"
#include "lj_carith.h"
#endif

/* -- Metamethod handling ------------------------------------------------- */

/* String interning of metamethod names for fast indexing. */
void lj_meta_init(lua_State *L)
{
#define MMNAME(name)	"__" #name
  const char *metanames = MMDEF(MMNAME);
#undef MMNAME
  global_State *g = G(L);
  const char *p, *q;
  uint32_t mm;
  for (mm = 0, p = metanames; *p; mm++, p = q) {
    GCstr *s;
    for (q = p+2; *q && *q != '_'; q++) ;
    s = lj_str_new(L, p, (size_t)(q-p));
    /* NOBARRIER: g->gcroot[] is a GC root. */
    setgcref(g->gcroot[GCROOT_MMNAME+mm], obj2gco(s));
  }
}

/* Negative caching of a few fast metamethods. See the lj_meta_fast() macro. */
cTValue *lj_meta_cache(GCtab *mt, MMS mm, GCstr *name)
{
  cTValue *mo = lj_tab_getstr(mt, name);
  lj_assertX(mm <= MM_FAST, "bad metamethod %d", mm);
  if (!mo || tvisnil(mo)) {  /* No metamethod? */
    mt->nomm |= (uint8_t)(1u<<mm);  /* Set negative cache flag. */
    return NULL;
  }
  return mo;
}

/* Lookup metamethod for object. */
cTValue *lj_meta_lookup(lua_State *L, cTValue *o, MMS mm)
{
  GCtab *mt;
  if (tvistab(o))
    mt = tabref(tabV(o)->metatable);
  else if (tvisudata(o))
    mt = tabref(udataV(o)->metatable);
#if LJ_55 && LJ_HASFFI
  else if (tviscdata(o) && cdataV(o)->ctypeid == CTID_INT64 &&
	   (mm == MM_index || mm == MM_newindex || mm == MM_len ||
	    mm == MM_call || mm == MM_pairs || mm == MM_ipairs))
    return niltv(L);  /* Integers beyond 2^53 raise the errors of numbers. */
#endif
  else
    mt = tabref(basemt_obj(G(L), o));
  if (mt) {
    cTValue *mo = lj_tab_getstr(mt, mmname_str(G(L), mm));
    if (mo)
      return mo;
  }
  return niltv(L);
}

#if LJ_HASFFI
/* Tailcall from C function. */
int lj_meta_tailcall(lua_State *L, cTValue *tv)
{
  TValue *base = L->base;
  TValue *top = L->top;
  const BCIns *pc = frame_pc(base-1);  /* Preserve old PC from frame. */
  copyTV(L, base-1-LJ_FR2, tv);  /* Replace frame with new object. */
  if (LJ_FR2)
    (top++)->u64 = LJ_CONT_TAILCALL;
  else
    top->u32.lo = LJ_CONT_TAILCALL;
  setframe_pc(top++, pc);
  setframe_gc(top, obj2gco(L), LJ_TTHREAD);  /* Dummy frame object. */
  if (LJ_FR2) top++;
  setframe_ftsz(top, ((char *)(top+1) - (char *)base) + FRAME_CONT);
  L->base = L->top = top+1;
  /*
  ** before:   [old_mo|PC]    [... ...]
  **                         ^base     ^top
  ** after:    [new_mo|itype] [... ...] [NULL|PC] [dummy|delta]
  **                                                           ^base/top
  ** tailcall: [new_mo|PC]    [... ...]
  **                         ^base     ^top
  */
  return 0;
}
#endif

/* Setup call to metamethod to be run by Assembler VM. */
static TValue *mmcall(lua_State *L, ASMFunction cont, cTValue *mo,
		    cTValue *a, cTValue *b)
{
  /*
  **           |-- framesize -> top       top+1       top+2 top+3
  ** before:   [func slots ...]
  ** mm setup: [func slots ...] [cont|?]  [mo|tmtype] [a]   [b]
  ** in asm:   [func slots ...] [cont|PC] [mo|delta]  [a]   [b]
  **           ^-- func base                          ^-- mm base
  ** after mm: [func slots ...]           [result]
  **                ^-- copy to base[PC_RA] --/     for lj_cont_ra
  **                          istruecond + branch   for lj_cont_cond*
  **                                       ignore   for lj_cont_nop
  ** next PC:  [func slots ...]
  */
  TValue *top = L->top;
  if (curr_funcisL(L)) top = curr_topL(L);
  setcont(top++, cont);  /* Assembler VM stores PC in upper word or FR2. */
  if (LJ_FR2) setnilV(top++);
  copyTV(L, top++, mo);  /* Store metamethod and two arguments. */
  if (LJ_FR2) setnilV(top++);
  copyTV(L, top, a);
  copyTV(L, top+1, b);
  return top;  /* Return new base. */
}

/* -- C helpers for some instructions, called from assembler VM ----------- */

/* Helper for TGET*. __index chain and metamethod. */
cTValue *lj_meta_tget(lua_State *L, cTValue *o, cTValue *k)
{
  int loop;
  for (loop = 0; loop < LJ_MAX_IDXCHAIN; loop++) {
    cTValue *mo;
    if (LJ_LIKELY(tvistab(o))) {
      GCtab *t = tabV(o);
      cTValue *tv = lj_tab_get(L, t, k);
      if (!tvisnil(tv) ||
	  !(mo = lj_meta_fast(L, tabref(t->metatable), MM_index)))
	return tv;
    } else if (tvisnil(mo = lj_meta_lookup(L, o, MM_index))) {
      lj_err_optype(L, o, LJ_ERR_OPINDEX);
      return NULL;  /* unreachable */
    }
    if (tvisfunc(mo)) {
      L->top = mmcall(L, lj_cont_ra, mo, o, k);
      return NULL;  /* Trigger metamethod call. */
    }
    o = mo;
  }
  lj_err_msg(L, LJ_ERR_GETLOOP);
  return NULL;  /* unreachable */
}

/* Helper for TSET*. __newindex chain and metamethod. */
TValue *lj_meta_tset(lua_State *L, cTValue *o, cTValue *k)
{
  TValue tmp;
  int loop;
  for (loop = 0; loop < LJ_MAX_IDXCHAIN; loop++) {
    cTValue *mo;
    if (LJ_LIKELY(tvistab(o))) {
      GCtab *t = tabV(o);
      cTValue *tv = lj_tab_get(L, t, k);
      if (LJ_LIKELY(!tvisnil(tv))) {
	t->nomm = 0;  /* Invalidate negative metamethod cache. */
	lj_gc_anybarriert(L, t);
	return (TValue *)tv;
      } else if (!(mo = lj_meta_fast(L, tabref(t->metatable), MM_newindex))) {
	t->nomm = 0;  /* Invalidate negative metamethod cache. */
	lj_gc_anybarriert(L, t);
	if (tv != niltv(L))
	  return (TValue *)tv;
	if (tvisnil(k)) lj_err_msg(L, LJ_ERR_NILIDX);
	else if (tvisint(k)) { setnumV(&tmp, (lua_Number)intV(k)); k = &tmp; }
	else if (tvisnum(k) && tvisnan(k)) lj_err_msg(L, LJ_ERR_NANIDX);
	return lj_tab_newkey(L, t, k);
      }
    } else if (tvisnil(mo = lj_meta_lookup(L, o, MM_newindex))) {
      lj_err_optype(L, o, LJ_ERR_OPINDEX);
      return NULL;  /* unreachable */
    }
    if (tvisfunc(mo)) {
      L->top = mmcall(L, lj_cont_nop, mo, o, k);
      /* L->top+2 = v filled in by caller. */
      return NULL;  /* Trigger metamethod call. */
    }
    copyTV(L, &tmp, mo);
    o = &tmp;
  }
  lj_err_msg(L, LJ_ERR_SETLOOP);
  return NULL;  /* unreachable */
}

static cTValue *str2num(cTValue *o, TValue *n)
{
  if (tvisnum(o))
    return o;
  else if (tvisint(o))
    return (setnumV(n, (lua_Number)intV(o)), n);
  else if (tvisstr(o) && lj_strscan_num(strV(o), n))
    return n;
  else
    return NULL;
}

#if LJ_55
/* Lua 5.5 handles arithmetic on strings with string metamethods. */
static void meta_strarith(lua_State *L, cTValue *rb, cTValue *rc, MMS mm)
{
  if (tvisstr(rb) || tvisstr(rc))
    lj_err_msgv(L, LJ_ERR_BADSTRAR, strdata(mmname_str(G(L), mm)) + 2,
		lj_typename(rb), lj_typename(rc));
}
#endif

/* Helper for arithmetic instructions. Coercion, metamethod. */
#if LJ_55 && LJ_HASFFI
/* Convert an integer string exactly, like Lua 5.5. Beyond 2^53 it's an
** int64_t cdata. This needs a loaded FFI, because luaopen_ffi() might
** reallocate the stack.
*/
static cTValue *meta_strbigint(lua_State *L, cTValue *o, TValue *tmp)
{
  int64_t v;
  if (tvisstr(o) && lj_strscan_int64(strVdata(o), strV(o)->len, &v)) {
    if (v >= -((int64_t)1 << 53) && v <= ((int64_t)1 << 53)) {
      setnumV(tmp, (lua_Number)v);
    } else if (ctype_ctsG(G(L))) {
      GCcdata *cd = lj_cdata_new_(L, CTID_INT64, 8);
      *(int64_t *)cdataptr(cd) = v;
      setcdataV(L, tmp, cd);  /* No GC until mmcall() anchors it. */
    } else {
      return o;
    }
    return tmp;
  }
  return o;
}
#endif

TValue *lj_meta_arith(lua_State *L, TValue *ra, cTValue *rb, cTValue *rc,
		      BCReg op)
{
  MMS mm = bcmode_mm(op);
  TValue tempb, tempc;
  cTValue *b, *c;
#if LJ_55 && LJ_HASFFI
  TValue bigb, bigc;
  rb = meta_strbigint(L, rb, &bigb);
  rc = meta_strbigint(L, rc, &bigc);
#endif
  if ((b = str2num(rb, &tempb)) != NULL &&
      (c = str2num(rc, &tempc)) != NULL) {  /* Try coercion first. */
    setnumV(ra, lj_vm_foldarith(numV(b), numV(c), (int)mm-MM_add));
    return NULL;
  } else {
    cTValue *mo = lj_meta_lookup(L, rb, mm);
    if (tvisnil(mo)) {
      mo = lj_meta_lookup(L, rc, mm);
      if (tvisnil(mo)) {
#if LJ_55
	meta_strarith(L, rb, rc, mm);
#endif
	if (str2num(rb, &tempb) == NULL) rc = rb;
	lj_err_optype(L, rc, LJ_ERR_OPARITH);
	return NULL;  /* unreachable */
      }
    }
    return mmcall(L, lj_cont_ra, mo, rb, rc);
  }
}

#if LJ_55
/* Convert number to int64_t. Lua 5.3+ semantics: must be an exact integer. */
static int64_t meta_num2i64(lua_State *L, cTValue *o)
{
  lua_Number n = numberVnum(o);
  if (!(n >= -9223372036854775808.0 && n < 9223372036854775808.0) ||
      n != lj_vm_floor(n))
    lj_err_nointrep(L, o);
  return (int64_t)n;
}

/* Lua 5.3+ shift semantics. Shift left for sh > 0, right for sh < 0. */
uint64_t lj_meta_shift64(uint64_t x, int64_t sh, int arith)
{
  if (sh == (int64_t)U64x(80000000,00000000))  /* Negated -2^63 wraps. */
    sh = 64;
  if (sh <= -64 || sh >= 64)
    return (arith && sh < 0 && (int64_t)x < 0) ? ~(uint64_t)0 : 0;
  else if (sh >= 0)
    return x << sh;
  else if (arith)
    return (uint64_t)((int64_t)x >> -sh);
  else
    return x >> -sh;
}
#endif

#if LJ_55 && LJ_HASFFI
/* Lua 5.5 integer: number or int64_t cdata (for values beyond 2^53). */
static LJ_AINLINE int meta_isint55(cTValue *o)
{
#if LJ_HASFFI
  return tvisnumber(o) || (tviscdata(o) && cdataV(o)->ctypeid == CTID_INT64);
#else
  return tvisnumber(o);
#endif
}

static int64_t meta_toint55(lua_State *L, cTValue *o)
{
#if LJ_HASFFI
  if (tviscdata(o)) return *(int64_t *)cdataptr(cdataV(o));
#endif
  return meta_num2i64(L, o);
}

/* Store Lua 5.5 integer result. Beyond +-2^53 it's an int64_t cdata.
** Must not reallocate the stack. The FFI is loaded by the math library,
** see lj_lib_pushint64(). Otherwise the result is rounded to a number.
*/
static void meta_setint55(lua_State *L, TValue *o, int64_t i)
{
#if LJ_HASFFI
  if (!(i >= -((int64_t)1 << 53) && i <= ((int64_t)1 << 53)) &&
      ctype_ctsG(G(L))) {
    GCcdata *cd = lj_cdata_new_(L, CTID_INT64, 8);
    *(int64_t *)cdataptr(cd) = i;
    setcdataV(L, o, cd);
    return;
  }
#else
  UNUSED(L);
#endif
  setint64V(o, i);
}
#endif

/* Check whether an operand is a valid bit operator operand. */
static LJ_AINLINE int meta_isbitop(cTValue *o)
{
  return tvisnumber(o) || (LJ_HASFFI && tviscdata(o));
}

/* Helper for bit operators and floor division. Coercion, metamethods. */
TValue *lj_meta_bitop(lua_State *L, TValue *ra, cTValue *rb, cTValue *rc,
		      BCReg op)
{
  MMS mm = bcmode_mm(op);
  cTValue *mo;
  if (op == BC_IDIV) {  /* Floor division. */
    TValue tempb, tempc;
    cTValue *b, *c;
    if ((b = str2num(rb, &tempb)) != NULL &&
	(c = str2num(rc, &tempc)) != NULL) {  /* Try coercion first. */
      setnumV(ra, lj_vm_floor(numV(b) / numV(c)));
      return NULL;
    }
    mo = lj_meta_lookup(L, rb, mm);
    if (tvisnil(mo)) {
      mo = lj_meta_lookup(L, rc, mm);
      if (tvisnil(mo)) {
#if LJ_55
	meta_strarith(L, rb, rc, mm);
#endif
	if (str2num(rb, &tempb) == NULL) rc = rb;
	lj_err_optype(L, rc, LJ_ERR_OPARITH);
	return NULL;  /* unreachable */
      }
    }
    return mmcall(L, lj_cont_ra, mo, rb, rc);
  }
  if (!meta_isbitop(rb) || !meta_isbitop(rc)) {  /* Try metamethods. */
    mo = mm == MM____ ? niltv(L) : lj_meta_lookup(L, rb, mm);
    if (tvisnil(mo) && mm != MM____) mo = lj_meta_lookup(L, rc, mm);
    if (tvisnil(mo)) {
      lj_err_optype(L, meta_isbitop(rb) ? rc : rb, LJ_ERR_OPBIT);
      return NULL;  /* unreachable */
    }
    return mmcall(L, lj_cont_ra, mo, rb, rc);
  }
#if LJ_HASFFI
  {
    CTypeID id = 0, id_ignore = 0;
    uint64_t b, c;
#if LJ_55
    if (meta_isint55(rb) && meta_isint55(rc)) {  /* Lua 5.3+ 64 bit ints. */
      b = (uint64_t)meta_toint55(L, rb);
      c = (uint64_t)meta_toint55(L, rc);
      switch (op) {
      case BC_BNOT: b = ~b; break;
      case BC_BAND: b &= c; break;
      case BC_BOR: b |= c; break;
      case BC_BXOR: b ^= c; break;
      case BC_BSHL: b = lj_meta_shift64(b, (int64_t)c, 0); break;
      case BC_BSHR: b = lj_meta_shift64(b, (int64_t)(0-c), 0); break;
      default:
	lj_assertL(op == BC_BSAR, "bad bytecode op %d", op);
	b = lj_meta_shift64(b, (int64_t)(0-c), 1);
	break;
      }
      meta_setint55(L, ra, (int64_t)b);
      return NULL;
    }
#endif
    b = lj_carith_checkbit64(L, rb, &id);
    c = lj_carith_checkbit64(L, rc, op >= BC_BSHL ? &id_ignore : &id);
    if (id) {
      if (tvisnum(rb)) {
	b = id == CTID_UINT64 ? lj_num2u64(numV(rb)) : (uint64_t)lj_num2i64(numV(rb));
      }
      if (tvisnum(rc)) {
	c = id == CTID_UINT64 ? lj_num2u64(numV(rc)) : (uint64_t)lj_num2i64(numV(rc));
      }
    }
    switch (op) {
    case BC_BNOT: b = ~b; break;
    case BC_BAND: b &= c; break;
    case BC_BOR: b |= c; break;
    case BC_BXOR: b ^= c; break;
    default:
      if (id) {
	b = lj_carith_shift64(b, (int32_t)c, op-BC_BSHL);
      } else if (op == BC_BSHL) {
	b = (uint64_t)((uint32_t)b << ((uint32_t)c & 31));
      } else if (op == BC_BSHR) {
	b = (uint64_t)((uint32_t)b >> ((uint32_t)c & 31));
      } else {
	lj_assertL(op == BC_BSAR, "bad bytecode op %d", op);
	b = (uint64_t)(uint32_t)((int32_t)b >> ((uint32_t)c & 31));
      }
      break;
    }
    if (id) {
      GCcdata *cd = lj_cdata_new_(L, id, 8);
      *(uint64_t *)cdataptr(cd) = b;
      setcdataV(L, ra, cd);
    } else {
      setintV(ra, (int32_t)b);
    }
    return NULL;
  }
#else
  {
#if LJ_55
    uint64_t b = (uint64_t)meta_num2i64(L, rb);
    uint64_t c = (uint64_t)meta_num2i64(L, rc);
    switch (op) {
    case BC_BNOT: b = ~b; break;
    case BC_BAND: b &= c; break;
    case BC_BOR: b |= c; break;
    case BC_BXOR: b ^= c; break;
    case BC_BSHL: b = lj_meta_shift64(b, (int64_t)c, 0); break;
    case BC_BSHR: b = lj_meta_shift64(b, (int64_t)(0-c), 0); break;
    default:
      lj_assertL(op == BC_BSAR, "bad bytecode op %d", op);
      b = lj_meta_shift64(b, (int64_t)(0-c), 1);
      break;
    }
    setint64V(ra, (int64_t)b);
#else
    uint32_t b, c;
    b = tvisint(rb) ? (uint32_t)intV(rb) : (uint32_t)lj_num2bit(numV(rb));
    c = tvisint(rc) ? (uint32_t)intV(rc) : (uint32_t)lj_num2bit(numV(rc));
    switch (op) {
    case BC_BNOT: b = ~b; break;
    case BC_BAND: b &= c; break;
    case BC_BOR: b |= c; break;
    case BC_BXOR: b ^= c; break;
    case BC_BSHL: b <<= (c & 31); break;
    case BC_BSHR: b >>= (c & 31); break;
    case BC_BSAR: b = (uint32_t)((int32_t)b >> (c & 31)); break;
    default:
      lj_assertL(0, "bad bytecode op %d", op);
      break;
    }
    setintV(ra, (int32_t)b);
#endif
    return NULL;
  }
#endif
}

/* Helper for CAT. Coercion, iterative concat, __concat metamethod. */
TValue *lj_meta_cat(lua_State *L, TValue *top, int left)
{
  int fromc = 0;
  if (left < 0) { left = -left; fromc = 1; }
  do {
    if (!(tvisstr(top) || tvisnumber(top) || tvisbuf(top)) ||
	!(tvisstr(top-1) || tvisnumber(top-1) || tvisbuf(top-1))) {
      cTValue *mo = lj_meta_lookup(L, top-1, MM_concat);
      if (tvisnil(mo)) {
	mo = lj_meta_lookup(L, top, MM_concat);
	if (tvisnil(mo)) {
	  if (tvisstr(top-1) || tvisnumber(top-1)) top++;
	  lj_err_optype(L, top-1, LJ_ERR_OPCAT);
	  return NULL;  /* unreachable */
	}
      }
      /* One of the top two elements is not a string, call __cat metamethod:
      **
      ** before:    [...][CAT stack .........................]
      **                                 top-1     top         top+1 top+2
      ** pick two:  [...][CAT stack ...] [o1]      [o2]
      ** setup mm:  [...][CAT stack ...] [cont|?]  [mo|tmtype] [o1]  [o2]
      ** in asm:    [...][CAT stack ...] [cont|PC] [mo|delta]  [o1]  [o2]
      **            ^-- func base                              ^-- mm base
      ** after mm:  [...][CAT stack ...] <--push-- [result]
      ** next step: [...][CAT stack .............]
      */
      copyTV(L, top+2*LJ_FR2+2, top);  /* Carefully ordered stack copies! */
      copyTV(L, top+2*LJ_FR2+1, top-1);
      copyTV(L, top+LJ_FR2, mo);
      setcont(top-1, lj_cont_cat);
      if (LJ_FR2) { setnilV(top); setnilV(top+2); top += 2; }
      return top+1;  /* Trigger metamethod call. */
    } else {
      /* Pick as many strings as possible from the top and concatenate them:
      **
      ** before:    [...][CAT stack ...........................]
      ** pick str:  [...][CAT stack ...] [...... strings ......]
      ** concat:    [...][CAT stack ...] [result]
      ** next step: [...][CAT stack ............]
      */
      TValue *e, *o = top;
      uint64_t tlen = tvisstr(o) ? strV(o)->len :
		      tvisbuf(o) ? sbufxlen(bufV(o)) : STRFMT_MAXBUF_NUM;
      SBuf *sb;
      do {
	o--; tlen += tvisstr(o) ? strV(o)->len :
		     tvisbuf(o) ? sbufxlen(bufV(o)) : STRFMT_MAXBUF_NUM;
      } while (--left > 0 && (tvisstr(o-1) || tvisnumber(o-1)));
      if (tlen >= LJ_MAX_STR) lj_err_msg(L, LJ_ERR_STROV);
      sb = lj_buf_tmp_(L);
      lj_buf_more(sb, (MSize)tlen);
      for (e = top, top = o; o <= e; o++) {
	if (tvisstr(o)) {
	  GCstr *s = strV(o);
	  MSize len = s->len;
	  lj_buf_putmem(sb, strdata(s), len);
	} else if (tvisbuf(o)) {
	  SBufExt *sbx = bufV(o);
	  lj_buf_putmem(sb, sbx->r, sbufxlen(sbx));
	} else if (tvisint(o)) {
	  lj_strfmt_putint(sb, intV(o));
	} else {
	  lj_strfmt_putnumdef(sb, numV(o));
	}
      }
      setstrV(L, top, lj_buf_str(L, sb));
    }
  } while (left >= 1);
  if (LJ_UNLIKELY(G(L)->gc.total >= G(L)->gc.threshold)) {
    if (!fromc) L->top = curr_topL(L);
    lj_gc_step(L);
  }
  return NULL;
}

/* Helper for LEN. __len metamethod. */
TValue * LJ_FASTCALL lj_meta_len(lua_State *L, cTValue *o)
{
  cTValue *mo = lj_meta_lookup(L, o, MM_len);
  if (tvisnil(mo)) {
    if (LJ_52 && tvistab(o))
      tabref(tabV(o)->metatable)->nomm |= (uint8_t)(1u<<MM_len);
    else
      lj_err_optype(L, o, LJ_ERR_OPLEN);
    return NULL;
  }
  return mmcall(L, lj_cont_ra, mo, o, LJ_52 ? o : niltv(L));
}

/* Helper for equality comparisons. __eq metamethod. */
TValue *lj_meta_equal(lua_State *L, GCobj *o1, GCobj *o2, int ne)
{
  /* Field metatable must be at same offset for GCtab and GCudata! */
  cTValue *mo = lj_meta_fast(L, tabref(o1->gch.metatable), MM_eq);
#if LJ_55
  /* Lua 5.3+ use __eq of the 1st or else of the 2nd operand. */
  if (!mo) mo = lj_meta_fast(L, tabref(o2->gch.metatable), MM_eq);
#endif
  if (mo) {
    TValue *top;
    uint32_t it;
#if !LJ_55
    if (tabref(o1->gch.metatable) != tabref(o2->gch.metatable)) {
      cTValue *mo2 = lj_meta_fast(L, tabref(o2->gch.metatable), MM_eq);
      if (mo2 == NULL || !lj_obj_equal(mo, mo2))
	return (TValue *)(intptr_t)ne;
    }
#endif
    top = curr_top(L);
    setcont(top++, ne ? lj_cont_condf : lj_cont_condt);
    if (LJ_FR2) setnilV(top++);
    copyTV(L, top++, mo);
    if (LJ_FR2) setnilV(top++);
    it = ~(uint32_t)o1->gch.gct;
    setgcV(L, top, o1, it);
    setgcV(L, top+1, o2, it);
    return top;  /* Trigger metamethod call. */
  }
  return (TValue *)(intptr_t)ne;
}

#if LJ_HASFFI
TValue * LJ_FASTCALL lj_meta_equal_cd(lua_State *L, BCIns ins)
{
  ASMFunction cont = (bc_op(ins) & 1) ? lj_cont_condf : lj_cont_condt;
  int op = (int)bc_op(ins) & ~1;
  TValue tv;
  cTValue *mo, *o2, *o1 = &L->base[bc_a(ins)];
  cTValue *o1mm = o1;
  if (op == BC_ISEQV) {
    o2 = &L->base[bc_d(ins)];
    if (!tviscdata(o1mm)) o1mm = o2;
  } else if (op == BC_ISEQS) {
    setstrV(L, &tv, gco2str(proto_kgc(curr_proto(L), ~(ptrdiff_t)bc_d(ins))));
    o2 = &tv;
  } else if (op == BC_ISEQN) {
    o2 = &mref(curr_proto(L)->k, cTValue)[bc_d(ins)];
  } else {
    lj_assertL(op == BC_ISEQP, "bad bytecode op %d", op);
    setpriV(&tv, ~bc_d(ins));
    o2 = &tv;
  }
  mo = lj_meta_lookup(L, o1mm, MM_eq);
  if (LJ_LIKELY(!tvisnil(mo)))
    return mmcall(L, cont, mo, o1, o2);
  else
    return (TValue *)(intptr_t)(bc_op(ins) & 1);
}
#endif

/* Helper for ordered comparisons. String compare, __lt/__le metamethods. */
TValue *lj_meta_comp(lua_State *L, cTValue *o1, cTValue *o2, int op)
{
  if (LJ_HASFFI && (tviscdata(o1) || tviscdata(o2))) {
    ASMFunction cont = (op & 1) ? lj_cont_condf : lj_cont_condt;
    MMS mm = (op & 2) ? MM_le : MM_lt;
    cTValue *mo = lj_meta_lookup(L, tviscdata(o1) ? o1 : o2, mm);
    if (LJ_UNLIKELY(tvisnil(mo))) goto err;
    return mmcall(L, cont, mo, o1, o2);
  } else if (LJ_52 || itype(o1) == itype(o2)) {
    /* Never called with two numbers. */
    if (tvisstr(o1) && tvisstr(o2)) {
      int32_t res = lj_str_cmp(strV(o1), strV(o2));
      return (TValue *)(intptr_t)(((op&2) ? res <= 0 : res < 0) ^ (op&1));
    } else {
    trymt:
      while (1) {
	ASMFunction cont = (op & 1) ? lj_cont_condf : lj_cont_condt;
	MMS mm = (op & 2) ? MM_le : MM_lt;
	cTValue *mo = lj_meta_lookup(L, o1, mm);
#if LJ_52
	if (tvisnil(mo) && tvisnil((mo = lj_meta_lookup(L, o2, mm))))
#else
	cTValue *mo2 = lj_meta_lookup(L, o2, mm);
	if (tvisnil(mo) || !lj_obj_equal(mo, mo2))
#endif
	{
	  if ((op & 2) && !LJ_55) {  /* MM_le not found: retry with MM_lt. */
	    cTValue *ot = o1; o1 = o2; o2 = ot;  /* Swap operands. */
	    op ^= 3;  /* Use LT and flip condition. */
	    continue;
	  }
	  goto err;
	}
	return mmcall(L, cont, mo, o1, o2);
      }
    }
  } else if (tvisbool(o1) && tvisbool(o2)) {
    goto trymt;
  } else {
  err:
    lj_err_comp(L, o1, o2);
    return NULL;
  }
}

/* Helper for ISTYPE and ISNUM. Implicit coercion or error. */
/* Lua 5.5: '...' in a function with a named vararg table reads the table. */
static int meta_varargs(lua_State *L)
{
  GCtab *t = tabV(L->base);
  cTValue *o = lj_tab_getstr(t, lj_str_newlit(L, "n"));
  lua_Number nn;
  int32_t i, n;
  if (!o || !tvisnumber(o) || (nn = numberVnum(o)) < 0 ||
      nn > (lua_Number)0x3fffffff || (lua_Number)(n = (int32_t)nn) != nn)
    lj_err_caller(L, LJ_ERR_VARGN);
  lj_state_checkstack(L, (MSize)n);
  for (i = 1; i <= n; i++) {
    cTValue *v = lj_tab_getint(t, i);
    if (v) copyTV(L, L->top++, v); else setnilV(L->top++);
  }
  return n;
}

#if LJ_55
/* Is a for loop value a Lua 5.5 integer? Integral numbers beyond 2^53 and
** -0 are most likely floats, integers beyond 2^53 are int64_t cdata.
*/
static int meta_forint55(lua_State *L, cTValue *o)
{
  if (tvisint(o)) {
    return 1;
  } else if (tvisnum(o)) {
    lua_Number n = numV(o);
    return n >= -9007199254740992.0 && n <= 9007199254740992.0 &&
	   n == lj_vm_floor(n) && !tvismzero(o);
#if LJ_HASFFI
  } else if (tviscdata(o)) {
    int64_t v;
    return lj_lib_cdataint(L, o, &v) != 0;
#endif
  }
  UNUSED(L);
  return 0;
}
#endif

void lj_meta_istype(lua_State *L, BCReg ra, BCReg tp)
{
  L->top = curr_topL(L);
  if (tp == ~LJ_TUPVAL+1) {  /* ISTYPE upval: load function environment. */
    settabV(L, L->base + ra, tabref(curr_func(L)->c.env));
    return;
  }
  if (tp == ~LJ_TTRACE+1) {  /* ISTYPE trace: set function environment. */
    TValue *o = L->base + ra;
    GCfunc *fn = curr_func(L);
    if (!tvistab(o))
      lj_err_msgv(L, LJ_ERR_XENV, lj_typename(o));
    setgcref(fn->c.env, obj2gco(tabV(o)));
    lj_gc_objbarrier(L, fn, tabV(o));
    return;
  }
#if !LJ_55
  if (tp == ~LJ_TTHREAD+1)  /* ISTYPE thread: zero numeric for loop step. */
    lj_err_msg(L, LJ_ERR_FORSTEP0);
#else
  if (tp == ~LJ_TTHREAD+1) {  /* ISTYPE thread: zero or NaN for loop step. */
    TValue *o = L->base + ra - FORL_STEP;  /* Numeric for loop slots. */
    TValue tmp[3];
    lua_Number init, limit;
    if (!(tvisnum(o+FORL_STEP) && tvisnan(o+FORL_STEP)))
      lj_err_msg(L, LJ_ERR_FORSTEP0);
    /* Lua 5.5 counts down for a NaN step: the loop runs once with the
    ** initial value, unless it's less than the limit. Slots that may hold
    ** a constant must not be changed here (see find_kinit() in lj_record.c).
    ** Avoid a NaN index, where possible: not all VMs leave the loop for it.
    */
    copyTV(L, &tmp[0], o); copyTV(L, &tmp[1], o+1); copyTV(L, &tmp[2], o+2);
    lj_meta_for(L, tmp);  /* Check and coerce copies, like BC_FORI. */
    init = numberVnum(&tmp[0]);
    limit = numberVnum(&tmp[1]);
    if (limit != limit && init == init)  /* NaN limit (never a constant). */
      setnumV(o+FORL_STOP, (limit = init));
    if (!(init < limit) && init < HUGE_VAL && limit > -HUGE_VAL)
      setnumV(o+FORL_STEP, -HUGE_VAL);  /* Run once: next index < limit. */
    else
      setnanV(o+FORL_STEP);  /* Negative NaN: skip or NaN index. */
    return;
  }
#endif
#if LJ_55
  if (tp == ~LJ_TTAB+1) {  /* ISTYPE table: NaN for loop limit. */
    TValue *o = L->base + ra - FORL_STOP;  /* Numeric for loop slots. */
    TValue tmp[3];
    copyTV(L, &tmp[0], o); copyTV(L, &tmp[1], o+1); copyTV(L, &tmp[2], o+2);
    lj_meta_for(L, tmp);  /* Check and coerce copies, like BC_FORI. */
    /* Lua 5.5 clips a NaN limit of an integer loop to the minimum integer:
    ** it doesn't run for a positive step and practically never ends for a
    ** negative step. A float loop runs once, because the VMs enter the
    ** loop for a NaN limit, but leave it for a NaN index.
    */
    if (meta_forint55(L, o+FORL_IDX) && meta_forint55(L, o+FORL_STEP))
      setnumV(o+FORL_STOP, numberVnum(&tmp[2]) > 0 ? -HUGE_VAL :
			   -9223372036854775808.0);
    return;
  }
#endif
  if (tp == ~LJ_TPROTO+1) {  /* ISTYPE proto: create named vararg table. */
    TValue *frame = L->base-1, *o;
    GCproto *pt = funcproto(curr_func(L));
    int32_t i, n = 0;
    GCtab *t;
    if (frame_isvarg(frame)) {
      o = frame_prevd(frame) + 1 + pt->numparams;
      n = (int32_t)(frame - LJ_FR2 - o);
      if (n < 0) n = 0;
    }
    t = lj_tab_new(L, (uint32_t)n+1, 1);
    settabV(L, L->base + ra, t);  /* Anchor it first. */
    {  /* The next slot holds the helper for '...'. */
      GCobj *o = gcref(G(L)->gcroot[GCROOT_VARARGS]);
      if (!o) {
	GCfunc *fn = lj_func_newC(L, 0, tabref(L->env));
	fn->c.f = meta_varargs;
	o = obj2gco(fn);
	setgcref(G(L)->gcroot[GCROOT_VARARGS], o);
      }
      setfuncV(L, L->base + ra+1, gco2func(o));
    }
    if (n > 0) {
      o = frame_prevd(frame) + 1 + pt->numparams;
      for (i = 0; i < n; i++)
	copyTV(L, lj_tab_setint(L, t, i+1), o+i);
    }
    setintV(lj_tab_setstr(L, t, lj_str_newlit(L, "n")), n);
    lj_gc_check(L);
    return;
  }
  if (tp == ~LJ_TNIL+1) {  /* ISTYPE nil: to-be-closed variable or global. */
    TValue *o = L->base + ra;
    const BCIns *pc = cframe_pc(cframe_raw(L->cframe));
    /* The saved PC points to the ISTYPE or to the instruction after it. */
    if (!(bc_op(*pc) == BC_ISTYPE && bc_a(*pc) == ra)) pc--;
    if ((bc_op(pc[-1]) == BC_GGET ||
	 (LJ_55 && (bc_op(pc[-1]) == BC_TGETS || bc_op(pc[-1]) == BC_TGETV))) &&
	bc_a(pc[-1]) == ra) {
      /* Initialization of a declared global, which must be undefined. */
      GCproto *pt = funcproto(curr_func(L));
      cTValue *k = L->base + bc_c(pc[-1]);  /* BC_TGETV: key in register. */
      GCstr *name = bc_op(pc[-1]) == BC_TGETV ? (tvisstr(k) ? strV(k) : NULL) :
		    gco2str(proto_kgc(pt, ~(ptrdiff_t)(bc_op(pc[-1]) == BC_GGET ?
					 bc_d(pc[-1]) : bc_c(pc[-1]))));
      lj_err_msgv(L, LJ_ERR_XGDEF, name ? strdata(name) : "?");
    }
    if (!tvisfalse(o)) {
      if (tvisnil(lj_meta_lookup(L, o, MM_close))) {
	const char *name = "?";
	lj_debug_slotname(funcproto(curr_func(L)),
			  cframe_pc(cframe_raw(L->cframe)), ra, &name);
	lj_err_msgv(L, LJ_ERR_XCLOSE, name);
      }
      lj_func_newtbc(L, o);
    }
    return;
  }
  ra++; tp--;
  lj_assertL(LJ_DUALNUM || tp != ~LJ_TNUMX, "bad type for ISTYPE");
  if (LJ_DUALNUM && tp == ~LJ_TNUMX) lj_lib_checkint(L, ra);
  else if (tp == ~LJ_TNUMX+1) lj_lib_checknum(L, ra);
  else if (tp == ~LJ_TSTR) lj_lib_checkstr(L, ra);
  else lj_err_argtype(L, ra, lj_obj_itypename[tp]);
}

/* Helper for calls. __call metamethod. */
void lj_meta_call(lua_State *L, TValue *func, TValue *top)
{
  cTValue *mo = lj_meta_lookup(L, func, MM_call);
  TValue *p, stub;
  if (!tvisfunc(mo)) {
    /* Like Lua 5.3+, resolve a chain of up to 15 __call metamethods. The
    ** VMs only handle one: call a stub, which calls the __call metamethod
    ** of its first argument (mo) with all arguments. See lib_base.c.
    */
    cTValue *o = mo, *bad = func;
    int n = 1;
    while (!tvisnil(o)) {
      if (tvisfunc(o)) {
	GCobj *fn = gcref(G(L)->gcroot[GCROOT_CALLSTUB]);
	if (!fn) break;
	setfuncV(L, &stub, gco2func(fn));
	mo = &stub;
	goto docall;
      }
      bad = o;
      o = lj_meta_lookup(L, o, MM_call);
      if (!tvisnil(o) && ++n > 15)
	lj_err_callchain(L, func);
    }
#if LJ_55
    copyTV(L, func, bad);  /* Report the non-callable object. */
#else
    UNUSED(bad);
#endif
    lj_err_optype_call(L, func);
  }
docall:
  for (p = top; p > func+2*LJ_FR2; p--) copyTV(L, p, p-1);
  if (LJ_FR2) copyTV(L, func+2, func);
  copyTV(L, func, mo);
}

/* Helper for FORI. Coercion. */
#if LJ_55 && LJ_HASFFI
/* Integer for loop with int64 cdata values (bit i of cd set for slot i).
** The VMs loop with numbers, so all loop values must be exact numbers.
** Like Lua 5.5, compute the exact number of iterations and clip the limit.
*/
static void meta_for_int64(lua_State *L, TValue *o, int64_t *v, int cd)
{
  const int64_t B = (int64_t)1 << 53;  /* Exact numbers: -B..B. */
  int64_t init, step, lim;
  uint64_t ustep, n, room;
  ptrdiff_t i;
  for (i = FORL_IDX; i <= FORL_STEP; i += FORL_STEP-FORL_IDX) {
    if (!(cd & (1 << i))) {
      if (!meta_forint55(L, o+i)) return;  /* Float loop: use numbers. */
      v[i] = tvisint(o+i) ? intV(o+i) : (int64_t)numV(o+i);
    }
  }
  init = v[FORL_IDX]; step = v[FORL_STEP];
  if ((cd & (1 << FORL_STOP))) {
    lim = v[FORL_STOP];
  } else {  /* Convert the limit like forlimit() in Lua 5.5. */
    lua_Number d = numberVnum(o+FORL_STOP);
    d = step > 0 ? lj_vm_floor(d) : lj_vm_ceil(d);
    if (d >= 9223372036854775808.0) {
      if (step < 0) goto noloop;
      lim = INT64_MAX;
    } else if (d >= -9223372036854775808.0) {
      lim = (int64_t)d;
    } else {  /* Also NaN. */
      if (step > 0) goto noloop;
      lim = INT64_MIN;
    }
  }
  if (step > 0 ? init > lim : init < lim) goto noloop;
  ustep = step > 0 ? (uint64_t)step : ~(uint64_t)step + 1;
  n = (step > 0 ? (uint64_t)lim - (uint64_t)init :
		  (uint64_t)init - (uint64_t)lim) / ustep;  /* Steps. */
  if (init >= -B && init <= B) {
    if (ustep <= (uint64_t)B) {
      /* Steps to the last value within -B..B. */
      room = (uint64_t)(step > 0 ? B - init : init + B) / ustep;
      if (n < room)
	return;  /* All loop values and the next one are exact. */
      if (room > ((uint64_t)1 << 32)) {
	/* Clip a range that's practically never left, e.g. 1, maxinteger. */
	if ((cd & (1 << FORL_STOP)))
	  setnumV(o+FORL_STOP, (lua_Number)(init + (int64_t)(room-1) * step));
	return;
      }
    }
    if (n == 0 && (cd & (1 << FORL_STEP))) {  /* Run once with a huge step. */
      lua_Number d = numberVnum(o+FORL_STOP);
      if (step > 0 ? d < HUGE_VAL : d > -HUGE_VAL) {
	setnumV(o+FORL_STEP, step > 0 ? HUGE_VAL : -HUGE_VAL);
	return;
      }
    }
  }
  lj_err_msg(L, LJ_ERR_FORBIG);
noloop:  /* Ensure the VM skips the loop. Only change cdata slots. */
  if ((cd & (1 << FORL_IDX)))
    setnumV(o+FORL_IDX, step > 0 ? HUGE_VAL : -HUGE_VAL);
  else if ((cd & (1 << FORL_STOP)))
    setnumV(o+FORL_STOP, step > 0 ? -HUGE_VAL : HUGE_VAL);
}
#endif

void LJ_FASTCALL lj_meta_for(lua_State *L, TValue *o)
{
#if LJ_55
  static const char *const what[3] = { "initial value", "limit", "step" };
  int64_t v[3];
  int cd = 0;
  ptrdiff_t i;
  for (i = 0; i <= 2; i++) {
    if (LJ_HASFFI && tviscdata(o+i) && lj_lib_toint64(L, o+i, &v[i], 0) == 1) {
      setnumV(o+i, (lua_Number)v[i]);  /* Integers beyond 2^53 are cdata. */
      cd |= 1 << i;
    } else if (!lj_strscan_numberobj(o+i)) {
      lj_err_msgv(L, LJ_ERR_FORBAD, what[i], lj_typename(o+i));
    }
  }
  if (tvisint(o+2) ? intV(o+2) == 0 : numV(o+2) == 0)
    lj_err_msg(L, LJ_ERR_FORSTEP0);
#if LJ_HASFFI
  if (cd) meta_for_int64(L, o, v, cd);
#endif
#else
  if (!lj_strscan_numberobj(o)) lj_err_msg(L, LJ_ERR_FORINIT);
  if (!lj_strscan_numberobj(o+1)) lj_err_msg(L, LJ_ERR_FORLIM);
  if (!lj_strscan_numberobj(o+2)) lj_err_msg(L, LJ_ERR_FORSTEP);
#endif
  if (LJ_DUALNUM) {
    /* Ensure all slots are integers or all slots are numbers. */
    int32_t k[3];
    int nint = 0;
    ptrdiff_t i;
    for (i = 0; i <= 2; i++) {
      if (tvisint(o+i)) {
	k[i] = intV(o+i); nint++;
      } else {
	int64_t i64;
	if (lj_num2int_check(numV(o+i), i64, k[i]) &&
	    !(LJ_55 && tvismzero(o+i)))  /* Keep -0 index like Lua 5.5. */
	  nint++;
      }
    }
    if (nint == 3) {  /* Narrow to integers. */
      setintV(o, k[0]);
      setintV(o+1, k[1]);
      setintV(o+2, k[2]);
    } else if (nint != 0) {  /* Widen to numbers. */
      if (tvisint(o)) setnumV(o, (lua_Number)intV(o));
      if (tvisint(o+1)) setnumV(o+1, (lua_Number)intV(o+1));
      if (tvisint(o+2)) setnumV(o+2, (lua_Number)intV(o+2));
    }
  }
}

