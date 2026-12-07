/*
** Base and coroutine library.
** Copyright (C) 2005-2026 Mike Pall. See Copyright Notice in luajit.h
**
** Major portions taken verbatim or adapted from the Lua interpreter.
** Copyright (C) 1994-2011 Lua.org, PUC-Rio. See Copyright Notice in lua.h
*/

#include <stdio.h>

#define lib_base_c
#define LUA_LIB

#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"

#include "lj_obj.h"
#include "lj_gc.h"
#include "lj_err.h"
#include "lj_debug.h"
#include "lj_buf.h"
#include "lj_str.h"
#include "lj_tab.h"
#include "lj_meta.h"
#include "lj_state.h"
#include "lj_func.h"
#include "lj_frame.h"
#if LJ_HASFFI
#include "lj_ctype.h"
#include "lj_cconv.h"
#if LJ_55
#include "lj_carith.h"
#endif
#endif
#include "lj_bc.h"
#include "lj_ff.h"
#include "lj_dispatch.h"
#include "lj_char.h"
#include "lj_strscan.h"
#include "lj_strfmt.h"
#include "lj_lib.h"

/* -- Base library: checks ------------------------------------------------ */

#define LJLIB_MODULE_base

LJLIB_ASM(assert)		LJLIB_REC(.)
{
  lj_lib_checkany(L, 1);
  if (L->top == L->base+1)
    lj_err_caller(L, LJ_ERR_ASSERT);
  else if (tvisstr(L->base+1) || (!LJ_55 && tvisnumber(L->base+1)))
    lj_err_callermsg(L, strdata(lj_lib_checkstr(L, 2)));
#if LJ_55
  L->top = L->base+2;  /* The message is the error object. */
#endif
  lj_err_run(L);
  return FFH_UNREACHABLE;
}

/* ORDER LJ_T */
LJLIB_PUSH("nil")
LJLIB_PUSH("boolean")
LJLIB_PUSH(top-1)  /* boolean */
LJLIB_PUSH("userdata")
LJLIB_PUSH("string")
LJLIB_PUSH("upval")
LJLIB_PUSH("thread")
LJLIB_PUSH("proto")
LJLIB_PUSH("function")
LJLIB_PUSH("trace")
LJLIB_PUSH("cdata")
LJLIB_PUSH("table")
LJLIB_PUSH(top-9)  /* userdata */
LJLIB_PUSH("number")
#if LJ_55
LJLIB_ASM(type)			LJLIB_REC(.)
{
  /* Fallback for cdata. Integers beyond 2^53 are int64_t cdata. */
  TValue *o = lj_lib_checkany(L, 1);
  uint32_t t = itypemap(o);
#if LJ_HASFFI
  if (tviscdata(o) && cdataV(o)->ctypeid == CTID_INT64) t = ~LJ_TNUMX;
#endif
  copyTV(L, L->base-1-LJ_FR2, lj_lib_upvalue(L, (int)t+1));
  return FFH_RES(1);
}
#endif
#if !LJ_55
LJLIB_ASM_(type)		LJLIB_REC(.)
/* Recycle the lj_lib_checkany(L, 1) from assert. */
#endif

/* -- Base library: iterators --------------------------------------------- */

/* This solves a circular dependency problem -- change FF_next_N as needed. */
LJ_STATIC_ASSERT((int)FF_next == FF_next_N);

LJLIB_ASM(next)			LJLIB_REC(.)
{
  lj_lib_checktab(L, 1);
  lj_err_msg(L, LJ_ERR_NEXTIDX);
  return FFH_UNREACHABLE;
}

#if LJ_55
/* Lua 5.3+ ipairs() iterator, which respects metamethods. */
static int ipairs_aux_meta(lua_State *L)
{
  lua_Integer i = luaL_checkinteger(L, 2) + 1;
  lua_pushinteger(L, i);
  lua_gettable(L, 1);
  if (lua_isnil(L, -1)) return 1;
  lua_pushinteger(L, i);
  lua_insert(L, -2);
  return 2;
}
#endif

#if LJ_52 || LJ_HASFFI
static int ffh_pairs(lua_State *L, MMS mm)
{
  TValue *o = lj_lib_checkany(L, 1);
  cTValue *mo = lj_meta_lookup(L, o, mm);
  if ((LJ_52 || tviscdata(o)) && !tvisnil(mo)) {
    L->top = o+1;  /* Only keep one argument. */
    copyTV(L, L->base-1-LJ_FR2, mo);  /* Replace callable. */
    return FFH_TAILCALL;
  } else {
    GCfunc *fn = funcV(lj_lib_upvalue(L, 1));
    if (!tvistab(o)) lj_err_argt(L, 1, LUA_TTABLE);
#if LJ_55
    if (mm == MM_ipairs && tabref(tabV(o)->metatable)) {
      fn = lj_func_newC(L, 0, tabref(fn->c.env));
      fn->c.f = ipairs_aux_meta;
      o = L->base;
    }
#endif
    if (LJ_FR2) { copyTV(L, o-1, o); o--; }
    setfuncV(L, o-1, fn);
    if (mm == MM_pairs) setnilV(o+1); else setintV(o+1, 0);
    return FFH_RES(3);
  }
}
#else
#define ffh_pairs(L, mm)	(lj_lib_checktab(L, 1), FFH_UNREACHABLE)
#endif

LJLIB_PUSH(lastcl)
LJLIB_ASM(pairs)		LJLIB_REC(xpairs 0)
{
  return ffh_pairs(L, MM_pairs);
}

LJLIB_NOREGUV LJLIB_ASM(ipairs_aux)	LJLIB_REC(.)
{
  lj_lib_checktab(L, 1);
  lj_lib_checkint(L, 2);
  return FFH_UNREACHABLE;
}

