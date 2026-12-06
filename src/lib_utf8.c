/*
** UTF-8 library.
** Copyright (C) 2005-2026 Mike Pall. See Copyright Notice in luajit.h
**
** Major portions taken verbatim or adapted from the Lua interpreter.
** Copyright (C) 1994-2026 Lua.org, PUC-Rio. See Copyright Notice in lua.h
*/

#define lib_utf8_c
#define LUA_LIB

#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"

#include "lj_obj.h"
#include "lj_gc.h"
#include "lj_err.h"
#include "lj_buf.h"
#include "lj_str.h"
#include "lj_state.h"
#include "lj_ff.h"
#include "lj_lib.h"

/* ------------------------------------------------------------------------ */

#define LJLIB_MODULE_utf8

#define UTF8_MAXUNICODE	0x10ffffu	/* Max. Unicode code point. */
#define UTF8_MAXUTF	0x7fffffffu	/* Max. code point for lax mode. */
#define UTF8_MAXBYTES	6		/* Max. length of an encoded char. */

#define UTF8_ERRINV	"invalid UTF-8 code"
#define UTF8_ERRCONT	"initial position is a continuation byte"

/* Pattern to match a single UTF-8 character.
** Lua 5.5 uses "[\0-\x7F\xC2-\xFD][\x80-\xBF]*", but the pattern matcher
** in lib_string.c stops at an embedded \0. "%z" matches the same set.
*/
#define UTF8_PATT	"[%z\1-\x7F\xC2-\xFD][\x80-\xBF]*"

#define utf8_iscont(c)	((((uint8_t)(c)) & 0xc0) == 0x80)

/* Convert a number to an integer, if it has an exact int64_t value. */
static int utf8_num2int(lua_Number n, int64_t *ip)
{
  if (n >= -9223372036854775808.0 && n < 9223372036854775808.0) {
    int64_t i = (int64_t)n;
    if ((lua_Number)i == n) {
      *ip = i;
      return 1;
    }
  }
  return 0;  /* Non-integral, out of range or NaN. */
}

/* Get integer argument. Like Lua 5.5, reject non-integral numbers. */
static int64_t utf8_checkint(lua_State *L, int narg)
{
  int64_t i;
  if (!utf8_num2int(lj_lib_checknum(L, narg), &i))
    luaL_argerror(L, narg, "number has no integer representation");
  return i;
}

static int64_t utf8_optint(lua_State *L, int narg, int64_t def)
{
  TValue *o = L->base + narg-1;
  return (o < L->top && !tvisnil(o)) ? utf8_checkint(L, narg) : def;
}

static int utf8_optbool(lua_State *L, int narg)
{
  TValue *o = L->base + narg-1;
  return o < L->top && tvistruecond(o);
}

/* Translate a relative string position: negative means back from end. */
static int64_t utf8_posrelat(int64_t pos, MSize len)
{
  if (pos >= 0) return pos;
  else if (pos < -(int64_t)len) return 0;
  else return (int64_t)len + pos + 1;
}

/* Decode one UTF-8 sequence. Returns NULL for an invalid byte sequence.
** Relies on the terminating NUL of the string to stop at its end.
*/
static const char *utf8_decode(const char *s, uint32_t *val, int strict)
{
  /* Minimum value for each sequence length to detect overlong encodings.
  ** The first entry rejects non-ASCII bytes without continuation bytes.
  */
  static const uint32_t limits[] =
    { ~(uint32_t)0, 0x80, 0x800, 0x10000u, 0x200000u, 0x4000000u };
  uint32_t c = (uint8_t)s[0];
  uint32_t res = 0;
  if (c < 0x80) {  /* ASCII? */
    res = c;
  } else if (c >= 0xfe) {  /* Would need six or more continuation bytes. */
    return NULL;
  } else {
    int count = 0;  /* Number of continuation bytes. */
    for (; c & 0x40; c <<= 1) {  /* While it needs continuation bytes ... */
      uint32_t cc = (uint8_t)s[++count];
      if (!utf8_iscont(cc))
	return NULL;
      res = (res << 6) | (cc & 0x3f);  /* Add lower 6 bits of cont. byte. */
    }
    res |= ((c & 0x7f) << (count * 5));  /* Add bits from first byte. */
    if (res > UTF8_MAXUTF || res < limits[count])
      return NULL;  /* Too large or overlong encoding. */
    s += count;
  }
  /* Strict mode rejects code points beyond Unicode and surrogates. */
  if (strict && (res > UTF8_MAXUNICODE || (res >= 0xd800u && res <= 0xdfffu)))
    return NULL;
  if (val) *val = res;
  return s + 1;
}

