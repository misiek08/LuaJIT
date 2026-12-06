/*
** Table library.
** Copyright (C) 2005-2026 Mike Pall. See Copyright Notice in luajit.h
**
** Major portions taken verbatim or adapted from the Lua interpreter.
** Copyright (C) 1994-2008 Lua.org, PUC-Rio. See Copyright Notice in lua.h
*/

#define lib_table_c
#define LUA_LIB

#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"

#include "lj_obj.h"
#include "lj_gc.h"
#include "lj_err.h"
#include "lj_buf.h"
#include "lj_tab.h"
#if LJ_55
#if LJ_HASFFI
#include "lj_ctype.h"
#endif
#include "lj_meta.h"
#include "lj_state.h"
#include "lj_strfmt.h"
#include "lj_prng.h"
#endif
#include "lj_ff.h"
#include "lj_lib.h"

/* ------------------------------------------------------------------------ */

#if LJ_55
/* Lua 5.3+ semantics: the table functions respect metamethods and accept
** objects with the needed metamethods. Tables without a metatable are
** accessed raw (fast path).
*/

#define TAB_R	1	/* Read: needs __index. */
#define TAB_W	2	/* Write: needs __newindex. */
#define TAB_L	4	/* Length: needs __len. */

/* Check that a non-table object has the needed metamethods. */
static void tab_checkobj(lua_State *L, int narg, int what)
{
  cTValue *o = L->base + narg-1;
  if (o < L->top
#if LJ_HASFFI
      /* Integers beyond 2^53 are int64_t cdata, but behave like numbers. */
      && !(tviscdata(o) && cdataV(o)->ctypeid == CTID_INT64)
#endif
      ) {
    GCtab *mt = tvisudata(o) ? tabref(udataV(o)->metatable) :
			       tabref(basemt_obj(G(L), o));
    if (mt && (!(what & TAB_R) || lj_meta_fast(L, mt, MM_index)) &&
	(!(what & TAB_W) || lj_meta_fast(L, mt, MM_newindex)) &&
	(!(what & TAB_L) || tvisstr(o) || lj_meta_fast(L, mt, MM_len)))
      return;
  }
  lj_err_argt(L, narg, LUA_TTABLE);
}

/* Check for a table or an object behaving like one.
** Returns the table if it has no metatable, i.e. raw access is ok.
*/
static LJ_AINLINE GCtab *tab_check(lua_State *L, int narg, int what)
{
  cTValue *o = L->base + narg-1;
  if (LJ_LIKELY(o < L->top && tvistab(o)))
    return tabref(tabV(o)->metatable) ? NULL : tabV(o);
  tab_checkobj(L, narg, what);
  return NULL;
}

/* Get length of object, respecting __len (like luaL_len). */
static int64_t tab_len(lua_State *L, int narg)
{
  cTValue *o = L->base + narg-1;
  cTValue *mo;
  int64_t n;
  if (tvistab(o)) {
    mo = lj_meta_fast(L, tabref(tabV(o)->metatable), MM_len);
    if (!mo) return (int64_t)lj_tab_len(tabV(o));
  } else if (tvisstr(o)) {
    return (int64_t)strV(o)->len;
  } else {
    mo = lj_meta_lookup(L, o, MM_len);
    if (tvisnil(mo)) lj_err_optype(L, o, LJ_ERR_OPLEN);
  }
  copyTV(L, L->top, mo);
  copyTV(L, L->top+1, o);
  copyTV(L, L->top+2, o);
  L->top += 3;
  lua_call(L, 2, 1);
  if (lj_lib_toint64(L, L->top-1, &n, 1) != 1)
    lj_err_callermsg(L, "object length is not an integer");
  L->top--;
  return n;
}

/* Get optional integer argument. */
static int64_t tab_optint(lua_State *L, int narg, int64_t def)
{
  cTValue *o = L->base + narg-1;
  return (o < L->top && !tvisnil(o)) ? lj_lib_checkint64(L, narg) : def;
}

#define tab_isint32(i)	((int64_t)(int32_t)(i) == (i))