LJLIB_PUSH(lastcl)
LJLIB_ASM(ipairs)		LJLIB_REC(xpairs 1)
{
  return ffh_pairs(L, MM_ipairs);
}

/* -- Base library: getters and setters ----------------------------------- */

LJLIB_ASM_(getmetatable)	LJLIB_REC(.)
/* Recycle the lj_lib_checkany(L, 1) from assert (or type with LJ_55). */

#if LJ_55
/* Lua 5.5 type error for the metatable argument. */
static void base_checkmt(lua_State *L, int narg)
{
  TValue *o = L->base + narg-1;
  if (!(o < L->top && (tvistab(o) || tvisnil(o))))
    lj_err_argtype(L, narg, "nil or table");
}
#endif

LJLIB_ASM(setmetatable)		LJLIB_REC(.)
{
  GCtab *t = lj_lib_checktab(L, 1);
  GCtab *mt;
#if LJ_55
  base_checkmt(L, 2);
#endif
  mt = lj_lib_checktabornil(L, 2);
  if (!tvisnil(lj_meta_lookup(L, L->base, MM_metatable)))
    lj_err_caller(L, LJ_ERR_PROTMT);
  setgcref(t->metatable, obj2gco(mt));
  if (mt) { lj_gc_objbarriert(L, t, mt); }
  settabV(L, L->base-1-LJ_FR2, t);
  return FFH_RES(1);
}

#if LJ_52
/*
** Lua 5.2 __gc for tables: setmetatable() must mark the table for
** finalization, but the interpreter fast path above doesn't check for that.
** So luaopen_base() turns the builtin into this regular C function. It keeps
** its ffid, i.e. the trace recorder handles it as before.
*/
static int base_setmetatable_cf(lua_State *L)
{
  GCtab *t = lj_lib_checktab(L, 1);
  GCtab *mt;
#if LJ_55
  base_checkmt(L, 2);
#endif
  mt = lj_lib_checktabornil(L, 2);
  if (!tvisnil(lj_meta_lookup(L, L->base, MM_metatable)))
    lj_err_caller(L, LJ_ERR_PROTMT);
  setgcref(t->metatable, obj2gco(mt));
  if (mt) {
    lj_gc_objbarriert(L, t, mt);
    lj_gc_checkfinalizer(G(L), t, mt);
  }
  settabV(L, L->top++, t);
  return 1;
}
#endif

LJLIB_CF(getfenv)		LJLIB_REC(.)
{
  GCfunc *fn;
  cTValue *o = L->base;
  if (!(o < L->top && tvisfunc(o))) {
    int level = lj_lib_optint(L, 1, 1);
    if (level < 0)
      lj_err_arg(L, 1, LJ_ERR_INVLVL);
    o = lj_debug_frame(L, level, &level);
    if (o == NULL)
      lj_err_arg(L, 1, LJ_ERR_INVLVL);
    if (LJ_FR2) o--;
  }
  fn = &gcval(o)->fn;
#if LJ_55
  if (isluafunc(fn)) {  /* Lua 5.2+: the value of the _ENV upvalue. */
    int32_t i = lj_func_envuv(fn);
    if (i >= 0) {
      copyTV(L, L->top++, uvval(&gcref(fn->l.uvptr[i])->uv));
      return 1;
    }
  }
#endif
  settabV(L, L->top++, isluafunc(fn) ? tabref(fn->l.env) : tabref(L->env));
  return 1;
}

LJLIB_CF(setfenv)
{
  GCfunc *fn;
  GCtab *t = lj_lib_checktab(L, 2);
  cTValue *o = L->base;
  if (!(o < L->top && tvisfunc(o))) {
    int level = lj_lib_checkint(L, 1);
    if (level == 0) {
      /* NOBARRIER: A thread (i.e. L) is never black. */
      setgcref(L->env, obj2gco(t));
      return 0;
    }
    if (level < 0)
      lj_err_arg(L, 1, LJ_ERR_INVLVL);
    o = lj_debug_frame(L, level, &level);
    if (o == NULL)
      lj_err_arg(L, 1, LJ_ERR_INVLVL);
    if (LJ_FR2) o--;
  }
  fn = &gcval(o)->fn;
  if (!isluafunc(fn))
    lj_err_caller(L, LJ_ERR_SETFENV);
#if LJ_55
  lj_func_setenv(L, fn, L->base+1, lj_func_envuv(fn));
#endif
  setgcref(fn->l.env, obj2gco(t));
  lj_gc_objbarrier(L, obj2gco(fn), t);
  setfuncV(L, L->top++, fn);
  return 1;
}

LJLIB_ASM(rawget)		LJLIB_REC(.)
{
  lj_lib_checktab(L, 1);
  lj_lib_checkany(L, 2);
  return FFH_UNREACHABLE;
}

LJLIB_CF(rawset)		LJLIB_REC(.)
{
  lj_lib_checktab(L, 1);
  lj_lib_checkany(L, 2);
  L->top = 1+lj_lib_checkany(L, 3);
  lua_rawset(L, 1);
  return 1;
}

LJLIB_CF(rawequal)		LJLIB_REC(.)
{
  cTValue *o1 = lj_lib_checkany(L, 1);
  cTValue *o2 = lj_lib_checkany(L, 2);
#if LJ_55 && LJ_HASFFI
  setboolV(L->top-1, lj_carith_rawequal(o1, o2));  /* Lua 5.3+ integers. */
#else
  setboolV(L->top-1, lj_obj_equal(o1, o2));
#endif
  return 1;
}

