/*
** Function handling (prototypes, functions and upvalues).
** Copyright (C) 2005-2026 Mike Pall. See Copyright Notice in luajit.h
**
** Portions taken verbatim or adapted from the Lua interpreter.
** Copyright (C) 1994-2008 Lua.org, PUC-Rio. See Copyright Notice in lua.h
*/

#define lj_func_c
#define LUA_CORE

#include "lj_obj.h"
#include "lj_gc.h"
#include "lj_func.h"
#include "lj_trace.h"
#include "lj_vm.h"
#include "lj_frame.h"
#include "lj_bc.h"
#include "lj_meta.h"
#include "lj_state.h"
#if LJ_55
#include "lj_debug.h"
#include <string.h>
#endif

/* -- Prototypes ---------------------------------------------------------- */

void LJ_FASTCALL lj_func_freeproto(global_State *g, GCproto *pt)
{
  lj_mem_free(g, pt, pt->sizept);
}

/* -- Upvalues ------------------------------------------------------------ */

static void unlinkuv(global_State *g, GCupval *uv)
{
  UNUSED(g);
  lj_assertG(uvprev(uvnext(uv)) == uv && uvnext(uvprev(uv)) == uv,
	     "broken upvalue chain");
  setgcrefr(uvnext(uv)->prev, uv->prev);
  setgcrefr(uvprev(uv)->next, uv->next);
}

/* Find existing open upvalue for a stack slot or create a new one. */
static GCupval *func_finduv(lua_State *L, TValue *slot)
{
  global_State *g = G(L);
  GCRef *pp = &L->openupval;
  GCupval *p;
  GCupval *uv;
  /* Search the sorted list of open upvalues. */
  while (gcref(*pp) != NULL && uvval((p = gco2uv(gcref(*pp)))) >= slot) {
    lj_assertG(uvistbc(p) || (!p->closed && uvval(p) != &p->tv),
	       "closed upvalue in chain");
    if (uvval(p) == slot && !uvistbc(p)) {  /* Found open upvalue for slot? */
      if (isdead(g, obj2gco(p)))  /* Resurrect it, if it's dead. */
	flipwhite(obj2gco(p));
      return p;
    }
    pp = &p->nextgc;
  }
  /* No matching upvalue found. Create a new one. */
  uv = lj_mem_newt(L, sizeof(GCupval), GCupval);
  newwhite(g, uv);
  uv->gct = ~LJ_TUPVAL;
  uv->closed = 0;  /* Still open. */
  setmref(uv->v, slot);  /* Pointing to the stack slot. */
  /* NOBARRIER: The GCupval is new (marked white) and open. */
  setgcrefr(uv->nextgc, *pp);  /* Insert into sorted list of open upvalues. */
  setgcref(*pp, obj2gco(uv));
  setgcref(uv->prev, obj2gco(&g->uvhead));  /* Insert into GC list, too. */
  setgcrefr(uv->next, g->uvhead.next);
  setgcref(uvnext(uv)->prev, obj2gco(uv));
  setgcref(g->uvhead.next, obj2gco(uv));
  lj_assertG(uvprev(uvnext(uv)) == uv && uvnext(uvprev(uv)) == uv,
	     "broken upvalue chain");
  return uv;
}

/* Create an empty and closed upvalue. */
static GCupval *func_emptyuv(lua_State *L)
{
  GCupval *uv = (GCupval *)lj_mem_newgco(L, sizeof(GCupval));
  uv->gct = ~LJ_TUPVAL;
  uv->closed = 1;
  setnilV(&uv->tv);
  setmref(uv->v, &uv->tv);
  return uv;
}