/* Push o[i], respecting __index (like lua_geti). */
static void tab_geti(lua_State *L, int narg, int64_t i)
{
  cTValue *o = L->base + narg-1;
  if (LJ_LIKELY(tvistab(o) && !tabref(tabV(o)->metatable))) {
    cTValue *v;
    if (LJ_LIKELY(tab_isint32(i))) {
      v = lj_tab_getint(tabV(o), (int32_t)i);
    } else {
      TValue k;
      setnumV(&k, (lua_Number)i);
      v = lj_tab_get(L, tabV(o), &k);
    }
    if (v) copyTV(L, L->top, v); else setnilV(L->top);
    incr_top(L);
  } else {
    lua_pushnumber(L, (lua_Number)i);
    lua_gettable(L, narg);
  }
}

/* Set o[i] to the value on the top and pop it, respecting __newindex. */
static void tab_seti(lua_State *L, int narg, int64_t i)
{
  cTValue *o = L->base + narg-1;
  if (LJ_LIKELY(tvistab(o) && !tabref(tabV(o)->metatable))) {
    GCtab *t = tabV(o);
    TValue *dst;
    if (LJ_LIKELY(tab_isint32(i))) {
      dst = lj_tab_setint(L, t, (int32_t)i);
    } else {
      TValue k;
      setnumV(&k, (lua_Number)i);
      dst = lj_tab_set(L, t, &k);
    }
    copyTV(L, dst, L->top-1);
    lj_gc_barriert(L, t, dst);
    L->top--;
  } else {
    lua_pushnumber(L, (lua_Number)i);
    lua_insert(L, -2);
    lua_settable(L, narg);
  }
}
#endif

#define LJLIB_MODULE_table

LJLIB_LUA(table_foreachi) /*
  function(t, f)
    CHECK_tab(t)
    CHECK_func(f)
    for i=1,#t do
      local r = f(i, t[i])
      if r ~= nil then return r end
    end
  end
*/

LJLIB_LUA(table_foreach) /*
  function(t, f)
    CHECK_tab(t)
    CHECK_func(f)
    for k, v in PAIRS(t) do
      local r = f(k, v)
      if r ~= nil then return r end
    end
  end
*/

LJLIB_LUA(table_getn) /*
  function(t)
    CHECK_tab(t)
    return #t
  end
*/

LJLIB_CF(table_maxn)
{
  GCtab *t = lj_lib_checktab(L, 1);
  TValue *array = tvref(t->array);
  Node *node;
  lua_Number m = 0;
  ptrdiff_t i;
  for (i = (ptrdiff_t)t->asize - 1; i >= 0; i--)
    if (!tvisnil(&array[i])) {
      m = (lua_Number)(int32_t)i;
      break;
    }
  node = noderef(t->node);
  for (i = (ptrdiff_t)t->hmask; i >= 0; i--)
    if (!tvisnil(&node[i].val) && tvisnumber(&node[i].key)) {
      lua_Number n = numberVnum(&node[i].key);
      if (n > m) m = n;
    }
  setnumV(L->top-1, m);
  return 1;
}

LJLIB_CF(table_insert)		LJLIB_REC(.)
{
#if LJ_55
  GCtab *t = tab_check(L, 1, TAB_R|TAB_W|TAB_L);
  int64_t pos, e;
  if (t && L->top == L->base+2) {  /* Fast path: t[#t+1] = v. */
    int32_t i = (int32_t)lj_tab_len(t) + 1;
    TValue *dst = lj_tab_setint(L, t, i);
    copyTV(L, dst, L->top-1);
    lj_gc_barriert(L, t, dst);
    return 0;
  }
  e = t ? (int64_t)lj_tab_len(t) : tab_len(L, 1);
  e = (int64_t)((uint64_t)e + 1);  /* First empty element. */
  switch ((int)(L->top - L->base)) {
  case 2:
    pos = e;
    break;
  case 3:
    pos = lj_lib_checkint64(L, 2);
    if ((uint64_t)pos - 1u >= (uint64_t)e)
      luaL_argerror(L, 2, "position out of bounds");
    if (t && e <= LJ_MAX_ASIZE) {
      int32_t i;
      /* NOBARRIER: This just moves existing elements around. */
      for (i = (int32_t)e; i > pos; i--) {
	/* The set may invalidate the get pointer, so need to do it first! */
	TValue *dst = lj_tab_setint(L, t, i);
	cTValue *src = lj_tab_getint(t, i-1);
	if (src) {
	  copyTV(L, dst, src);
	} else {
	  setnilV(dst);
	}
      }
    } else {
      int64_t i;
      for (i = e; i > pos; i--) {
	tab_geti(L, 1, i-1);
	tab_seti(L, 1, i);
      }
    }
    break;
  default:
    lj_err_caller(L, LJ_ERR_TABINS);
    return 0;  /* unreachable */
  }
  tab_seti(L, 1, pos);  /* Set new value. */
  return 0;
#else
  GCtab *t = lj_lib_checktab(L, 1);
  int32_t n, i = (int32_t)lj_tab_len(t) + 1;
  int nargs = (int)((char *)L->top - (char *)L->base);
  if (nargs != 2*sizeof(TValue)) {
    if (nargs != 3*sizeof(TValue))
      lj_err_caller(L, LJ_ERR_TABINS);
    /* NOBARRIER: This just moves existing elements around. */
    for (n = lj_lib_checkint(L, 2); i > n; i--) {
      /* The set may invalidate the get pointer, so need to do it first! */
      TValue *dst = lj_tab_setint(L, t, i);
      cTValue *src = lj_tab_getint(t, i-1);
      if (src) {
	copyTV(L, dst, src);
      } else {
	setnilV(dst);
      }
    }
    i = n;
  }
  {
    TValue *dst = lj_tab_setint(L, t, i);
    copyTV(L, dst, L->top-1);  /* Set new value. */
    lj_gc_barriert(L, t, dst);
  }
  return 0;
#endif
}