LJLIB_CF(rawlen)		LJLIB_REC(.)
{
  cTValue *o = L->base;
  int32_t len;
  if (L->top > o && tvisstr(o))
    len = (int32_t)strV(o)->len;
#if LJ_55
  else if (!(L->top > o && tvistab(o)))
    lj_err_argtype(L, 1, "table or string");
#endif
  else
    len = (int32_t)lj_tab_len(lj_lib_checktab(L, 1));
  setintV(L->top-1, len);
  return 1;
}

LJLIB_CF(unpack)		LJLIB_REC(.)
{
  GCtab *t = lj_lib_checktab(L, 1);
  int32_t n, i = lj_lib_optint(L, 2, 1);
  int32_t e = (L->base+3-1 < L->top && !tvisnil(L->base+3-1)) ?
	      lj_lib_checkint(L, 3) : (int32_t)lj_tab_len(t);
  uint32_t nu;
  if (i > e) return 0;
  nu = (uint32_t)e - (uint32_t)i;
  n = (int32_t)(nu+1);
  if (nu >= LUAI_MAXCSTACK || !lua_checkstack(L, n))
    lj_err_caller(L, LJ_ERR_UNPACK);
  do {
    cTValue *tv = lj_tab_getint(t, i);
    if (tv) {
      copyTV(L, L->top++, tv);
    } else {
      setnilV(L->top++);
    }
    if (i >= e) break;
    i++;
  } while (1);
  return n;
}

LJLIB_CF(select)		LJLIB_REC(.)
{
  int32_t n = (int32_t)(L->top - L->base);
  if (n >= 1 && tvisstr(L->base) && *strVdata(L->base) == '#') {
    setintV(L->top-1, n-1);
    return 1;
  } else {
    int32_t i = lj_lib_checkint(L, 1);
    if (i < 0) i = n + i; else if (i > n) i = n;
    if (i < 1)
      lj_err_arg(L, 1, LJ_ERR_IDXRNG);
    return n - i;
  }
}

/* -- Base library: conversions ------------------------------------------- */

LJLIB_ASM(tonumber)		LJLIB_REC(.)
{
  int32_t base = lj_lib_optint(L, 2, 10);
  if (base == 10) {
    TValue *o = lj_lib_checkany(L, 1);
#if LJ_55 && LJ_HASFFI
    int64_t v;
    if (tvisstr(o) && lj_strscan_int64(strVdata(o), strV(o)->len, &v)) {
      lj_lib_pushint64(L, v);  /* Exact integer, e.g. int64_t cdata. */
      copyTV(L, L->base-1-LJ_FR2, L->top-1);
      return FFH_RES(1);
    }
#endif
    if (lj_strscan_numberobj(o)) {
      copyTV(L, L->base-1-LJ_FR2, o);
      return FFH_RES(1);
    }
#if LJ_HASFFI
    if (tviscdata(o)) {
      CTState *cts = ctype_cts(L);
      CType *ct = lj_ctype_rawref(cts, cdataV(o)->ctypeid);
      if (ctype_isenum(ct->info)) ct = ctype_child(cts, ct);
      if (ctype_isnum(ct->info) || ctype_iscomplex(ct->info)) {
#if LJ_55
	if (cdataV(o)->ctypeid == CTID_INT64 &&  /* Keep inexact integers. */
	    (uint64_t)*(int64_t *)cdataptr(cdataV(o)) + ((uint64_t)1 << 53) >
	    ((uint64_t)1 << 54)) {
	  copyTV(L, L->base-1-LJ_FR2, o);
	  return FFH_RES(1);
	}
#endif
	if (LJ_DUALNUM && ctype_isinteger_or_bool(ct->info) &&
	    ct->size <= 4 && !(ct->size == 4 && (ct->info & CTF_UNSIGNED))) {
	  int32_t i;
	  lj_cconv_ct_tv(cts, ctype_get(cts, CTID_INT32), (uint8_t *)&i, o, 0);
	  setintV(L->base-1-LJ_FR2, i);
	  return FFH_RES(1);
	}
	lj_cconv_ct_tv(cts, ctype_get(cts, CTID_DOUBLE),
		       (uint8_t *)&(L->base-1-LJ_FR2)->n, o, 0);
	return FFH_RES(1);
      }
    }
#endif
  } else {
    const char *p;
    char *ep;
    unsigned int neg = 0;
    unsigned long long ul;
#if LJ_55
    if (!(L->base < L->top && tvisstr(L->base)))
      lj_err_argt(L, 1, LUA_TSTRING);
#endif
    p = strdata(lj_lib_checkstr(L, 1));
    if (base < 2 || base > 36)
      lj_err_arg(L, 2, LJ_ERR_BASERNG);
    while (lj_char_isspace((unsigned char)(*p))) p++;
    if (*p == '-') { p++; neg = 1; } else if (*p == '+') { p++; }
    if (lj_char_isalnum((unsigned char)(*p))) {
      ul = strtoull(p, &ep, base);
      if (p != ep) {
	while (lj_char_isspace((unsigned char)(*ep))) ep++;
	if (*ep == '\0') {
	  if (LJ_DUALNUM && LJ_LIKELY(ul < 0x80000000u+neg)) {
	    if (neg) ul = ~ul+1u;
	    setintV(L->base-1-LJ_FR2, (int32_t)ul);
	  } else {
	    lua_Number n = (lua_Number)ul;
	    if (neg) n = -n;
	    setnumV(L->base-1-LJ_FR2, n);
	  }
	  return FFH_RES(1);
	}
      }
    }
  }
  setnilV(L->base-1-LJ_FR2);
  return FFH_RES(1);
}

