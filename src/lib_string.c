/*
** String library.
** Copyright (C) 2005-2026 Mike Pall. See Copyright Notice in luajit.h
**
** Major portions taken verbatim or adapted from the Lua interpreter.
** Copyright (C) 1994-2008 Lua.org, PUC-Rio. See Copyright Notice in lua.h
*/

#define lib_string_c
#define LUA_LIB

#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"

#include "lj_obj.h"
#include "lj_gc.h"
#include "lj_err.h"
#include "lj_buf.h"
#include "lj_str.h"
#include "lj_tab.h"
#include "lj_meta.h"
#include "lj_state.h"
#include "lj_ff.h"
#include "lj_bcdump.h"
#include "lj_char.h"
#include "lj_strfmt.h"
#include "lj_strscan.h"
#if LJ_HASFFI
#include "lj_ctype.h"
#include "lj_cdata.h"
#include "lj_cconv.h"
#endif
#include "lj_lib.h"

/* ------------------------------------------------------------------------ */

#define LJLIB_MODULE_string

LJLIB_LUA(string_len) /*
  function(s)
    CHECK_str(s)
    return #s
  end
*/

LJLIB_ASM(string_byte)		LJLIB_REC(string_range 0)
{
  GCstr *s = lj_lib_checkstr(L, 1);
  int32_t len = (int32_t)s->len;
  int32_t start = lj_lib_optint(L, 2, 1);
  int32_t stop = lj_lib_optint(L, 3, start);
  int32_t n, i;
  const unsigned char *p;
  if (stop < 0) stop += len+1;
  if (start < 0) start += len+1;
  if (start <= 0) start = 1;
  if (stop > len) stop = len;
  if (start > stop) return FFH_RES(0);  /* Empty interval: return no results. */
  start--;
  n = stop - start;
  if ((uint32_t)n > LUAI_MAXCSTACK)
    lj_err_caller(L, LJ_ERR_STRSLC);
  lj_state_checkstack(L, (MSize)n);
  p = (const unsigned char *)strdata(s) + start;
  for (i = 0; i < n; i++)
    setintV(L->base + i-1-LJ_FR2, p[i]);
  return FFH_RES(n);
}

LJLIB_ASM(string_char)		LJLIB_REC(.)
{
  int i, nargs = (int)(L->top - L->base);
  char *buf = lj_buf_tmp(L, (MSize)nargs);
  for (i = 1; i <= nargs; i++) {
    int32_t k = lj_lib_checkint(L, i);
    if (!checku8(k))
#if LJ_55
      lj_err_arg(L, i, LJ_ERR_VALRNG);
#else
      lj_err_arg(L, i, LJ_ERR_BADVAL);
#endif
    buf[i-1] = (char)k;
  }
  setstrV(L, L->base-1-LJ_FR2, lj_str_new(L, buf, (size_t)nargs));
  return FFH_RES(1);
}

LJLIB_ASM(string_sub)		LJLIB_REC(string_range 1)
{
  lj_lib_checkstr(L, 1);
  lj_lib_checkint(L, 2);
  setintV(L->base+2, lj_lib_optint(L, 3, -1));
  return FFH_RETRY;
}

LJLIB_CF(string_rep)		LJLIB_REC(.)
{
  GCstr *s = lj_lib_checkstr(L, 1);
  int32_t rep = lj_lib_checkint(L, 2);
  GCstr *sep = lj_lib_optstr(L, 3);
  SBuf *sb = lj_buf_tmp_(L);
#if LJ_55
  if (rep > 0 && ((uint64_t)s->len + (sep ? sep->len : 0)) * (uint64_t)rep >
		 LJ_MAX_STR)
    lj_err_caller(L, LJ_ERR_STRREP);
#endif
  if (sep && rep > 1) {
    GCstr *s2 = lj_buf_cat2str(L, sep, s);
    lj_buf_reset(sb);
    lj_buf_putstr(sb, s);
    s = s2;
    rep--;
  }
  sb = lj_buf_putstr_rep(sb, s, rep);
  setstrV(L, L->top-1, lj_buf_str(L, sb));
  lj_gc_check(L);
  return 1;
}

LJLIB_ASM(string_reverse)  LJLIB_REC(string_op IRCALL_lj_buf_putstr_reverse)
{
  lj_lib_checkstr(L, 1);
  return FFH_RETRY;
}
LJLIB_ASM_(string_lower)  LJLIB_REC(string_op IRCALL_lj_buf_putstr_lower)
LJLIB_ASM_(string_upper)  LJLIB_REC(string_op IRCALL_lj_buf_putstr_upper)

/* ------------------------------------------------------------------------ */

static int writer_buf(lua_State *L, const void *p, size_t size, void *sb)
{
  lj_buf_putmem((SBuf *)sb, p, (MSize)size);
  UNUSED(L);
  return 0;
}

LJLIB_CF(string_dump)
{
  GCproto *pt = lj_lib_checkLproto(L, 1, 1);
  uint32_t flags = 0;
  SBuf *sb;
  TValue *o = L->base+1;
  if (o < L->top) {
    if (tvisstr(o)) {
      const char *mode = strVdata(o);
      char c;
      while ((c = *mode++)) {
	if (c == 's') flags |= BCDUMP_F_STRIP;
	if (c == 'd') flags |= BCDUMP_F_DETERMINISTIC;
      }
    } else if (tvistruecond(o)) {
      flags |= BCDUMP_F_STRIP;
    }
  }
  sb = lj_buf_tmp_(L);  /* Assumes lj_bcwrite() doesn't use tmpbuf. */
  L->top = L->base+1;
#if LJ_55
  if (!pt)
    lj_err_arg(L, 1, LJ_ERR_NOLFUNC);
#endif
  if (!pt || lj_bcwrite(L, pt, writer_buf, sb, flags))
    lj_err_caller(L, LJ_ERR_STRDUMP);
  setstrV(L, L->top-1, lj_buf_str(L, sb));
  lj_gc_check(L);
  return 1;
}