/* Encode one code point (up to UTF8_MAXUTF). Returns new write pointer. */
static char *utf8_encode(char *w, uint32_t x)
{
  if (x < 0x80) {
    *w++ = (char)x;
  } else {
    int n = x < 0x800 ? 2 : x < 0x10000 ? 3 : x < 0x200000 ? 4 :
	    x < 0x4000000 ? 5 : 6;
    int i;
    for (i = n-1; i > 0; i--) {
      w[i] = (char)(0x80 | (x & 0x3f));
      x >>= 6;
    }
    w[0] = (char)((0xff00u >> n) | x);
    w += n;
  }
  return w;
}

/* ------------------------------------------------------------------------ */

LJLIB_CF(utf8_offset)
{
  GCstr *str = lj_lib_checkstr(L, 1);
  const char *s = strdata(str);
  MSize len = str->len;
  int64_t n = utf8_checkint(L, 2);
  int64_t posi = n >= 0 ? 1 : (int64_t)len + 1;
  posi = utf8_posrelat(utf8_optint(L, 3, posi), len);
  if (!(1 <= posi && --posi <= (int64_t)len))
    luaL_argerror(L, 3, "position out of bounds");
  if (n == 0) {
    /* Find beginning of current byte sequence. */
    while (posi > 0 && utf8_iscont(s[posi])) posi--;
  } else {
    if (utf8_iscont(s[posi]))
      lj_err_callermsg(L, UTF8_ERRCONT);
    if (n < 0) {
      while (n < 0 && posi > 0) {  /* Move back. */
	do {  /* Find beginning of previous character. */
	  posi--;
	} while (posi > 0 && utf8_iscont(s[posi]));
	n++;
      }
    } else {
      n--;  /* Do not move for 1st character. */
      while (n > 0 && posi < (int64_t)len) {
	do {  /* Find beginning of next character. */
	  posi++;
	} while (utf8_iscont(s[posi]));  /* Cannot pass the final NUL. */
	n--;
      }
    }
  }
  if (n != 0) {  /* Did not find given character? */
    setnilV(L->top++);
    return 1;
  }
  setintV(L->top++, (int32_t)(posi + 1));  /* Initial position. */
  if ((s[posi] & 0x80) != 0) {  /* Multi-byte character? */
    if (utf8_iscont(s[posi]))
      lj_err_callermsg(L, UTF8_ERRCONT);
    while (utf8_iscont(s[posi + 1]))
      posi++;  /* Skip to last continuation byte. */
  }
  setintV(L->top++, (int32_t)(posi + 1));  /* Final position. */
  return 2;
}

LJLIB_CF(utf8_codepoint)
{
  GCstr *str = lj_lib_checkstr(L, 1);
  MSize len = str->len;
  int64_t posi = utf8_posrelat(utf8_optint(L, 2, 1), len);
  int64_t pose = utf8_posrelat(utf8_optint(L, 3, posi), len);
  int lax = utf8_optbool(L, 4);
  const char *s, *se;
  int n = 0;
  if (posi < 1)
    luaL_argerror(L, 2, "out of bounds");
  if (pose > (int64_t)len)
    luaL_argerror(L, 3, "out of bounds");
  if (posi > pose) return 0;  /* Empty interval: return no values. */
  if (pose - posi >= LUAI_MAXCSTACK)
    lj_err_caller(L, LJ_ERR_STRSLC);
  lj_state_checkstack(L, (MSize)(pose - posi + 1));
  s = strdata(str) + posi - 1;
  se = strdata(str) + pose;
  while (s < se) {
    uint32_t code;
    s = utf8_decode(s, &code, !lax);
    if (s == NULL)
      lj_err_callermsg(L, UTF8_ERRINV);
    setintV(L->top++, (int32_t)code);
    n++;
  }
  return n;
}