LJLIB_ASM(tostring)		LJLIB_REC(.)
{
  TValue *o = lj_lib_checkany(L, 1);
  cTValue *mo;
  L->top = o+1;  /* Only keep one argument. */
  if (!tvisnil(mo = lj_meta_lookup(L, o, MM_tostring))) {
#if LJ_55
    /* Lua 5.5 checks the result and converts numbers. */
    copyTV(L, L->top+1, o);
    copyTV(L, L->top, mo);
    L->top += 2;
    lua_call(L, 1, 1);
    o = L->top-1;
    if (!tvisstr(o)) {
      if (lua_isnumber(L, -1))  /* Numbers and int64_t cdata. */
	setstrV(L, o, lj_strfmt_obj(L, o));
      else
	lj_err_caller(L, LJ_ERR_PRTOSTR);
    }
    copyTV(L, L->base-1-LJ_FR2, o);
    return FFH_RES(1);
#else
    copyTV(L, L->base-1-LJ_FR2, mo);  /* Replace callable. */
    return FFH_TAILCALL;
#endif
  }
  lj_gc_check(L);
  setstrV(L, L->base-1-LJ_FR2, lj_strfmt_obj(L, L->base));
  return FFH_RES(1);
}

/* -- Base library: throw and catch errors -------------------------------- */

LJLIB_CF(error)
{
  int32_t level = lj_lib_optint(L, 2, 1);
  lua_settop(L, 1);
  if ((LJ_55 ? lua_type(L, 1) == LUA_TSTRING : lua_isstring(L, 1)) &&
      level > 0) {
    luaL_where(L, level);
    lua_pushvalue(L, 1);
    lua_concat(L, 2);
  }
  return lua_error(L);
}

LJLIB_ASM(pcall)		LJLIB_REC(.)
{
#if LJ_55
  if (curr_func(L)->c.ffid == FF_xpcall)
    lj_lib_checkfunc(L, 2);  /* Lua 5.5 checks the handler first. */
#endif
  lj_lib_checkany(L, 1);
  lj_lib_checkfunc(L, 2);  /* For xpcall only. */
  return FFH_UNREACHABLE;
}
LJLIB_ASM_(xpcall)		LJLIB_REC(.)

/* -- Base library: load Lua code ----------------------------------------- */

static int load_aux(lua_State *L, int status, int envarg)
{
  if (status == LUA_OK) {
    /*
    ** Set environment table for top-level function.
    ** Don't do this for non-native bytecode, which returns a prototype.
    */
#if LJ_55
    int hasenv = (envarg < 0);  /* Lua 5.2+: env (even nil) sets 1st upvalue. */
    if (hasenv) envarg = -envarg;
    if (hasenv && tvisfunc(L->top-1))
      lj_func_setenv(L, funcV(L->top-1), L->base+envarg-1, 0);
#endif
    if (tvistab(L->base+envarg-1) && tvisfunc(L->top-1)) {
      GCfunc *fn = funcV(L->top-1);
      GCtab *t = tabV(L->base+envarg-1);
      setgcref(fn->c.env, obj2gco(t));
      lj_gc_objbarrier(L, fn, t);
    }
    return 1;
  } else {
    setnilV(L->top-2);
    return 2;
  }
}

LJLIB_CF(loadfile)
{
  GCstr *fname = lj_lib_optstr(L, 1);
  GCstr *mode = lj_lib_optstr(L, 2);
  int status, envarg = (LJ_55 && L->base+2 < L->top) ? -3 : 3;
  lua_settop(L, 3);  /* Ensure env arg exists. */
  status = luaL_loadfilex(L, fname ? strdata(fname) : NULL,
			  mode ? strdata(mode) : NULL);
  return load_aux(L, status, envarg);
}

static const char *reader_func(lua_State *L, void *ud, size_t *size)
{
  UNUSED(ud);
  luaL_checkstack(L, 2, "too many nested functions");
  copyTV(L, L->top++, L->base);
  lua_call(L, 0, 1);  /* Call user-supplied function. */
  L->top--;
  if (tvisnil(L->top)) {
    *size = 0;
    return NULL;
  } else if (tvisstr(L->top) || tvisnumber(L->top)) {
    copyTV(L, L->base+4, L->top);  /* Anchor string in reserved stack slot. */
    return lua_tolstring(L, 5, size);
  } else {
    lj_err_caller(L, LJ_ERR_RDRSTR);
    return NULL;
  }
}

LJLIB_CF(load)
{
  GCstr *name = lj_lib_optstr(L, 2);
  GCstr *mode = lj_lib_optstr(L, 3);
  int status, envarg = (LJ_55 && L->base+3 < L->top) ? -4 : 4;
  if (L->base < L->top &&
      (tvisstr(L->base) || tvisnumber(L->base) || tvisbuf(L->base))) {
    const char *s;
    MSize len;
    if (tvisbuf(L->base)) {
      SBufExt *sbx = bufV(L->base);
      s = sbx->r;
      len = sbufxlen(sbx);
      if (!name) name = &G(L)->strempty;  /* Buffers are not NUL-terminated. */
    } else {
      GCstr *str = lj_lib_checkstr(L, 1);
      s = strdata(str);
      len = str->len;
    }
    lua_settop(L, 4);  /* Ensure env arg exists. */
    status = luaL_loadbufferx(L, s, len, name ? strdata(name) : s,
			      mode ? strdata(mode) : NULL);
  } else {
    lj_lib_checkfunc(L, 1);
    lua_settop(L, 5);  /* Reserve a slot for the string from the reader. */
    status = lua_loadx(L, reader_func, NULL, name ? strdata(name) : "=(load)",
		       mode ? strdata(mode) : NULL);
  }
  return load_aux(L, status, envarg);
}

LJLIB_CF(loadstring)
{
  return lj_cf_load(L);
}