/* ------------------------------------------------------------------------ */

/* macro to `unsign' a character */
#define uchar(c)	((unsigned char)(c))

#define CAP_UNFINISHED	(-1)
#define CAP_POSITION	(-2)

typedef struct MatchState {
  const char *src_init;  /* init of source string */
  const char *src_end;  /* end (`\0') of source string */
  const char *p_end;  /* end (`\0') of pattern */
  lua_State *L;
  int level;  /* total number of captures (finished or unfinished) */
  int depth;
  struct {
    const char *init;
    ptrdiff_t len;
  } capture[LUA_MAXCAPTURES];
} MatchState;

#define L_ESC		'%'

/* Throw error for invalid capture index l (1-based). */
static void match_err_capture(MatchState *ms, int l)
{
#if LJ_55
  lj_err_callermsg(ms->L,
		   lj_strfmt_pushf(ms->L, "invalid capture index %%%d", l));
#else
  UNUSED(l);
  lj_err_caller(ms->L, LJ_ERR_STRCAPI);
#endif
}

static int check_capture(MatchState *ms, int l)
{
  l -= '1';
  if (l < 0 || l >= ms->level || ms->capture[l].len == CAP_UNFINISHED)
    match_err_capture(ms, l+1);
  return l;
}

static int capture_to_close(MatchState *ms)
{
  int level = ms->level;
  for (level--; level>=0; level--)
    if (ms->capture[level].len == CAP_UNFINISHED) return level;
  lj_err_caller(ms->L, LJ_ERR_STRPATC);
  return 0;  /* unreachable */
}

static const char *classend(MatchState *ms, const char *p)
{
  switch (*p++) {
  case L_ESC:
    if (p == ms->p_end)
      lj_err_caller(ms->L, LJ_ERR_STRPATE);
    return p+1;
  case '[':
    if (*p == '^') p++;
    do {  /* look for a `]' */
      if (p == ms->p_end)
	lj_err_caller(ms->L, LJ_ERR_STRPATM);
      if (*(p++) == L_ESC && p < ms->p_end)
	p++;  /* skip escapes (e.g. `%]') */
    } while (*p != ']');
    return p+1;
  default:
    return p;
  }
}

static const unsigned char match_class_map[32] = {
  0,LJ_CHAR_ALPHA,0,LJ_CHAR_CNTRL,LJ_CHAR_DIGIT,0,0,LJ_CHAR_GRAPH,0,0,0,0,
  LJ_CHAR_LOWER,0,0,0,LJ_CHAR_PUNCT,0,0,LJ_CHAR_SPACE,0,
  LJ_CHAR_UPPER,0,LJ_CHAR_ALNUM,LJ_CHAR_XDIGIT,0,0,0,0,0,0,0
};

static int match_class(int c, int cl)
{
  if ((cl & 0xc0) == 0x40) {
    int t = match_class_map[(cl&0x1f)];
    if (t) {
      t = lj_char_isa(c, t);
      return (cl & 0x20) ? t : !t;
    }
    if (cl == 'z') return c == 0;
    if (cl == 'Z') return c != 0;
  }
  return (cl == c);
}

static int matchbracketclass(int c, const char *p, const char *ec)
{
  int sig = 1;
  if (*(p+1) == '^') {
    sig = 0;
    p++;  /* skip the `^' */
  }
  while (++p < ec) {
    if (*p == L_ESC) {
      p++;
      if (match_class(c, uchar(*p)))
	return sig;
    }
    else if ((*(p+1) == '-') && (p+2 < ec)) {
      p+=2;
      if (uchar(*(p-2)) <= c && c <= uchar(*p))
	return sig;
    }
    else if (uchar(*p) == c) return sig;
  }
  return !sig;
}

static int singlematch(int c, const char *p, const char *ep)
{
  switch (*p) {
  case '.': return 1;  /* matches any char */
  case L_ESC: return match_class(c, uchar(*(p+1)));
  case '[': return matchbracketclass(c, p, ep-1);
  default:  return (uchar(*p) == c);
  }
}

static const char *match(MatchState *ms, const char *s, const char *p);

static const char *matchbalance(MatchState *ms, const char *s, const char *p)
{
  if (p >= ms->p_end - 1)
#if LJ_55
    lj_err_callermsg(ms->L, "malformed pattern (missing arguments to '%b')");
#else
    lj_err_caller(ms->L, LJ_ERR_STRPATU);
#endif
  if (*s != *p) {
    return NULL;
  } else {
    int b = *p;
    int e = *(p+1);
    int cont = 1;
    while (++s < ms->src_end) {
      if (*s == e) {
	if (--cont == 0) return s+1;
      } else if (*s == b) {
	cont++;
      }
    }
  }
  return NULL;  /* string ends out of balance */
}

static const char *max_expand(MatchState *ms, const char *s,
			      const char *p, const char *ep)
{
  ptrdiff_t i = 0;  /* counts maximum expand for item */
  while ((s+i)<ms->src_end && singlematch(uchar(*(s+i)), p, ep))
    i++;
  /* keeps trying to match with the maximum repetitions */
  while (i>=0) {
    const char *res = match(ms, (s+i), ep+1);
    if (res) return res;
    i--;  /* else didn't match; reduce 1 repetition to try again */
  }
  return NULL;
}

static const char *min_expand(MatchState *ms, const char *s,
			      const char *p, const char *ep)
{
  for (;;) {
    const char *res = match(ms, s, ep+1);
    if (res != NULL)
      return res;
    else if (s<ms->src_end && singlematch(uchar(*s), p, ep))
      s++;  /* try with one more repetition */
    else
      return NULL;
  }
}