/* Close all open upvalues pointing to some stack level or above.
** Markers for to-be-closed variables are skipped and left in the list.
** Returns 1 if any such markers are left at that level or above.
*/
static int func_closeuv(lua_State *L, TValue *level)
{
  global_State *g = G(L);
  GCRef *pp = &L->openupval;
  GCupval *uv;
  int tbc = 0;
  while (gcref(*pp) != NULL && uvval((uv = gco2uv(gcref(*pp)))) >= level) {
    GCobj *o = obj2gco(uv);
    if (uvistbc(uv)) {
      tbc = 1;
      pp = &uv->nextgc;
      continue;
    }
    lj_assertG(!isblack(o), "bad black upvalue");
    lj_assertG(!uv->closed && uvval(uv) != &uv->tv, "closed upvalue in chain");
    setgcrefr(*pp, uv->nextgc);  /* No longer in open list. */
    if (isdead(g, o)) {
      lj_func_freeuv(g, uv);
    } else {
      unlinkuv(g, uv);
      lj_gc_closeuv(g, uv);
    }
  }
  return tbc;
}

/* Find the highest to-be-closed variable marker at some level or above.
** Returns a pointer to the link to it or NULL.
*/
static GCRef *func_tbcfind(lua_State *L, TValue *level)
{
  GCRef *pp = &L->openupval;
  GCupval *uv;
  while (gcref(*pp) != NULL && uvval((uv = gco2uv(gcref(*pp)))) >= level) {
    if (uvistbc(uv)) return pp;
    pp = &uv->nextgc;
  }
  return NULL;
}

/* Unlink and free a to-be-closed variable marker. Returns the slot. */
static TValue *func_tbcpop(lua_State *L, GCRef *pp)
{
  GCupval *uv = gco2uv(gcref(*pp));
  TValue *o = uvval(uv);
  lj_assertL(uvistbc(uv), "bad to-be-closed marker");
  setgcrefr(*pp, uv->nextgc);
  lj_mem_freet(G(L), uv);
  return o;
}

/* Close upvalues at some level or above, but keep the markers for
** to-be-closed variables. Returns 1 if any such markers are left.
*/
int LJ_FASTCALL lj_func_closeopen(lua_State *L, TValue *level)
{
  return func_closeuv(L, level);
}

/* Count the to-be-closed variables at some level or above. */
MSize lj_func_tbccount(lua_State *L, TValue *level)
{
  MSize n = 0;
  GCobj *o;
  for (o = gcref(L->openupval); o && uvval(gco2uv(o)) >= level;
       o = gcref(o->gch.nextgc))
    if (uvistbc(gco2uv(o))) n++;
  return n;
}

/* Remove the lowest to-be-closed variable marker at some level or above.
** Returns its slot or NULL. Doesn't allocate.
*/
TValue *lj_func_tbcpoplow(lua_State *L, TValue *level)
{
  GCRef *pp = &L->openupval, *found = NULL;
  GCupval *uv;
  while (gcref(*pp) != NULL && uvval((uv = gco2uv(gcref(*pp)))) >= level) {
    if (uvistbc(uv)) found = pp;
    pp = &uv->nextgc;
  }
  return found ? func_tbcpop(L, found) : NULL;
}

/* Close upvalues at some level or above and drop to-be-closed variables
** without calling their __close metamethod.
*/
void LJ_FASTCALL lj_func_dropuv(lua_State *L, TValue *level)
{
  if (func_closeuv(L, level)) {
    GCRef *pp;
    while ((pp = func_tbcfind(L, level)) != NULL)
      func_tbcpop(L, pp);
  }
}

static TValue *func_tbccall(lua_State *L, TValue *o, cTValue *err);