#if LJ_55
LJLIB_CF(table_remove)		LJLIB_REC(.)
{
  GCtab *t = tab_check(L, 1, TAB_R|TAB_W|TAB_L);
  int64_t size = t ? (int64_t)lj_tab_len(t) : tab_len(L, 1);
  int64_t pos = size;
  if (L->base+1 < L->top && !tvisnil(L->base+1)) {
    pos = lj_lib_checkint64(L, 2);
    if (pos != size && (uint64_t)pos - 1u > (uint64_t)size)
      luaL_argerror(L, 2, "position out of bounds");
  }
  if (t && size <= LJ_MAX_ASIZE) {  /* Fast path: raw access. */
    int32_t i = (int32_t)pos;
    cTValue *v = lj_tab_getint(t, i);
    if (v) copyTV(L, L->top, v); else setnilV(L->top);
    incr_top(L);  /* Result: t[pos]. */
    /* NOBARRIER: This just moves existing elements around. */
    for (; i < (int32_t)size; i++) {
      /* The set may invalidate the get pointer, so need to do it first! */
      TValue *dst = lj_tab_setint(L, t, i);
      cTValue *src = lj_tab_getint(t, i+1);
      if (src) {
	copyTV(L, dst, src);
      } else {
	setnilV(dst);
      }
    }
    v = lj_tab_getint(t, i);
    if (v) setnilV((TValue *)v);
  } else {
    tab_geti(L, 1, pos);  /* Result: t[pos]. */
    for (; pos < size; pos++) {
      tab_geti(L, 1, pos+1);
      tab_seti(L, 1, pos);
    }
    lua_pushnil(L);
    tab_seti(L, 1, pos);
  }
  return 1;
}

LJLIB_CF(table_move)
{
  int64_t f = lj_lib_checkint64(L, 2);
  int64_t e = lj_lib_checkint64(L, 3);
  int64_t t = lj_lib_checkint64(L, 4);
  int tt = (L->base+4 < L->top && !tvisnil(L->base+4)) ? 5 : 1;
  GCtab *a1 = tab_check(L, 1, TAB_R);
  GCtab *a2 = tab_check(L, tt, TAB_W);
  if (e >= f) {
    int64_t n, i, maxint = (int64_t)(~(uint64_t)0 >> 1);
    if (!(f > 0 || e < maxint + f))
      luaL_argerror(L, 3, "too many elements to move");
    n = e - f + 1;  /* Number of elements to move. */
    if (!(t <= maxint - n + 1))
      luaL_argerror(L, 4, "destination wrap around");
    if (a1 && a2 && tab_isint32(f) && tab_isint32(e) &&
	tab_isint32(t) && tab_isint32(t+n-1)) {  /* Fast path: raw access. */
      int32_t j, k;
      if (t > e || t <= f || a1 != a2) {
	for (j = (int32_t)f, k = (int32_t)t; ; j++, k++) {
	  /* The set may invalidate the get pointer, so need to do it first! */
	  TValue *dst = lj_tab_setint(L, a2, k);
	  cTValue *src = lj_tab_getint(a1, j);
	  if (src) copyTV(L, dst, src); else setnilV(dst);
	  lj_gc_barriert(L, a2, dst);
	  if (j == (int32_t)e) break;
	}
      } else {
	for (j = (int32_t)e, k = (int32_t)(t+n-1); ; j--, k--) {
	  TValue *dst = lj_tab_setint(L, a2, k);
	  cTValue *src = lj_tab_getint(a1, j);
	  if (src) copyTV(L, dst, src); else setnilV(dst);
	  lj_gc_barriert(L, a2, dst);
	  if (j == (int32_t)f) break;
	}
      }
    } else if (t > e || t <= f || (tt != 1 && !lua_equal(L, 1, tt))) {
      for (i = 0; i < n; i++) {
	tab_geti(L, 1, f+i);
	tab_seti(L, tt, t+i);
      }
    } else {
      for (i = n-1; i >= 0; i--) {
	tab_geti(L, 1, f+i);
	tab_seti(L, tt, t+i);
      }
    }
  }
  lua_pushvalue(L, tt);  /* Return destination table. */
  return 1;
}
#endif