LJLIB_CF(dofile)
{
  GCstr *fname = lj_lib_optstr(L, 1);
  setnilV(L->top);
  L->top = L->base+1;
  if (luaL_loadfile(L, fname ? strdata(fname) : NULL) != LUA_OK)
    lua_error(L);
  lua_call(L, 0, LUA_MULTRET);
  return (int)(L->top - L->base) - 1;
}

/* -- Base library: GC control -------------------------------------------- */

LJLIB_CF(gcinfo)
{
  setintV(L->top++, (int32_t)(G(L)->gc.total >> 10));
  return 1;
}

#if !LJ_55
/* Lua 5.4/5.5 collectgarbage() options. LuaJIT is always incremental. */
static int gc_luaopt(lua_State *L)
{
  global_State *g = G(L);
  const char *s = strVdata(L->base);
  if (!strcmp(s, "incremental") || !strcmp(s, "generational")) {
    setstrV(L, L->top++, lj_str_newlit(L, "incremental"));
    return 1;
  } else if (!strcmp(s, "param")) {
    GCstr *name = lj_lib_checkstr(L, 2);
    int32_t val = lj_lib_optint(L, 3, -1);
    const char *p = strdata(name);
    MSize *pv;
    if (!strcmp(p, "pause")) pv = &g->gc.pause;
    else if (!strcmp(p, "stepmul")) pv = &g->gc.stepmul;
    else if (!strcmp(p, "stepsize") || !strcmp(p, "minormul") ||
	     !strcmp(p, "majorminor") || !strcmp(p, "minormajor")) pv = NULL;
    else lj_err_argv(L, 2, LJ_ERR_INVOPTM, p);
    setintV(L->top++, pv ? (int32_t)*pv : 0);
    if (pv && val >= 0) *pv = (MSize)val;
    return 1;
  }
  return 0;
}
#endif

#if LJ_55
/* Lua 5.4+ options for collectgarbage(), following LUA_GCISRUNNING. */
#define GC55_GEN	10
#define GC55_INC	11
#define GC55_PARAM	12
#endif

LJLIB_CF(collectgarbage)
{
#if LJ_55
  /* LuaJIT has only an incremental GC. But like Lua 5.5, it remembers the
  ** requested mode and the parameters of the generational GC (which have
  ** no effect) and refuses to work from a finalizer.
  */
  global_State *g = G(L);
  int opt = lj_lib_checkopt(L, 1, LUA_GCCOLLECT,  /* ORDER LUA_GC* */
    "\4stop\7restart\7collect\5count\1\377\4step\10setpause\12setstepmul"
    "\1\377\11isrunning\14generational\13incremental\5param");
  int64_t arg = 0;
  MSize *pv = NULL;
  if (opt == GC55_PARAM) {
    int p = lj_lib_checkopt(L, 2, -1,
      "\10minormul\12majorminor\12minormajor\5pause\7stepmul\10stepsize");
    pv = p == 3 ? &g->gc.pause : p == 4 ? &g->gc.stepmul :
	 &g->gc.param55[p < 3 ? p : 3];
    arg = (L->base+2 < L->top && !tvisnil(L->base+2)) ?
	  lj_lib_checkint64(L, 3) : -1;
  } else if (opt == LUA_GCSTEP) {
    if (L->base+1 < L->top && !tvisnil(L->base+1))
      arg = lj_lib_checkint64(L, 2);
  } else if (opt == LUA_GCSETPAUSE || opt == LUA_GCSETSTEPMUL) {
    arg = lj_lib_optint(L, 2, 0);
  }
  if ((g->hookmask & HOOK_GC) &&
      opt != LUA_GCSETPAUSE && opt != LUA_GCSETSTEPMUL) {
    if (opt == GC55_PARAM) setintV(L->top, -1); else setnilV(L->top);
  } else if (opt == GC55_GEN || opt == GC55_INC) {
    setstrV(L, L->top, g->gc.gcmode ? lj_str_newlit(L, "generational") :
				      lj_str_newlit(L, "incremental"));
    g->gc.gcmode = (opt == GC55_GEN);
  } else if (opt == GC55_PARAM) {
    setintV(L->top, (int32_t)*pv);
    if (arg >= 0) *pv = arg > 0x7fffffff ? 0x7fffffff : (MSize)arg;
  } else if (opt == LUA_GCCOUNT) {
    setnumV(L->top, (lua_Number)g->gc.total/1024.0);
  } else {
    int stopped = (g->gc.threshold == LJ_MAX_MEM);
    int32_t data = (int32_t)arg;
    int res;
    if (opt == LUA_GCSTEP)  /* The step size is in bytes, not in KB. */
      data = arg <= 0 ? 0 : arg >= ((int64_t)0x3fffff << 10) ? 0x3fffff :
	     (int32_t)((arg + 1023) >> 10);
    res = lua_gc(L, opt, data);
    if (stopped && (opt == LUA_GCCOLLECT || opt == LUA_GCSTEP))
      g->gc.threshold = LJ_MAX_MEM;  /* Stay stopped. */
    if (opt == LUA_GCSTEP || opt == LUA_GCISRUNNING)
      setboolV(L->top, res);
    else
      setintV(L->top, res);
  }
  L->top++;
  return 1;
#else
  int opt;
  if (L->base < L->top && tvisstr(L->base) && gc_luaopt(L))
    return 1;
  opt = lj_lib_checkopt(L, 1, LUA_GCCOLLECT,  /* ORDER LUA_GC* */
    "\4stop\7restart\7collect\5count\1\377\4step\10setpause\12setstepmul\1\377\11isrunning");
  int32_t data = lj_lib_optint(L, 2, 0);
  if (opt == LUA_GCCOUNT) {
    setnumV(L->top, (lua_Number)G(L)->gc.total/1024.0);
  } else {
    int res = lua_gc(L, opt, data);
    if (opt == LUA_GCSTEP || opt == LUA_GCISRUNNING)
      setboolV(L->top, res);
    else
      setintV(L->top, res);
  }
  L->top++;
  return 1;
#endif
}