/* Close upvalues and to-be-closed variables. Called by BC_UCLO.
** Returns NULL when done or the base of a pending __close call. The VM
** calls it with lj_cont_hook as continuation, which re-executes BC_UCLO
** to close the remaining variables. This way __close may yield.
*/
TValue * LJ_FASTCALL lj_func_closeuv(lua_State *L, TValue *level)
{
  while (func_closeuv(L, level)) {
    void *cf = cframe_raw(L->cframe);
    const BCIns *pc = cframe_pc(cf);  /* Points after the BC_UCLO. */
    const BCIns *tpc = pc + bc_j(pc[-1]);  /* Jump target. */
    ptrdiff_t lvl = savestack(L, level);
    TValue *top = curr_topL(L), *o;
    cTValue *mo;
    if (bc_op(*tpc) == BC_RETM) {  /* Keep the results of a pending return. */
      TValue *mtop = L->base + bc_a(*tpc) + bc_d(*tpc) +
		     cframe_multres_n(cf) - 1;
      if (mtop > top) top = mtop;
    }
    L->top = top;
    lj_state_checkstack(L, 3+2*LJ_FR2+2);
    level = restorestack(L, lvl);
    o = func_tbcpop(L, func_tbcfind(L, level));
    mo = lj_meta_lookup(L, o, MM_close);
    if (tvisfunc(mo)) {  /* Set up the call: multres|cont|pc|func|o|nil. */
      top = L->top;
      (top++)->u64 = cframe_multres(cf);
      setcont(top, lj_cont_hook);
      if (LJ_FR2) top++;
      setframe_pc(top, pc-1);
      top++;
      copyTV(L, top, mo);
      if (LJ_FR2) setnilV(top+1);
      top += 1+LJ_FR2;
      copyTV(L, top, o);
      setnilV(top+1);
      L->top = top+2;
      return top;
    }
    /* Non-function: call it from C, so it cannot yield. */
    lj_vm_call(L, func_tbccall(L, o, niltv(L)), 0+1);
    level = restorestack(L, lvl);
  }
  return NULL;
}

/* -- To-be-closed variables ---------------------------------------------- */

/*
** Pending to-be-closed variables (local x <close> = v) are tracked with
** marker objects in the sorted list of open upvalues of a thread. This
** way all bytecode paths which close upvalues (BC_UCLO) handle them, too.
** The markers are never part of the global list of open upvalues, are never
** referenced by closures and are fixed for the GC sweep of the thread.
*/

/* Register a to-be-closed variable. */
void lj_func_newtbc(lua_State *L, TValue *slot)
{
  global_State *g = G(L);
  GCRef *pp = &L->openupval;
  GCupval *uv;
  while (gcref(*pp) != NULL && uvval(gco2uv(gcref(*pp))) > slot)
    pp = &gco2uv(gcref(*pp))->nextgc;
  uv = lj_mem_newt(L, sizeof(GCupval), GCupval);
  uv->marked = (uint8_t)(curwhite(g) | LJ_GC_FIXED);
  uv->gct = ~LJ_TUPVAL;
  uv->closed = UV_TBC;
  uv->immutable = 0;
  setgcrefnull(uv->prev);
  setgcrefnull(uv->next);
  setmref(uv->v, slot);
  uv->dhash = 0;
  setgcrefr(uv->nextgc, *pp);
  setgcref(*pp, obj2gco(uv));
}

/* Check for pending to-be-closed variables at some level or above. */
int lj_func_hastbc(lua_State *L, TValue *level)
{
  GCobj *o;
  for (o = gcref(L->openupval); o && uvval(gco2uv(o)) >= level;
       o = gcref(o->gch.nextgc))
    if (uvistbc(gco2uv(o))) return 1;
  return 0;
}

/* Set up call of __close metamethod for the variable in slot o at L->top. */
static TValue *func_tbccall(lua_State *L, TValue *o, cTValue *err)
{
  TValue *top = L->top;
  copyTV(L, top, lj_meta_lookup(L, o, MM_close));
  if (LJ_FR2) setnilV(top+1);
  top += 1+LJ_FR2;
  copyTV(L, top, o);
  copyTV(L, top+1, err);
  L->top = top+2;
  return top;
}

/* Call __close metamethods of pending to-be-closed variables (unprotected).
** The error object err must be anchored, e.g. on the stack below L->top.
*/
void lj_func_closetbc(lua_State *L, TValue *level, cTValue *err)
{
  ptrdiff_t lvl = savestack(L, level), oldtop = savestack(L, L->top);
  ptrdiff_t errofs = (err >= tvref(L->stack) && err < L->top) ?
		     savestack(L, err) : -1;
  lj_assertL(errofs >= 0 || tvisnil(err), "unanchored error object");
  for (;;) {
    TValue *o;
    GCRef *pp;
    lj_state_checkstack(L, 2+LJ_FR2+2);
    if (!(pp = func_tbcfind(L, restorestack(L, lvl)))) break;
    o = func_tbcpop(L, pp);
    lj_vm_call(L, func_tbccall(L, o, errofs >= 0 ? restorestack(L, errofs) :
						    niltv(L)), 0+1);
    L->top = restorestack(L, oldtop);
  }
}