#if !LJ_55
LJLIB_LUA(table_remove) /*
  function(t, pos)
    CHECK_tab(t)
    local len = #t
    if pos == nil then
      if len ~= 0 then
	local old = t[len]
	t[len] = nil
	return old
      end
    else
      CHECK_int(pos)
      if pos >= 1 and pos <= len then
	local old = t[pos]
	for i=pos+1,len do
	  t[i-1] = t[i]
	end
	t[len] = nil
	return old
      end
    end
  end
*/

LJLIB_LUA(table_move) /*
  function(a1, f, e, t, a2)
    CHECK_tab(a1)
    CHECK_int(f)
    CHECK_int(e)
    CHECK_int(t)
    if a2 == nil then a2 = a1 end
    CHECK_tab(a2)
    if e >= f then
      local d = t - f
      if t > e or t <= f or a2 ~= a1 then
	for i=f,e do a2[i+d] = a1[i] end
      else
	for i=e,f,-1 do a2[i+d] = a1[i] end
      end
    end
    return a2
  end
*/
#endif

#if LJ_55
/* Throw error for invalid value o at index i for table.concat(). */
static void tab_concat_err(lua_State *L, cTValue *o, int64_t i)
{
  const char *tn = lj_obj_itypename[o ? itypemap(o) : ~LJ_TNIL];
  if (tab_isint32(i))
    lj_err_callerv(L, LJ_ERR_TABCAT, tn, (int32_t)i);
  lj_err_callermsg(L, lj_strfmt_pushf(L,
    "invalid value (%s) at index %f in table for 'concat'", tn,
    (lua_Number)i));
}

/* Add o[i] to the buffer. */
static void tab_addfield(lua_State *L, luaL_Buffer *b, int64_t i)
{
  tab_geti(L, 1, i);
  if (!(tvisstr(L->top-1) || tvisnumber(L->top-1)))
    tab_concat_err(L, L->top-1, i);
  luaL_addvalue(b);
}
#endif

LJLIB_CF(table_concat)		LJLIB_REC(.)
{
#if LJ_55
  GCtab *t = tab_check(L, 1, TAB_R|TAB_L);
  int64_t i, e = t ? (int64_t)lj_tab_len(t) : tab_len(L, 1);
  GCstr *sep = lj_lib_optstr(L, 2);
  i = tab_optint(L, 3, 1);
  e = tab_optint(L, 4, e);
  if (t && tab_isint32(i) && tab_isint32(e)) {  /* Fast path: raw access. */
    SBuf *sb = lj_buf_tmp_(L);
    SBuf *sbx = lj_buf_puttab(sb, t, sep, (int32_t)i, (int32_t)e);
    if (LJ_UNLIKELY(!sbx)) {  /* Error: bad element type. */
      int32_t idx = (int32_t)(intptr_t)sb->w;
      tab_concat_err(L, lj_tab_getint(t, idx), idx);
    }
    setstrV(L, L->top-1, lj_buf_str(L, sbx));
  } else {
    luaL_Buffer b;
    luaL_buffinit(L, &b);
    for (; i < e; i++) {
      tab_addfield(L, &b, i);
      if (sep) luaL_addlstring(&b, strdata(sep), sep->len);
    }
    if (i == e)  /* Add last value, if interval was not empty. */
      tab_addfield(L, &b, i);
    luaL_pushresult(&b);
  }
  lj_gc_check(L);
  return 1;
#else
  GCtab *t = lj_lib_checktab(L, 1);
  GCstr *sep = lj_lib_optstr(L, 2);
  int32_t i = lj_lib_optint(L, 3, 1);
  int32_t e = (L->base+3 < L->top && !tvisnil(L->base+3)) ?
	      lj_lib_checkint(L, 4) : (int32_t)lj_tab_len(t);
  SBuf *sb = lj_buf_tmp_(L);
  SBuf *sbx = lj_buf_puttab(sb, t, sep, i, e);
  if (LJ_UNLIKELY(!sbx)) {  /* Error: bad element type. */
    int32_t idx = (int32_t)(intptr_t)sb->w;
    cTValue *o = lj_tab_getint(t, idx);
    lj_err_callerv(L, LJ_ERR_TABCAT,
		   lj_obj_itypename[o ? itypemap(o) : ~LJ_TNIL], idx);
  }
  setstrV(L, L->top-1, lj_buf_str(L, sbx));
  lj_gc_check(L);
  return 1;
#endif
}