/* -- Base library: miscellaneous functions ------------------------------- */

LJLIB_PUSH(top-2)  /* Upvalue holds weak table. */
LJLIB_CF(newproxy)
{
  lua_settop(L, 1);
  lua_newuserdata(L, 0);
  if (lua_toboolean(L, 1) == 0) {  /* newproxy(): without metatable. */
    return 1;
  } else if (lua_isboolean(L, 1)) {  /* newproxy(true): with metatable. */
    lua_newtable(L);
    lua_pushvalue(L, -1);
    lua_pushboolean(L, 1);
    lua_rawset(L, lua_upvalueindex(1));  /* Remember mt in weak table. */
  } else {  /* newproxy(proxy): inherit metatable. */
    int validproxy = 0;
    if (lua_getmetatable(L, 1)) {
      lua_rawget(L, lua_upvalueindex(1));
      validproxy = lua_toboolean(L, -1);
      lua_pop(L, 1);
    }
    if (!validproxy)
      lj_err_arg(L, 1, LJ_ERR_NOPROXY);
    lua_getmetatable(L, 1);
  }
  lua_setmetatable(L, 2);
  return 1;
}

LJLIB_PUSH("tostring")
LJLIB_CF(print)
{
  ptrdiff_t i, nargs = L->top - L->base;
  cTValue *tv = lj_tab_getstr(tabref(L->env), strV(lj_lib_upvalue(L, 1)));
  int shortcut;
  if (tv && !tvisnil(tv)) {
    copyTV(L, L->top++, tv);
  } else {
    setstrV(L, L->top++, strV(lj_lib_upvalue(L, 1)));
    lua_gettable(L, LUA_GLOBALSINDEX);
    tv = L->top-1;
  }
  shortcut = (tvisfunc(tv) && funcV(tv)->c.ffid == FF_tostring) &&
	     !gcrefu(basemt_it(G(L), LJ_TNUMX));
  for (i = 0; i < nargs; i++) {
    cTValue *o = &L->base[i];
    const char *str;
    size_t size;
    MSize len;
    if (shortcut && (str = lj_strfmt_wstrnum(L, o, &len)) != NULL) {
      size = len;
    } else {
      copyTV(L, L->top+1, o);
      copyTV(L, L->top, L->top-1);
      L->top += 2;
      lua_call(L, 1, 1);
      str = lua_tolstring(L, -1, &size);
      if (!str)
	lj_err_caller(L, LJ_ERR_PRTOSTR);
      L->top--;
    }
    if (i)
      putchar('\t');
    fwrite(str, 1, size, stdout);
  }
  putchar('\n');
  return 0;
}

LJLIB_PUSH(0)  /* Upvalue: warnings are on (1) or off (0). */
LJLIB_CF(warn)
{
  TValue *on = lj_lib_upvalue(L, 1);
  int i, n = (int)(L->top - L->base);
  lj_lib_checkstr(L, 1);
  for (i = 2; i <= n; i++)
    lj_lib_checkstr(L, i);
  if (n == 1 && strV(L->base)->len > 0 && *strVdata(L->base) == '@') {
    const char *s = strVdata(L->base);  /* Control message. */
    if (!strcmp(s, "@on"))
      setintV(on, 1);
    else if (!strcmp(s, "@off"))
      setintV(on, 0);
    return 0;
  }
  if (numberVnum(on) != 0) {
    fputs("Lua warning: ", stderr);
    for (i = 0; i < n; i++)
      fwrite(strVdata(L->base+i), 1, strV(L->base+i)->len, stderr);
    fputc('\n', stderr);
    fflush(stderr);
  }
  return 0;
}

LJLIB_PUSH(top-3)
LJLIB_SET(_VERSION)

#include "lj_libdef.h"

/* -- Coroutine library --------------------------------------------------- */

#define LJLIB_MODULE_coroutine

#if LJ_55
#define co_errarg(L)	lj_err_argt(L, 1, LUA_TTHREAD)  /* Lua 5.5 message. */
#else
#define co_errarg(L)	lj_err_arg(L, 1, LJ_ERR_NOCORO)
#endif

LJLIB_CF(coroutine_status)
{
  const char *s;
  lua_State *co;
  if (!(L->top > L->base && tvisthread(L->base)))
    co_errarg(L);
  co = threadV(L->base);
  if (co == L) s = "running";
  else if (co->status == LUA_YIELD) s = "suspended";
  else if (co->status != LUA_OK) s = "dead";
  else if (co->base > tvref(co->stack)+1+LJ_FR2) s = "normal";
  else if (co->top == co->base) s = "dead";
  else s = "suspended";
  lua_pushstring(L, s);
  return 1;
}

LJLIB_CF(coroutine_running)
{
#if LJ_52
  int ismain = lua_pushthread(L);
  setboolV(L->top++, ismain);
  return 2;
#else
  if (lua_pushthread(L))
    setnilV(L->top++);
  return 1;
#endif
}

LJLIB_CF(coroutine_isyieldable)
{
  setboolV(L->top++, cframe_canyield(L->cframe));
  return 1;
}

LJLIB_CF(coroutine_create)
{
  lua_State *L1;
  if (!(L->base < L->top && tvisfunc(L->base)))
    lj_err_argt(L, 1, LUA_TFUNCTION);
  L1 = lua_newthread(L);
  setfuncV(L, L1->top++, funcV(L->base));
  return 1;
}