LJLIB_CF(utf8_char)
{
  int i, nargs = (int)(L->top - L->base);
  SBuf *sb = lj_buf_tmp_(L);
  for (i = 1; i <= nargs; i++) {
    int64_t c = utf8_checkint(L, i);
    if (c < 0 || c > (int64_t)UTF8_MAXUTF)
      luaL_argerror(L, i, "value out of range");
    sb->w = utf8_encode(lj_buf_more(sb, UTF8_MAXBYTES), (uint32_t)c);
  }
  setstrV(L, L->top++, lj_buf_str(L, sb));
  lj_gc_check(L);
  return 1;
}

LJLIB_CF(utf8_len)
{
  GCstr *str = lj_lib_checkstr(L, 1);
  const char *s = strdata(str);
  MSize len = str->len;
  int64_t posi = utf8_posrelat(utf8_optint(L, 2, 1), len);
  int64_t posj = utf8_posrelat(utf8_optint(L, 3, -1), len);
  int lax = utf8_optbool(L, 4);
  int32_t n = 0;
  if (!(1 <= posi && --posi <= (int64_t)len))
    luaL_argerror(L, 2, "initial position out of bounds");
  if (!(--posj < (int64_t)len))
    luaL_argerror(L, 3, "final position out of bounds");
  while (posi <= posj) {
    const char *s1 = utf8_decode(s + posi, NULL, !lax);
    if (s1 == NULL) {  /* Conversion error? */
      setnilV(L->top++);
      setintV(L->top++, (int32_t)(posi + 1));  /* Current position. */
      return 2;
    }
    posi = (int64_t)(s1 - s);
    n++;
  }
  setintV(L->top++, n);
  return 1;
}

static int utf8_iter_aux(lua_State *L, int strict)
{
  GCstr *str = lj_lib_checkstr(L, 1);
  const char *s = strdata(str);
  MSize len = str->len;
  int64_t i;
  MSize n;
  if (!utf8_num2int(lua_tonumber(L, 2), &i))
    i = 0;  /* Like lua_tointeger() in Lua 5.5. */
  /* Negative or too large control values end the iteration. */
  n = (i >= 0 && i < (int64_t)len) ? (MSize)i : len;
  while (n < len && utf8_iscont(s[n])) n++;  /* Go to next character. */
  if (n >= len) {
    return 0;  /* No more code points. */
  } else {
    uint32_t code;
    const char *next = utf8_decode(s + n, &code, strict);
    if (next == NULL || utf8_iscont(*next))
      lj_err_callermsg(L, UTF8_ERRINV);
    setintV(L->top++, (int32_t)(n + 1));
    setintV(L->top++, (int32_t)code);
    return 2;
  }
}

LJLIB_NOREG LJLIB_CF(utf8_codes_iter)
{
  return utf8_iter_aux(L, 1);
}

LJLIB_NOREG LJLIB_CF(utf8_codes_iterlax)
{
  return utf8_iter_aux(L, 0);
}

/* Upvalues: strict and lax iterator functions. See luaopen_utf8(). */
LJLIB_NOREG LJLIB_CF(utf8_codes)
{
  int lax = utf8_optbool(L, 2);
  GCstr *s = lj_lib_checkstr(L, 1);
  if (utf8_iscont(*strdata(s)))
    luaL_argerror(L, 1, UTF8_ERRINV);
  copyTV(L, L->top++, lj_lib_upvalue(L, lax ? 2 : 1));
  setstrV(L, L->top++, s);
  setintV(L->top++, 0);
  return 3;
}

/* ------------------------------------------------------------------------ */

#include "lj_libdef.h"

LUALIB_API int luaopen_utf8(lua_State *L)
{
  LJ_LIB_REG(L, LUA_UTF8LIBNAME, utf8);
  /* Create the iterators once, so utf8.codes() returns the same function. */
  lj_lib_pushcf(L, lj_cf_utf8_codes_iter, FF_utf8_codes_iter);
  lj_lib_pushcf(L, lj_cf_utf8_codes_iterlax, FF_utf8_codes_iterlax);
  lj_lib_pushcc(L, lj_cf_utf8_codes, FF_utf8_codes, 2);
  lua_setfield(L, -2, "codes");
  lua_pushlstring(L, UTF8_PATT, sizeof(UTF8_PATT)-1);
  lua_setfield(L, -2, "charpattern");
  return 1;
}