static const char *start_capture(MatchState *ms, const char *s,
				 const char *p, int what)
{
  const char *res;
  int level = ms->level;
  if (level >= LUA_MAXCAPTURES) lj_err_caller(ms->L, LJ_ERR_STRCAPN);
  ms->capture[level].init = s;
  ms->capture[level].len = what;
  ms->level = level+1;
  if ((res=match(ms, s, p)) == NULL)  /* match failed? */
    ms->level--;  /* undo capture */
  return res;
}

static const char *end_capture(MatchState *ms, const char *s,
			       const char *p)
{
  int l = capture_to_close(ms);
  const char *res;
  ms->capture[l].len = s - ms->capture[l].init;  /* close capture */
  if ((res = match(ms, s, p)) == NULL)  /* match failed? */
    ms->capture[l].len = CAP_UNFINISHED;  /* undo capture */
  return res;
}

static const char *match_capture(MatchState *ms, const char *s, int l)
{
  size_t len;
  l = check_capture(ms, l);
  len = (size_t)ms->capture[l].len;
  if ((size_t)(ms->src_end-s) >= len &&
      memcmp(ms->capture[l].init, s, len) == 0)
    return s+len;
  else
    return NULL;
}

static const char *match(MatchState *ms, const char *s, const char *p)
{
  if (++ms->depth > LJ_MAX_XLEVEL)
    lj_err_caller(ms->L, LJ_ERR_STRPATX);
  init: /* using goto's to optimize tail recursion */
  if (p == ms->p_end)  /* end of pattern */
    goto done;  /* match succeeded */
  switch (*p) {
  case '(':  /* start capture */
    if (*(p+1) == ')')  /* position capture? */
      s = start_capture(ms, s, p+2, CAP_POSITION);
    else
      s = start_capture(ms, s, p+1, CAP_UNFINISHED);
    break;
  case ')':  /* end capture */
    s = end_capture(ms, s, p+1);
    break;
  case L_ESC:
    switch (*(p+1)) {
    case 'b':  /* balanced string? */
      s = matchbalance(ms, s, p+2);
      if (s == NULL) break;
      p+=4;
      goto init;  /* else s = match(ms, s, p+4); */
    case 'f': {  /* frontier? */
      const char *ep; char previous;
      p += 2;
      if (*p != '[')
	lj_err_caller(ms->L, LJ_ERR_STRPATB);
      ep = classend(ms, p);  /* points to what is next */
      previous = (s == ms->src_init) ? '\0' : *(s-1);
      if (matchbracketclass(uchar(previous), p, ep-1) ||
	 !matchbracketclass(uchar(*s), p, ep-1)) { s = NULL; break; }
      p=ep;
      goto init;  /* else s = match(ms, s, ep); */
      }
    default:
      if (lj_char_isdigit(uchar(*(p+1)))) {  /* capture results (%0-%9)? */
	s = match_capture(ms, s, uchar(*(p+1)));
	if (s == NULL) break;
	p+=2;
	goto init;  /* else s = match(ms, s, p+2) */
      }
      goto dflt;  /* case default */
    }
    break;
  case '$':
    /* is the `$' the last char in pattern? */
    if (p+1 != ms->p_end) goto dflt;
    if (s != ms->src_end) s = NULL;  /* check end of string */
    break;
  default: dflt: {  /* it is a pattern item */
    const char *ep = classend(ms, p);  /* points to what is next */
    int m = s<ms->src_end && singlematch(uchar(*s), p, ep);
    switch (*ep) {
    case '?': {  /* optional */
      const char *res;
      if (m && ((res=match(ms, s+1, ep+1)) != NULL)) {
	s = res;
	break;
      }
      p=ep+1;
      goto init;  /* else s = match(ms, s, ep+1); */
      }
    case '*':  /* 0 or more repetitions */
      s = max_expand(ms, s, p, ep);
      break;
    case '+':  /* 1 or more repetitions */
      s = (m ? max_expand(ms, s+1, p, ep) : NULL);
      break;
    case '-':  /* 0 or more repetitions (minimum) */
      s = min_expand(ms, s, p, ep);
      break;
    default:
      if (m) { s++; p=ep; goto init; }  /* else s = match(ms, s+1, ep); */
      s = NULL;
      break;
    }
    break;
    }
  }
done:
  ms->depth--;
  return s;
}

static void push_onecapture(MatchState *ms, int i, const char *s, const char *e)
{
  if (i >= ms->level) {
    if (i == 0)  /* ms->level == 0, too */
      lua_pushlstring(ms->L, s, (size_t)(e - s));  /* add whole match */
    else
      match_err_capture(ms, i+1);
  } else {
    ptrdiff_t l = ms->capture[i].len;
    if (l == CAP_UNFINISHED) lj_err_caller(ms->L, LJ_ERR_STRCAPU);
    if (l == CAP_POSITION)
      lua_pushinteger(ms->L, ms->capture[i].init - ms->src_init + 1);
    else
      lua_pushlstring(ms->L, ms->capture[i].init, (size_t)l);
  }
}

static int push_captures(MatchState *ms, const char *s, const char *e)
{
  int i;
  int nlevels = (ms->level == 0 && s) ? 1 : ms->level;
  luaL_checkstack(ms->L, nlevels, "too many captures");
  for (i = 0; i < nlevels; i++)
    push_onecapture(ms, i, s, e);
  return nlevels;  /* number of strings pushed */
}