LJLIB_ASM(coroutine_yield)
{
#if LJ_55
  lj_err_msg(L, L == mainthread(G(L)) ? LJ_ERR_CYIELDM : LJ_ERR_CYIELD);
#endif
  lj_err_caller(L, LJ_ERR_CYIELD);
  return FFH_UNREACHABLE;
}

static int ffh_resume(lua_State *L, lua_State *co, int wrap)
{
  if (co->cframe != NULL || co->status > LUA_YIELD ||
      (co->status == LUA_OK && co->top == co->base)) {
    ErrMsg em = co->cframe ? (LJ_55 ? LJ_ERR_COSUSP : LJ_ERR_CORUN) :
			     LJ_ERR_CODEAD;
    if (wrap) lj_err_caller(L, em);
    setboolV(L->base-1-LJ_FR2, 0);
    setstrV(L, L->base-LJ_FR2, lj_err_str(L, em));
    return FFH_RES(2);
  }
  if (lj_state_cpgrowstack(co, (MSize)(L->top - L->base)) != LUA_OK) {
    cTValue *msg = --co->top;
    lj_err_callermsg(L, strVdata(msg));
  }
  return FFH_RETRY;
}

LJLIB_ASM(coroutine_resume)
{
  if (!(L->top > L->base && tvisthread(L->base)))
    co_errarg(L);
  return ffh_resume(L, threadV(L->base), 0);
}

LJLIB_NOREG LJLIB_ASM(coroutine_wrap_aux)
{
  return ffh_resume(L, threadV(lj_lib_upvalue(L, 1)), 1);
}

/* Inline declarations. */
LJ_ASMF void lj_ff_coroutine_wrap_aux(void);
#if !(LJ_TARGET_MIPS && defined(ljamalg_c))
LJ_FUNCA_NORET void LJ_FASTCALL lj_ffh_coroutine_wrap_err(lua_State *L,
							  lua_State *co);
#endif

/* Close a suspended or dead coroutine. Calls pending __close metamethods.
** The error object is at L->top-1 and may be replaced. Returns the status.
*/
static int co_close(lua_State *L, lua_State *co, int status)
{
  TValue err;
  MSize i, n;
  copyTV(L, &err, L->top-1);
  L->top--;
  n = lj_func_tbcmove(L, co);  /* Anchor the values on our stack. */
  lj_state_checkstack(L, 1);
  copyTV(L, L->top++, &err);
  /* Reset the coroutine to the dead state. */
  lj_func_dropuv(co, tvref(co->stack));
  co->base = co->top = tvref(co->stack)+1+LJ_FR2;
  co->cframe = NULL;
  co->status = LUA_OK;
  for (i = 0; i < n; i++)  /* Highest variable first. */
    status = lj_func_tbccall_err(L, L->top-1-n+i, status);
  copyTV(L, L->top-1-n, L->top-1);
  L->top -= n;
  return status;
}

/* Lua 5.5: close the running coroutine. Calls the pending __close
** metamethods, then unwinds to the resume, skipping all pcall() and C
** frames in between. The resume returns no results or the error.
*/
static int co_closeself(lua_State *L)
{
  MSize i, n;
  int status = LUA_OK;
  void *cf = L->cframe;
  while (cframe_prev(cframe_raw(cf)))  /* Find the bottom C frame. */
    cf = cframe_prev(cframe_raw(cf));
  if (!cframe_canyield(cf))  /* Not resumed, e.g. called via lua_call(). */
    lj_err_msg(L, LJ_ERR_CYIELD);
  n = lj_func_tbcmove(L, L);  /* Highest variable first. */
  lj_func_dropuv(L, tvref(L->stack));
  lj_state_checkstack(L, 1);
  setnilV(L->top++);  /* No error object. */
  for (i = 0; i < n; i++)
    status = lj_func_tbccall_err(L, L->top-1-n+i, status);
  copyTV(L, L->top-1-n, L->top-1);
  L->top -= n;
  lj_err_throw(L, LJ_ERRCLOSE|status);
  return 0;  /* Unreachable. */
}

LJLIB_CF(coroutine_close)
{
  lua_State *co;
  int status;
  if (L->top > L->base && tvisthread(L->base))
    co = threadV(L->base);
  else if (L->top == L->base || tvisnil(L->base))
    co = L;  /* Default is the running coroutine. */
  else
    co_errarg(L);
  status = co->status;
  if (co == mainthread(G(L)))
    lj_err_caller(L, LJ_ERR_COCLOSEM);
  if (co == L)
    return co_closeself(L);
  if (co->cframe != NULL ||
      (status == LUA_OK && co->base > tvref(co->stack)+1+LJ_FR2))
    lj_err_caller(L, LJ_ERR_COCLOSEN);
  if (status > LUA_YIELD) {  /* Dead with error. */
    /* The resume moved the error object just above the top. */
    copyTV(L, L->top, co->top < tvref(co->maxstack) ? co->top : niltv(L));
  } else {
    if (status == LUA_YIELD) status = LUA_OK;
    setnilV(L->top);
  }
  L->top++;
  status = co_close(L, co, status > LUA_YIELD ? status : LUA_OK);
  if (status == LUA_OK) {
    setboolV(L->top-1, 1);
    return 1;
  }
  setboolV(L->top, 0);
  copyTV(L, L->top+1, L->top-1);
  copyTV(L, L->top-1, L->top);
  copyTV(L, L->top, L->top+1);
  L->top++;
  return 2;
}