/* Call __close metamethod of the value in slot o (protected).
** The error object is at L->top-1 and is replaced by an error in __close.
** Returns the new error status.
*/
int lj_func_tbccall_err(lua_State *L, TValue *o, int status)
{
  ptrdiff_t oldtop = savestack(L, L->top), ofs = savestack(L, o);
  int st;
  lj_state_checkstack(L, 2+LJ_FR2+2);
  st = lj_vm_pcall(L, func_tbccall(L, restorestack(L, ofs), L->top-1), 0+1, 0);
  if (st != LUA_OK) {  /* Error in __close: replace the error object. */
    TValue *top = restorestack(L, oldtop);
    copyTV(L, top-1, L->top-1);
    status = st;
  }
  L->top = restorestack(L, oldtop);
  return status;
}

/* Call __close metamethods of pending to-be-closed variables (protected).
** The error object is at L->top-1 and is replaced by errors in __close.
** Returns the new error status.
*/
int lj_func_closetbc_err(lua_State *L, TValue *level, int status)
{
  ptrdiff_t lvl = savestack(L, level);
  for (;;) {
    GCRef *pp;
    TValue *o;
    ptrdiff_t ofs;
    if (!(pp = func_tbcfind(L, restorestack(L, lvl)))) break;
    o = func_tbcpop(L, pp);
    ofs = savestack(L, o);
    lj_state_checkstack(L, 1);
    copyTV(L, L->top, L->top-1);  /* Move error object up. */
    copyTV(L, L->top-1, restorestack(L, ofs));  /* Copy value below it. */
    L->top++;  /* Stack: ... value err */
    status = lj_func_tbccall_err(L, L->top-2, status);
    copyTV(L, L->top-2, L->top-1);
    L->top--;
  }
  return status;
}

/* Remove all pending to-be-closed variables of a coroutine. The values are
** pushed onto the stack of L, highest variable first. Returns their number.
*/
MSize lj_func_tbcmove(lua_State *L, lua_State *co)
{
  MSize n = 0;
  GCRef *pp;
  while ((pp = func_tbcfind(co, tvref(co->stack))) != NULL) {
    ptrdiff_t ofs = savestack(co, func_tbcpop(co, pp));
    lj_state_checkstack(L, 1);  /* May realloc the stack if L == co. */
    copyTV(L, L->top++, restorestack(co, ofs));
    n++;
  }
  return n;
}

void LJ_FASTCALL lj_func_freeuv(global_State *g, GCupval *uv)
{
  if (!uv->closed)
    unlinkuv(g, uv);
  lj_mem_freet(g, uv);
}

/* -- Functions (closures) ------------------------------------------------ */

GCfunc *lj_func_newC(lua_State *L, MSize nelems, GCtab *env)
{
  GCfunc *fn = (GCfunc *)lj_mem_newgco(L, sizeCfunc(nelems));
  fn->c.gct = ~LJ_TFUNC;
  fn->c.ffid = FF_C;
  fn->c.nupvalues = (uint8_t)nelems;
  /* NOBARRIER: The GCfunc is new (marked white). */
  setmref(fn->c.pc, &G(L)->bc_cfunc_ext);
  setgcref(fn->c.env, obj2gco(env));
  return fn;
}

static GCfunc *func_newL(lua_State *L, GCproto *pt, GCtab *env)
{
  uint32_t count;
  GCfunc *fn = (GCfunc *)lj_mem_newgco(L, sizeLfunc((MSize)pt->sizeuv));
  fn->l.gct = ~LJ_TFUNC;
  fn->l.ffid = FF_LUA;
  fn->l.nupvalues = 0;  /* Set to zero until upvalues are initialized. */
  /* NOBARRIER: Really a setgcref. But the GCfunc is new (marked white). */
  setmref(fn->l.pc, proto_bc(pt));
  setgcref(fn->l.env, obj2gco(env));
  /* Saturating 3 bit counter (0..7) for created closures. */
  count = (uint32_t)pt->flags + PROTO_CLCOUNT;
  pt->flags = (uint8_t)(count - ((count >> PROTO_CLC_BITS) & PROTO_CLCOUNT));
  return fn;
}