static int str_find_aux(lua_State *L, int find)
{
  GCstr *s = lj_lib_checkstr(L, 1);
  GCstr *p = lj_lib_checkstr(L, 2);
  int32_t start = lj_lib_optint(L, 3, 1);
  MSize st;
  if (start < 0) start += (int32_t)s->len; else start--;
  if (start < 0) start = 0;
  st = (MSize)start;
  if (st > s->len) {
#if LJ_52
    setnilV(L->top-1);
    return 1;
#else
    st = s->len;
#endif
  }
  if (find && ((L->base+3 < L->top && tvistruecond(L->base+3)) ||
	       !lj_str_haspattern(p))) {  /* Search for fixed string. */
    const char *q = lj_str_find(strdata(s)+st, strdata(p), s->len-st, p->len);
    if (q) {
      setintV(L->top-2, (int32_t)(q-strdata(s)) + 1);
      setintV(L->top-1, (int32_t)(q-strdata(s)) + (int32_t)p->len);
      return 2;
    }
  } else {  /* Search for pattern. */
    MatchState ms;
    const char *pstr = strdata(p);
    const char *sstr = strdata(s) + st;
    int anchor = 0;
    if (*pstr == '^') { pstr++; anchor = 1; }
    ms.L = L;
    ms.src_init = strdata(s);
    ms.src_end = strdata(s) + s->len;
    ms.p_end = strdata(p) + p->len;
    do {  /* Loop through string and try to match the pattern. */
      const char *q;
      ms.level = ms.depth = 0;
      q = match(&ms, sstr, pstr);
      if (q) {
	if (find) {
	  setintV(L->top++, (int32_t)(sstr-(strdata(s)-1)));
	  setintV(L->top++, (int32_t)(q-strdata(s)));
	  return push_captures(&ms, NULL, NULL) + 2;
	} else {
	  return push_captures(&ms, sstr, q);
	}
      }
    } while (sstr++ < ms.src_end && !anchor);
  }
  setnilV(L->top-1);  /* Not found. */
  return 1;
}

LJLIB_CF(string_find)		LJLIB_REC(.)
{
  return str_find_aux(L, 1);
}

LJLIB_CF(string_match)
{
  return str_find_aux(L, 0);
}

LJLIB_NOREG LJLIB_CF(string_gmatch_aux)
{
  GCstr *pat = strV(lj_lib_upvalue(L, 2));
  const char *p = strdata(pat);
  GCstr *str = strV(lj_lib_upvalue(L, 1));
  const char *s = strdata(str);
  TValue *tvpos = lj_lib_upvalue(L, 3);
  const char *src = s + tvpos->u32.lo;
  MatchState ms;
  ms.L = L;
  ms.src_init = s;
  ms.src_end = s + str->len;
  ms.p_end = p + pat->len;
  for (; src <= ms.src_end; src++) {
    const char *e;
    ms.level = ms.depth = 0;
#if LJ_55
    /* Skip an empty match right after the previous match (offset+1 in hi). */
    if ((e = match(&ms, src, p)) != NULL &&
	(uint32_t)(e - s) + 1 != tvpos->u32.hi) {
      tvpos->u32.lo = (uint32_t)(e - s);
      tvpos->u32.hi = (uint32_t)(e - s) + 1;
      return push_captures(&ms, src, e);
    }
#else
    if ((e = match(&ms, src, p)) != NULL) {
      int32_t pos = (int32_t)(e - s);
      if (e == src) pos++;  /* Ensure progress for empty match. */
      tvpos->u32.lo = (uint32_t)pos;
      return push_captures(&ms, src, e);
    }
#endif
  }
  return 0;  /* not found */
}

LJLIB_CF(string_gmatch)
{
  GCstr *s = lj_lib_checkstr(L, 1);
#if LJ_55
  int32_t start = lj_lib_optint(L, 3, 1);
  if (start < 0) start += (int32_t)s->len; else start--;
  if (start < 0) start = 0;
  if ((MSize)start > s->len) start = (int32_t)s->len+1;
#else
  UNUSED(s);
#endif
  lj_lib_checkstr(L, 2);
  L->top = L->base+3;
  (L->top-1)->u64 = 0;  /* Start position and end of last match + 1. */
#if LJ_55
  (L->top-1)->u32.lo = (uint32_t)start;
#endif
  lj_lib_pushcc(L, lj_cf_string_gmatch_aux, FF_string_gmatch_aux, 3);
  return 1;
}

static void add_s(MatchState *ms, luaL_Buffer *b, const char *s, const char *e)
{
  size_t l, i;
  const char *news = lua_tolstring(ms->L, 3, &l);
  for (i = 0; i < l; i++) {
    if (news[i] != L_ESC) {
      luaL_addchar(b, news[i]);
    } else {
      i++;  /* skip ESC */
      if (!lj_char_isdigit(uchar(news[i]))) {
#if LJ_55
	if (news[i] != L_ESC)  /* Also catches a trailing '%'. */
	  lj_err_callermsg(ms->L, "invalid use of '%' in replacement string");
#endif
	luaL_addchar(b, news[i]);
      } else if (news[i] == '0') {
	luaL_addlstring(b, s, (size_t)(e - s));
      } else {
	push_onecapture(ms, news[i] - '1', s, e);
	luaL_addvalue(b);  /* add capture to accumulated result */
      }
    }
  }
}

static void add_value(MatchState *ms, luaL_Buffer *b,
		      const char *s, const char *e)
{
  lua_State *L = ms->L;
  switch (lua_type(L, 3)) {
    case LUA_TNUMBER:
    case LUA_TSTRING: {
      add_s(ms, b, s, e);
      return;
    }
    case LUA_TFUNCTION: {
      int n;
      lua_pushvalue(L, 3);
      n = push_captures(ms, s, e);
      lua_call(L, n, 1);
      break;
    }
    case LUA_TTABLE: {
      push_onecapture(ms, 0, s, e);
      lua_gettable(L, 3);
      break;
    }
  }
  if (!lua_toboolean(L, -1)) {  /* nil or false? */
    lua_pop(L, 1);
    lua_pushlstring(L, s, (size_t)(e - s));  /* keep original text */
  } else if (!lua_isstring(L, -1)) {
    lj_err_callerv(L, LJ_ERR_STRGSRV, luaL_typename(L, -1));
  }
  luaL_addvalue(b);  /* add result to accumulator */
}