/* Error handler, called from assembler VM. */
void LJ_FASTCALL lj_ffh_coroutine_wrap_err(lua_State *L, lua_State *co)
{
  co->top--; copyTV(L, L->top, co->top); L->top++;
  if (lj_func_hastbc(co, tvref(co->stack)))  /* Close it, like Lua 5.4. */
    co_close(L, co, LUA_ERRRUN);
  if (tvisstr(L->top-1))
    lj_err_callermsg(L, strVdata(L->top-1));
  else
    lj_err_run(L);
}

/* Forward declaration. */
static void setpc_wrap_aux(lua_State *L, GCfunc *fn);

LJLIB_CF(coroutine_wrap)
{
  GCfunc *fn;
  lj_cf_coroutine_create(L);
  fn = lj_lib_pushcc(L, lj_ffh_coroutine_wrap_aux, FF_coroutine_wrap_aux, 1);
  setpc_wrap_aux(L, fn);
  return 1;
}

#include "lj_libdef.h"

/* Fix the PC of wrap_aux. Really ugly workaround. */
static void setpc_wrap_aux(lua_State *L, GCfunc *fn)
{
  setmref(fn->c.pc, &L2GG(L)->bcff[lj_lib_init_coroutine[1]+2]);
}

/* ------------------------------------------------------------------------ */

static void newproxy_weaktable(lua_State *L)
{
  /* NOBARRIER: The table is new (marked white). */
  GCtab *t = lj_tab_new(L, 0, 1);
  settabV(L, L->top++, t);
  setgcref(t->metatable, obj2gco(t));
  setstrV(L, lj_tab_setstr(L, t, lj_str_newlit(L, "__mode")),
	    lj_str_newlit(L, "kv"));
  t->nomm = (uint8_t)(~(1u<<MM_mode));
}

/* Get the __close metamethod of a value. Upvalue of the stub below. */
static int tbcstub_closemm(lua_State *L)
{
  if (L->top <= L->base) return 0;
  copyTV(L, L->top, lj_meta_lookup(L, L->base, MM_close));
  L->top++;
  return 1;
}

/* Create the Lua stub which calls the __close metamethods of pending
** to-be-closed variables after an error caught by pcall() or xpcall().
** It's entered after its first call. The arguments are the values, lowest
** variable first, plus the message handler of xpcall() or false.
** See err_tbcstub() in lj_err.c.
*/
static void tbcstub_init(lua_State *L, GCtab *env)
{
  static const char src[] =
    "local pcall, xpcall, select, closemm = ...\n"
    "return function(...)\n"
    "  local ok, err = pcall(pcall)\n"  /* Entry after an error. */
    "  local n = select('#', ...)\n"
    "  local h = select(n, ...)\n"
    "  for i = n-1, 1, -1 do\n"
    "    local o = select(i, ...)\n"
    "    local e\n"
    "    if h == false then ok, e = pcall(closemm(o), o, err)\n"
    "    else ok, e = xpcall(closemm(o), h, o, err) end\n"
    "    if not ok then err = e end\n"
    "  end\n"
    "  return false, err\n"
    "end\n";
  if (luaL_loadbuffer(L, src, sizeof(src)-1, "=?") == LUA_OK) {
    copyTV(L, L->top++, lj_tab_getstr(env, lj_str_newlit(L, "pcall")));
    copyTV(L, L->top++, lj_tab_getstr(env, lj_str_newlit(L, "xpcall")));
    copyTV(L, L->top++, lj_tab_getstr(env, lj_str_newlit(L, "select")));
    lua_pushcfunction(L, tbcstub_closemm);
    lua_call(L, 4, 1);
    if (tvisfunc(L->top-1))
      setgcref(G(L)->gcroot[GCROOT_TBCSTUB], obj2gco(funcV(L->top-1)));
  }
  L->top--;
}

/* Get the __call metamethod of a value. Upvalue of the stub below. */
static int callstub_callmm(lua_State *L)
{
  if (L->top <= L->base) return 0;
  copyTV(L, L->top, lj_meta_lookup(L, L->base, MM_call));
  L->top++;
  return 1;
}

/* Create the Lua stub, which calls the __call metamethod of its first
** argument with all arguments. lj_meta_call() uses it for a chain of
** __call metamethods.
*/
static void callstub_init(lua_State *L)
{
  static const char src[] =
    "local callmm = ...\n"
    "return function(o, ...) return callmm(o)(o, ...) end\n";
  if (luaL_loadbuffer(L, src, sizeof(src)-1, "=?") == LUA_OK) {
    lua_pushcfunction(L, callstub_callmm);
    lua_call(L, 1, 1);
    if (tvisfunc(L->top-1))
      setgcref(G(L)->gcroot[GCROOT_CALLSTUB], obj2gco(funcV(L->top-1)));
  }
  L->top--;
}

LUALIB_API int luaopen_base(lua_State *L)
{
  /* NOBARRIER: Table and value are the same. */
  GCtab *env = tabref(L->env);
  settabV(L, lj_tab_setstr(L, env, lj_str_newlit(L, "_G")), env);
  lua_pushliteral(L, LUA_VERSION);  /* top-3. */
  newproxy_weaktable(L);  /* top-2. */
  LJ_LIB_REG(L, "_G", base);
#if LJ_52
  {  /* See base_setmetatable_cf() above. */
    GCfunc *fn = funcV(lj_tab_getstr(env, lj_str_newlit(L, "setmetatable")));
    lj_assertL(fn->c.ffid == FF_setmetatable, "bad setmetatable function");
    setmref(fn->c.pc, &G(L)->bc_cfunc_int);
    fn->c.f = base_setmetatable_cf;
  }
#endif
  LJ_LIB_REG(L, LUA_COLIBNAME, coroutine);
  tbcstub_init(L, env);
  callstub_init(L);
  return 2;
}