#if LJ_55
LJLIB_CF(table_unpack)		LJLIB_REC(unpack 1)
{
  GCtab *t = tab_check(L, 1, TAB_R|TAB_L);
  int64_t len = t ? (int64_t)lj_tab_len(t) : tab_len(L, 1);
  int64_t i = tab_optint(L, 2, 1);
  int64_t e = tab_optint(L, 3, len);
  uint64_t nu;
  if (i > e) return 0;  /* Empty range. */
  nu = (uint64_t)e - (uint64_t)i;
  if (nu >= LUAI_MAXCSTACK || !lua_checkstack(L, (int)(nu+1)))
    lj_err_caller(L, LJ_ERR_UNPACK);
  if (t && tab_isint32(i) && tab_isint32(e)) {  /* Fast path: raw access. */
    int32_t j = (int32_t)i;
    for (;;) {
      cTValue *tv = lj_tab_getint(t, j);
      if (tv) {
	copyTV(L, L->top++, tv);
      } else {
	setnilV(L->top++);
      }
      if (j == (int32_t)e) break;
      j++;
    }
  } else {
    for (; i < e; i++) tab_geti(L, 1, i);
    tab_geti(L, 1, e);
  }
  return (int)(nu+1);
}
#endif

/* ------------------------------------------------------------------------ */

#if LJ_55
static void set2(lua_State *L, int64_t i, int64_t j)
{
  tab_seti(L, 1, i);
  tab_seti(L, 1, j);
}
#else
static void set2(lua_State *L, int i, int j)
{
  lua_rawseti(L, 1, i);
  lua_rawseti(L, 1, j);
}
#endif

static int sort_comp(lua_State *L, int a, int b)
{
  if (!lua_isnil(L, 2)) {  /* function? */
    int res;
    lua_pushvalue(L, 2);
    lua_pushvalue(L, a-1);  /* -1 to compensate function */
    lua_pushvalue(L, b-2);  /* -2 to compensate function and `a' */
    lua_call(L, 2, 1);
    res = lua_toboolean(L, -1);
    lua_pop(L, 1);
    return res;
  } else {  /* a < b? */
    return lua_lessthan(L, a, b);
  }
}

#if LJ_55
/* Quicksort with the same comparisons and swaps as Lua 5.5. */
static uint32_t sort_partition(lua_State *L, uint32_t lo, uint32_t up)
{
  uint32_t i = lo, j = up - 1;
  for (;;) {  /* Invariant: a[lo .. i] <= P <= a[j .. up]. */
    while (tab_geti(L, 1, ++i), sort_comp(L, -1, -2)) {
      if (LJ_UNLIKELY(i == up - 1)) lj_err_caller(L, LJ_ERR_TABSORT);
      lua_pop(L, 1);  /* Remove a[i]. */
    }
    while (tab_geti(L, 1, --j), sort_comp(L, -3, -1)) {
      if (LJ_UNLIKELY(j < i)) lj_err_caller(L, LJ_ERR_TABSORT);
      lua_pop(L, 1);  /* Remove a[j]. */
    }
    if (j < i) {  /* No elements out of place? */
      lua_pop(L, 1);  /* Pop a[j]. */
      set2(L, up - 1, i);  /* Swap pivot (a[up - 1]) with a[i]. */
      return i;
    }
    set2(L, i, j);
  }
}