LJLIB_CF(string_gsub)
{
  size_t srcl, lp;
  const char *src = luaL_checklstring(L, 1, &srcl);
  const char *p = luaL_checklstring(L, 2, &lp);
  int  tr = lua_type(L, 3);
  int max_s = luaL_optint(L, 4, (int)(srcl+1));
  int anchor = (*p == '^') ? (p++, lp--, 1) : 0;
  int n = 0;
#if LJ_55
  const char *lastmatch = NULL;
#endif
  MatchState ms;
  luaL_Buffer b;
  if (!(tr == LUA_TNUMBER || tr == LUA_TSTRING ||
	tr == LUA_TFUNCTION || tr == LUA_TTABLE))
#if LJ_55
    lj_err_argtype(L, 3, "string/function/table");
#else
    lj_err_arg(L, 3, LJ_ERR_NOSFT);
#endif
  luaL_buffinit(L, &b);
  ms.L = L;
  ms.src_init = src;
  ms.src_end = src+srcl;
  ms.p_end = p+lp;
  while (n < max_s) {
    const char *e;
    ms.level = ms.depth = 0;
    e = match(&ms, src, p);
#if LJ_55
    if (e && e != lastmatch) {  /* Skip empty match after previous match. */
      n++;
      add_value(&ms, &b, src, e);
      src = lastmatch = e;
    } else if (src < ms.src_end) {
      luaL_addchar(&b, *src++);
    } else {
      break;
    }
#else
    if (e) {
      n++;
      add_value(&ms, &b, src, e);
    }
    if (e && e>src) /* non empty match? */
      src = e;  /* skip it */
    else if (src < ms.src_end)
      luaL_addchar(&b, *src++);
    else
      break;
#endif
    if (anchor)
      break;
  }
  luaL_addlstring(&b, src, (size_t)(ms.src_end-src));
  luaL_pushresult(&b);
  lua_pushinteger(L, n);  /* number of substitutions */
  return 2;
}

/* ------------------------------------------------------------------------ */

LJLIB_CF(string_format)		LJLIB_REC(.)
{
  int retry = 0;
  SBuf *sb;
  do {
    sb = lj_buf_tmp_(L);
    retry = lj_strfmt_putarg(L, sb, 1, -retry);
  } while (retry > 0);
  setstrV(L, L->top-1, lj_buf_str(L, sb));
  lj_gc_check(L);
  return 1;
}

/* -- Binary packing and unpacking ---------------------------------------- */

/* Note: Lua 5.3+ integers are mapped to doubles if they fit into 53 bits,
** or to int64_t cdata otherwise (or to rounded doubles without the FFI).
*/

#define PACK_MAXINT	16	/* Max. size of a packed integer in bytes. */

/* Max. size of a format, limited by both size_t and int64_t. */
#define PACK_MAXSIZE	(~(size_t)0 >> (sizeof(size_t) < 8 ? 0 : 1))

/* Default max. alignment for '!'. Same as LUAI_MAXALIGN in Lua 5.5. */
typedef struct PackAlign {
  char c;
  union { long double u; void *s; long long l; } u;
} PackAlign;

/* Format options. */
typedef enum PackOpt {
  PACK_INT,	/* Signed integer. */
  PACK_UINT,	/* Unsigned integer. */
  PACK_FLOAT,	/* C float. */
  PACK_NUMBER,	/* Lua number. */
  PACK_DOUBLE,	/* C double. */
  PACK_CHAR,	/* Fixed-length string. */
  PACK_STRING,	/* String with length prefix. */
  PACK_ZSTR,	/* Zero-terminated string. */
  PACK_PADDING,	/* Padding byte. */
  PACK_PADALIGN,	/* Padding for alignment. */
  PACK_NOP	/* No-op (configuration or spaces). */
} PackOpt;

typedef struct PackState {
  lua_State *L;
  int islittle;		/* Little-endian format. */
  uint32_t maxalign;	/* Max. alignment. */
} PackState;

#if LJ_HASFFI
/* Convert integer cdata to the given C type. Returns 0 for other cdata. */
static int strpack_cdataint(lua_State *L, TValue *o, CTypeID did, void *dp)
{
  CTState *cts = ctype_cts(L);
  uint8_t *sp = (uint8_t *)cdataptr(cdataV(o));
  CTypeID sid = cdataV(o)->ctypeid;
  CType *s = ctype_get(cts, sid);
  if (ctype_isref(s->info)) {
    sp = *(uint8_t **)sp;
    sid = ctype_cid(s->info);
  }
  s = ctype_raw(cts, sid);
  if (ctype_isenum(s->info)) s = ctype_child(cts, s);
  if (!ctype_isinteger(s->info)) return 0;
  lj_cconv_ct_ct(cts, ctype_get(cts, did), s, (uint8_t *)dp, sp, 0);
  return 1;
}
#endif

/* Check for an argument with an exact int64_t value (Lua 5.3+ integer). */
static int64_t strpack_checkint(lua_State *L, int narg)
{
  TValue *o = L->base + narg-1;
  if (o < L->top) {
    if (tvisint(o)) {
      return (int64_t)intV(o);
    } else if (tvisnum(o) || (tvisstr(o) && lj_strscan_num(strV(o), o))) {
      lua_Number n = numV(o);
      if (n >= -9223372036854775808.0 && n < 9223372036854775808.0) {
	int64_t i = lj_num2i64(n);
	if ((lua_Number)i == n) return i;
      }
      lj_err_arg(L, narg, LJ_ERR_PACKNOINT);
    }
#if LJ_HASFFI
    else if (tviscdata(o)) {  /* uint64_t keeps its bit pattern, like Lua. */
      int64_t i;
      if (strpack_cdataint(L, o, CTID_INT64, &i)) return i;
    }
#endif
  }
  lj_err_argt(L, narg, LUA_TNUMBER);
  return 0;  /* unreachable */
}