/* Create a new Lua function with empty upvalues. */
GCfunc *lj_func_newL_empty(lua_State *L, GCproto *pt, GCtab *env)
{
  GCfunc *fn = func_newL(L, pt, env);
  MSize i, nuv = pt->sizeuv;
  /* NOBARRIER: The GCfunc is new (marked white). */
  for (i = 0; i < nuv; i++) {
    GCupval *uv = func_emptyuv(L);
    int32_t v = proto_uv(pt)[i];
    uv->immutable = ((v / PROTO_UV_IMMUTABLE) & 1);
    uv->dhash = (uint32_t)(uintptr_t)pt ^ (v << 24);
    setgcref(fn->l.uvptr[i], obj2gco(uv));
  }
  fn->l.nupvalues = (uint8_t)nuv;
  return fn;
}

#if LJ_55
/* Lua 5.2+: find the _ENV upvalue of a Lua function. Returns -1 if none. */
int32_t lj_func_envuv(GCfunc *fn)
{
  GCproto *pt = funcproto(fn);
  uint32_t i;
  for (i = 0; i < fn->l.nupvalues; i++) {
    const char *name = lj_debug_uvname(pt, i);
    if (name[0] == '_' && !strcmp(name, "_ENV")) return (int32_t)i;
  }
  return -1;
}

/* Set the environment of a Lua function, i.e. its fenv and the value of its
** upvalue uvidx (if >= 0), which is replaced by a new upvalue. So, unlike
** an assignment to a shared _ENV, this only affects this function.
*/
void lj_func_setenv(lua_State *L, GCfunc *fn, cTValue *env, int32_t uvidx)
{
  if (tvistab(env)) {
    setgcref(fn->l.env, obj2gco(tabV(env)));
    lj_gc_objbarrier(L, obj2gco(fn), tabV(env));
  }
  if (uvidx >= 0 && uvidx < (int32_t)fn->l.nupvalues) {
    GCupval *uv = func_emptyuv(L);
    uv->immutable = 0;
    uv->dhash = gco2uv(gcref(fn->l.uvptr[uvidx]))->dhash;
    copyTV(L, &uv->tv, env);  /* NOBARRIER: The GCupval is new. */
    setgcref(fn->l.uvptr[uvidx], obj2gco(uv));
    lj_gc_objbarrier(L, obj2gco(fn), obj2gco(uv));
  }
}
#endif

/* Do a GC check and create a new Lua function with inherited upvalues. */
GCfunc *lj_func_newL_gc(lua_State *L, GCproto *pt, GCfuncL *parent)
{
  GCfunc *fn;
  GCRef *puv;
  MSize i, nuv;
  TValue *base;
  lj_gc_check_fixtop(L);
  fn = func_newL(L, pt, tabref(parent->env));
  /* NOBARRIER: The GCfunc is new (marked white). */
  puv = parent->uvptr;
  nuv = pt->sizeuv;
  base = L->base;
  for (i = 0; i < nuv; i++) {
    uint32_t v = proto_uv(pt)[i];
    GCupval *uv;
    if ((v & PROTO_UV_LOCAL)) {
      uv = func_finduv(L, base + (v & 0xff));
      uv->immutable = ((v / PROTO_UV_IMMUTABLE) & 1);
      uv->dhash = (uint32_t)(uintptr_t)mref(parent->pc, char) ^ (v << 24);
    } else {
      uv = &gcref(puv[v])->uv;
    }
    setgcref(fn->l.uvptr[i], obj2gco(uv));
  }
  fn->l.nupvalues = (uint8_t)nuv;
  return fn;
}

void LJ_FASTCALL lj_func_free(global_State *g, GCfunc *fn)
{
  MSize size = isluafunc(fn) ? sizeLfunc((MSize)fn->l.nupvalues) :
			       sizeCfunc((MSize)fn->c.nupvalues);
  lj_mem_free(g, fn, size);
}