static void auxsort(lua_State *L, uint32_t lo, uint32_t up, uint32_t rnd)
{
  while (lo < up) {  /* Loop for tail recursion. */
    uint32_t p, n;
    tab_geti(L, 1, lo);
    tab_geti(L, 1, up);
    if (sort_comp(L, -1, -2))  /* a[up] < a[lo]? */
      set2(L, lo, up);
    else
      lua_pop(L, 2);
    if (up - lo == 1) return;  /* Only 2 elements. */
    if (up - lo < 100u || rnd == 0) {
      p = (lo + up)/2;
    } else {  /* Randomized pivot in the 2nd-3rd quarters. */
      uint32_t r4 = (up - lo) / 4;
      p = (rnd ^ lo ^ up) % (r4 * 2) + (lo + r4);
    }
    tab_geti(L, 1, p);
    tab_geti(L, 1, lo);
    if (sort_comp(L, -2, -1)) {  /* a[p] < a[lo]? */
      set2(L, p, lo);
    } else {
      lua_pop(L, 1);
      tab_geti(L, 1, up);
      if (sort_comp(L, -1, -2))  /* a[up] < a[p]? */
	set2(L, p, up);
      else
	lua_pop(L, 2);
    }
    if (up - lo == 2) return;  /* Only 3 elements. */
    tab_geti(L, 1, p);  /* Pivot. */
    lua_pushvalue(L, -1);
    tab_geti(L, 1, up - 1);
    set2(L, p, up - 1);
    p = sort_partition(L, lo, up);
    if (p - lo < up - p) {  /* Recurse into the smaller interval. */
      auxsort(L, lo, p - 1, rnd);
      n = p - lo;
      lo = p + 1;
    } else {
      auxsort(L, p + 1, up, rnd);
      n = up - p;
      up = p - 1;
    }
    if ((up - lo) / 128 > n)  /* Partition too imbalanced? */
      rnd = (uint32_t)lj_prng_u64(&G(L)->prng);  /* Randomize pivot. */
  }
}
#else
static void auxsort(lua_State *L, int l, int u)
{
  while (l < u) {  /* for tail recursion */
    int i, j;
    /* sort elements a[l], a[(l+u)/2] and a[u] */
    lua_rawgeti(L, 1, l);
    lua_rawgeti(L, 1, u);
    if (sort_comp(L, -1, -2))  /* a[u] < a[l]? */
      set2(L, l, u);  /* swap a[l] - a[u] */
    else
      lua_pop(L, 2);
    if (u-l == 1) break;  /* only 2 elements */
    i = (l+u)/2;
    lua_rawgeti(L, 1, i);
    lua_rawgeti(L, 1, l);
    if (sort_comp(L, -2, -1)) {  /* a[i]<a[l]? */
      set2(L, i, l);
    } else {
      lua_pop(L, 1);  /* remove a[l] */
      lua_rawgeti(L, 1, u);
      if (sort_comp(L, -1, -2))  /* a[u]<a[i]? */
	set2(L, i, u);
      else
	lua_pop(L, 2);
    }
    if (u-l == 2) break;  /* only 3 elements */
    lua_rawgeti(L, 1, i);  /* Pivot */
    lua_pushvalue(L, -1);
    lua_rawgeti(L, 1, u-1);
    set2(L, i, u-1);
    /* a[l] <= P == a[u-1] <= a[u], only need to sort from l+1 to u-2 */
    i = l; j = u-1;
    for (;;) {  /* invariant: a[l..i] <= P <= a[j..u] */
      /* repeat ++i until a[i] >= P */
      while (lua_rawgeti(L, 1, ++i), sort_comp(L, -1, -2)) {
	if (i>=u) lj_err_caller(L, LJ_ERR_TABSORT);
	lua_pop(L, 1);  /* remove a[i] */
      }
      /* repeat --j until a[j] <= P */
      while (lua_rawgeti(L, 1, --j), sort_comp(L, -3, -1)) {
	if (j<=l) lj_err_caller(L, LJ_ERR_TABSORT);
	lua_pop(L, 1);  /* remove a[j] */
      }
      if (j<i) {
	lua_pop(L, 3);  /* pop pivot, a[i], a[j] */
	break;
      }
      set2(L, i, j);
    }
    lua_rawgeti(L, 1, u-1);
    lua_rawgeti(L, 1, i);
    set2(L, u-1, i);  /* swap pivot (a[u-1]) with a[i] */
    /* a[l..i-1] <= a[i] == P <= a[i+1..u] */
    /* adjust so that smaller half is in [j..i] and larger one in [l..u] */
    if (i-l < u-i) {
      j=l; i=i-1; l=i+2;
    } else {
      j=i+1; i=u; u=j-2;
    }
    auxsort(L, j, i);  /* call recursively the smaller one */
  }  /* repeat the routine for the larger one */
}
#endif