/* Check for a number argument. Integer cdata is accepted, too. */
static lua_Number strpack_checknum(lua_State *L, int narg)
{
#if LJ_HASFFI
  TValue *o = L->base + narg-1;
  double n;
  if (o < L->top && tviscdata(o) &&
      strpack_cdataint(L, o, CTID_DOUBLE, &n))
    return n;
#endif
  return lj_lib_checknum(L, narg);
}

/* Push a Lua 5.3+ integer result. */
static void strpack_pushint(lua_State *L, int64_t i)
{
  if (i >= -((int64_t)1 << 53) && i <= ((int64_t)1 << 53)) {
    setint64V(L->top, i);
  } else {
#if LJ_HASFFI
    GCcdata *cd;
    lj_state_checkstack(L, LUA_MINSTACK);  /* For luaopen_ffi(). */
    ctype_loadffi(L);
    cd = lj_cdata_new_(L, CTID_INT64, 8);
    *(int64_t *)cdataptr(cd) = i;
    setcdataV(L, L->top, cd);
#else
    setnumV(L->top, (lua_Number)i);
#endif
  }
  incr_top(L);
}

/* Push a number result, canonicalizing NaNs. */
static void strpack_pushnum(lua_State *L, lua_Number n)
{
  setnumV(L->top, n);
  if (LJ_UNLIKELY(tvisnan(L->top))) setnanV(L->top);
  incr_top(L);
}

/* Parse an optional size. */
static size_t strpack_size(const char **fmt, size_t def)
{
  const char *p = *fmt;
  if (!lj_char_isdigit((uint8_t)*p)) {
    return def;
  } else {
    size_t a = 0;
    do {
      a = a*10 + (size_t)(*p++ - '0');
    } while (lj_char_isdigit((uint8_t)*p) && a <= (PACK_MAXSIZE - 9)/10);
    *fmt = p;
    return a;
  }
}

/* Parse an optional size for integers. */
static uint32_t strpack_intsize(PackState *ps, const char **fmt, size_t def)
{
  size_t sz = strpack_size(fmt, def);
  if (LJ_UNLIKELY(sz - 1u >= PACK_MAXINT))
    lj_err_callerv(ps->L, LJ_ERR_PACKISZ, (int32_t)sz, PACK_MAXINT);
  return (uint32_t)sz;
}

/* Parse the next format option and return its size. */
static PackOpt strpack_opt(PackState *ps, const char **fmt, size_t *size)
{
  int opt = *((*fmt)++);
  *size = 0;
  switch (opt) {
  case 'b': *size = sizeof(char); return PACK_INT;
  case 'B': *size = sizeof(char); return PACK_UINT;
  case 'h': *size = sizeof(short); return PACK_INT;
  case 'H': *size = sizeof(short); return PACK_UINT;
  case 'l': *size = sizeof(long); return PACK_INT;
  case 'L': *size = sizeof(long); return PACK_UINT;
  case 'j': *size = sizeof(int64_t); return PACK_INT;
  case 'J': *size = sizeof(int64_t); return PACK_UINT;
  case 'T': *size = sizeof(size_t); return PACK_UINT;
  case 'f': *size = sizeof(float); return PACK_FLOAT;
  case 'n': *size = sizeof(lua_Number); return PACK_NUMBER;
  case 'd': *size = sizeof(double); return PACK_DOUBLE;
  case 'i': *size = strpack_intsize(ps, fmt, sizeof(int)); return PACK_INT;
  case 'I': *size = strpack_intsize(ps, fmt, sizeof(int)); return PACK_UINT;
  case 's':
    *size = strpack_intsize(ps, fmt, sizeof(size_t));
    return PACK_STRING;
  case 'c':
    *size = strpack_size(fmt, ~(size_t)0);
    if (LJ_UNLIKELY(*size == ~(size_t)0))
      lj_err_caller(ps->L, LJ_ERR_PACKCSZ);
    return PACK_CHAR;
  case 'z': return PACK_ZSTR;
  case 'x': *size = 1; return PACK_PADDING;
  case 'X': return PACK_PADALIGN;
  case ' ': break;
  case '<': ps->islittle = 1; break;
  case '>': ps->islittle = 0; break;
  case '=': ps->islittle = LJ_LE; break;
  case '!':
    ps->maxalign = strpack_intsize(ps, fmt, offsetof(PackAlign, u));
    break;
  default: lj_err_callerv(ps->L, LJ_ERR_PACKOPT, opt);
  }
  return PACK_NOP;
}

/* Parse the next format option and return its size and alignment padding. */
static PackOpt strpack_details(PackState *ps, size_t totalsize,
			       const char **fmt, size_t *psize,
			       uint32_t *ntoalign)
{
  PackOpt opt = strpack_opt(ps, fmt, psize);
  size_t align = *psize;  /* Alignment usually follows size. */
  if (opt == PACK_PADALIGN) {  /* 'X' gets alignment from following option. */
    if (**fmt == '\0' || strpack_opt(ps, fmt, &align) == PACK_CHAR ||
	align == 0)
      lj_err_arg(ps->L, 1, LJ_ERR_PACKXOPT);
  }
  if (align <= 1 || opt == PACK_CHAR) {  /* No alignment needed? */
    *ntoalign = 0;
  } else {
    if (align > ps->maxalign) align = ps->maxalign;
    if (LJ_UNLIKELY((align & (align-1)) != 0))  /* Not a power of 2? */
      lj_err_arg(ps->L, 1, LJ_ERR_PACKALGN);
    *ntoalign = (uint32_t)((align - (totalsize & (align-1))) & (align-1));
  }
  return opt;
}

/* Pack an integer with the given size. Sign-extend if larger than 8 bytes. */
static void strpack_int(SBuf *sb, uint64_t n, int islittle, uint32_t size,
			int neg)
{
  char *w = lj_buf_more(sb, size);
  uint32_t i;
  w[islittle ? 0 : size-1] = (char)(n & 0xff);
  for (i = 1; i < size; i++) {
    n >>= 8;
    w[islittle ? i : size-1-i] = (char)(n & 0xff);
  }
  if (neg && size > 8) {
    for (i = 8; i < size; i++)
      w[islittle ? i : size-1-i] = (char)0xff;
  }
  sb->w = w + size;
}

/* Copy bytes, swapping them if the endianness differs from the native one. */
static void strpack_copy(char *dst, const char *src, uint32_t size,
			 int islittle)
{
  if (islittle == LJ_LE) {
    memcpy(dst, src, size);
  } else {
    dst += size-1;
    while (size-- != 0) *(dst--) = *(src++);
  }
}

LJLIB_CF(string_pack)
{
  const char *fmt = strdata(lj_lib_checkstr(L, 1));
  SBuf *sb = lj_buf_tmp_(L);
  size_t totalsize = 0;  /* Always equal to sbuflen(sb). */
  int arg = 1;
  PackState ps;
  ps.L = L;
  ps.islittle = LJ_LE;
  ps.maxalign = 1;
  setnilV(L->top++);  /* Missing argument is reported as nil, like Lua. */
  while (*fmt != '\0') {
    uint32_t ntoalign;
    size_t size;
    PackOpt opt = strpack_details(&ps, totalsize, &fmt, &size, &ntoalign);
    if (size > LJ_MAX_STR - totalsize ||
	ntoalign > LJ_MAX_STR - totalsize - size)
      lj_err_arg(L, arg, LJ_ERR_PACKLONG);
    totalsize += ntoalign + size;
    if (ntoalign) {
      char *w = lj_buf_more(sb, ntoalign);
      memset(w, 0, ntoalign);
      sb->w = w + ntoalign;
    }
    arg++;
    switch (opt) {
    case PACK_INT: {
      int64_t n = strpack_checkint(L, arg);
      if (size < 8) {
	int64_t lim = (int64_t)1 << (size*8 - 1);
	if (!(-lim <= n && n < lim))
	  lj_err_arg(L, arg, LJ_ERR_PACKIOV);
      }
      strpack_int(sb, (uint64_t)n, ps.islittle, (uint32_t)size, n < 0);
      break;
      }
    case PACK_UINT: {
      int64_t n = strpack_checkint(L, arg);
      if (size < 8 && !((uint64_t)n < ((uint64_t)1 << (size*8))))
	lj_err_arg(L, arg, LJ_ERR_PACKUOV);
      strpack_int(sb, (uint64_t)n, ps.islittle, (uint32_t)size, 0);
      break;
      }
    case PACK_FLOAT: {
      float f = (float)strpack_checknum(L, arg);
      char *w = lj_buf_more(sb, sizeof(f));
      strpack_copy(w, (const char *)&f, sizeof(f), ps.islittle);
      sb->w = w + sizeof(f);
      break;
      }
    case PACK_NUMBER:
    case PACK_DOUBLE: {
      double d = (double)strpack_checknum(L, arg);
      char *w = lj_buf_more(sb, sizeof(d));
      strpack_copy(w, (const char *)&d, sizeof(d), ps.islittle);
      sb->w = w + sizeof(d);
      break;
      }
    case PACK_CHAR: {
      GCstr *s = lj_lib_checkstr(L, arg);
      char *w;
      if (s->len > size)
	lj_err_arg(L, arg, LJ_ERR_PACKSLEN);
      w = lj_buf_more(sb, (MSize)size);
      memcpy(w, strdata(s), s->len);
      memset(w + s->len, 0, size - s->len);  /* Pad with zeros. */
      sb->w = w + size;
      break;
      }
    case PACK_STRING: {
      GCstr *s = lj_lib_checkstr(L, arg);
      if (!(size >= 8 || (uint64_t)s->len < ((uint64_t)1 << (size*8))))
	lj_err_arg(L, arg, LJ_ERR_PACKSFIT);
      strpack_int(sb, (uint64_t)s->len, ps.islittle, (uint32_t)size, 0);
      lj_buf_putmem(sb, strdata(s), s->len);
      totalsize += s->len;
      break;
      }
    case PACK_ZSTR: {
      GCstr *s = lj_lib_checkstr(L, arg);
      if (strlen(strdata(s)) != s->len)
	lj_err_arg(L, arg, LJ_ERR_PACKZERO);
      lj_buf_putmem(sb, strdata(s), s->len+1);  /* Including the '\0'. */
      totalsize += s->len+1;
      break;
      }
    case PACK_PADDING:
      lj_buf_putb(sb, 0);
      /* fallthrough */
    case PACK_PADALIGN: case PACK_NOP:
      arg--;  /* Undo increment. */
      break;
    }
  }
  setstrV(L, L->top-1, lj_buf_str(L, sb));
  lj_gc_check(L);
  return 1;
}