LJLIB_CF(table_sort)
{
#if LJ_55
  GCtab *t = tab_check(L, 1, TAB_R|TAB_W|TAB_L);
  int64_t n = t ? (int64_t)lj_tab_len(t) : tab_len(L, 1);
  if (n > 1) {
    if (n >= 0x7fffffff)
      luaL_argerror(L, 1, "array too big");
    if (L->base+1 < L->top && !tvisnil(L->base+1))
      lj_lib_checkfunc(L, 2);
    lua_settop(L, 2);
    auxsort(L, 1, (uint32_t)n, 0);
  }
  return 0;
#else
  GCtab *t = lj_lib_checktab(L, 1);
  int32_t n = (int32_t)lj_tab_len(t);
  lua_settop(L, 2);
  if (!tvisnil(L->base+1))
    lj_lib_checkfunc(L, 2);
  auxsort(L, 1, n);
  return 0;
#endif
}

LJLIB_PUSH("n")
LJLIB_CF(table_pack)
{
  TValue *array, *base = L->base;
  MSize i, n = (uint32_t)(L->top - base);
  GCtab *t = lj_tab_new(L, n ? n+1 : 0, 1);
  /* NOBARRIER: The table is new (marked white). */
  setintV(lj_tab_setstr(L, t, strV(lj_lib_upvalue(L, 1))), (int32_t)n);
  for (array = tvref(t->array) + 1, i = 0; i < n; i++)
    copyTV(L, &array[i], &base[i]);
  settabV(L, base, t);
  L->top = base+1;
  lj_gc_check(L);
  return 1;
}

LJLIB_CF(table_create)
{
  int32_t a = lj_lib_checkint(L, 1);
  int32_t h = lj_lib_optint(L, 2, 0);
#if LJ_55
  if (a < 0 || a > LJ_MAX_ASIZE) luaL_argerror(L, 1, "out of range");
  if (h < 0 || h > (1 << LJ_MAX_HBITS)) luaL_argerror(L, 2, "out of range");
#else
  if (a < 0 || a > LJ_MAX_ASIZE) lj_err_arg(L, 1, LJ_ERR_IDXRNG);
  if (h < 0 || h > (1 << LJ_MAX_HBITS)) lj_err_arg(L, 2, LJ_ERR_IDXRNG);
#endif
  lua_createtable(L, a, h);
  return 1;
}

LJLIB_NOREG LJLIB_CF(table_new)		LJLIB_REC(.)
{
  int32_t a = lj_lib_checkint(L, 1);
  int32_t h = lj_lib_checkint(L, 2);
  lua_createtable(L, a, h);
  return 1;
}

LJLIB_NOREG LJLIB_CF(table_clear)	LJLIB_REC(.)
{
  lj_tab_clear(lj_lib_checktab(L, 1));
  return 0;
}

static int luaopen_table_new(lua_State *L)
{
  return lj_lib_postreg(L, lj_cf_table_new, FF_table_new, "new");
}

static int luaopen_table_clear(lua_State *L)
{
  return lj_lib_postreg(L, lj_cf_table_clear, FF_table_clear, "clear");
}

/* ------------------------------------------------------------------------ */

#include "lj_libdef.h"

LUALIB_API int luaopen_table(lua_State *L)
{
  LJ_LIB_REG(L, LUA_TABLIBNAME, table);
#if !LJ_55
  lua_getglobal(L, "unpack");
  lua_setfield(L, -2, "unpack");
#endif
  lj_lib_prereg(L, LUA_TABLIBNAME ".new", luaopen_table_new, tabV(L->top-1));
  lj_lib_prereg(L, LUA_TABLIBNAME ".clear", luaopen_table_clear, tabV(L->top-1));
  return 1;
}