LJLIB_CF(string_packsize)
{
  const char *fmt = strdata(lj_lib_checkstr(L, 1));
  size_t totalsize = 0;
  PackState ps;
  ps.L = L;
  ps.islittle = LJ_LE;
  ps.maxalign = 1;
  while (*fmt != '\0') {
    uint32_t ntoalign;
    size_t size;
    PackOpt opt = strpack_details(&ps, totalsize, &fmt, &size, &ntoalign);
    if (opt == PACK_STRING || opt == PACK_ZSTR)
      lj_err_arg(L, 1, LJ_ERR_PACKVAR);
    size += ntoalign;  /* Cannot overflow: no alignment for 'c'. */
    if (totalsize > PACK_MAXSIZE - size)
      lj_err_arg(L, 1, LJ_ERR_PACKBIG);
    totalsize += size;
  }
  strpack_pushint(L, (int64_t)totalsize);
  return 1;
}

/* Unpack an integer. Check that the extra bytes of large integers fit. */
static int64_t strpack_unpackint(lua_State *L, const char *str, int islittle,
				 uint32_t size, int issigned)
{
  uint64_t res = 0;
  uint32_t i, limit = size <= 8 ? size : 8;
  for (i = limit; i-- > 0; ) {
    res <<= 8;
    res |= (uint64_t)(uint8_t)str[islittle ? i : size-1-i];
  }
  if (size < 8) {
    if (issigned) {  /* Sign-extend. */
      uint64_t mask = (uint64_t)1 << (size*8 - 1);
      res = ((res ^ mask) - mask);
    }
  } else if (size > 8) {
    uint8_t mask = (!issigned || (int64_t)res >= 0) ? 0 : 0xff;
    for (i = limit; i < size; i++) {
      if (LJ_UNLIKELY((uint8_t)str[islittle ? i : size-1-i] != mask))
	lj_err_callerv(L, LJ_ERR_PACKIFIT, (int32_t)size);
    }
  }
  return (int64_t)res;
}

LJLIB_CF(string_unpack)
{
  const char *fmt = strdata(lj_lib_checkstr(L, 1));
  GCstr *str = lj_lib_checkstr(L, 2);
  const char *data = strdata(str);
  size_t ld = str->len, pos;
  int64_t init = (L->base+2 < L->top && !tvisnil(L->base+2)) ?
		 strpack_checkint(L, 3) : 1;
  uint64_t upos;
  int n = 0;  /* Number of results. */
  PackState ps;
  if (init > 0)  /* Convert relative initial position, then make it 0-based. */
    upos = (uint64_t)init - 1;
  else if (init == 0 || init < -(int64_t)ld)
    upos = 0;
  else
    upos = (uint64_t)ld + (uint64_t)init;
  if (upos > ld)
    lj_err_arg(L, 3, LJ_ERR_PACKPOS);
  pos = (size_t)upos;
  ps.L = L;
  ps.islittle = LJ_LE;
  ps.maxalign = 1;
  while (*fmt != '\0') {
    uint32_t ntoalign;
    size_t size;
    PackOpt opt = strpack_details(&ps, pos, &fmt, &size, &ntoalign);
    if ((size_t)ntoalign + size > ld - pos)
      lj_err_arg(L, 2, LJ_ERR_PACKSHRT);
    pos += ntoalign;  /* Skip alignment. */
    luaL_checkstack(L, 2, "too many results");  /* Result + next position. */
    n++;
    switch (opt) {
    case PACK_INT:
    case PACK_UINT:
      strpack_pushint(L, strpack_unpackint(L, data + pos, ps.islittle,
					   (uint32_t)size, opt == PACK_INT));
      break;
    case PACK_FLOAT: {
      float f;
      strpack_copy((char *)&f, data + pos, sizeof(f), ps.islittle);
      strpack_pushnum(L, (lua_Number)f);
      break;
      }
    case PACK_NUMBER:
    case PACK_DOUBLE: {
      double d;
      strpack_copy((char *)&d, data + pos, sizeof(d), ps.islittle);
      strpack_pushnum(L, (lua_Number)d);
      break;
      }
    case PACK_CHAR:
      setstrV(L, L->top, lj_str_new(L, data + pos, size));
      incr_top(L);
      break;
    case PACK_STRING: {
      uint64_t len = (uint64_t)strpack_unpackint(L, data + pos, ps.islittle,
						 (uint32_t)size, 0);
      if (len > ld - pos - size)
	lj_err_arg(L, 2, LJ_ERR_PACKSHRT);
      setstrV(L, L->top, lj_str_new(L, data + pos + size, (size_t)len));
      incr_top(L);
      pos += (size_t)len;  /* Skip string. */
      break;
      }
    case PACK_ZSTR: {
      size_t len = strlen(data + pos);
      if (pos + len >= ld)
	lj_err_arg(L, 2, LJ_ERR_PACKZSTR);
      setstrV(L, L->top, lj_str_new(L, data + pos, len));
      incr_top(L);
      pos += len + 1;  /* Skip string and terminating '\0'. */
      break;
      }
    case PACK_PADALIGN: case PACK_PADDING: case PACK_NOP:
      n--;  /* Undo increment. */
      break;
    }
    pos += size;
  }
  setint64V(L->top, (int64_t)pos + 1);  /* Next position. */
  incr_top(L);
  lj_gc_check(L);
  return n+1;
}

/* ------------------------------------------------------------------------ */

#include "lj_libdef.h"

LUALIB_API int luaopen_string(lua_State *L)
{
  GCtab *mt;
  global_State *g;
  LJ_LIB_REG(L, LUA_STRLIBNAME, string);
  mt = lj_tab_new(L, 0, 1);
  /* NOBARRIER: basemt is a GC root. */
  g = G(L);
  setgcref(basemt_it(g, LJ_TSTR), obj2gco(mt));
  settabV(L, lj_tab_setstr(L, mt, mmname_str(g, MM_index)), tabV(L->top-1));
  mt->nomm = (uint8_t)(~(1u<<MM_index));
#if LJ_HASBUFFER
  lj_lib_prereg(L, LUA_STRLIBNAME ".buffer", luaopen_string_buffer, tabV(L->top-1));
#endif
  return 1;
}

