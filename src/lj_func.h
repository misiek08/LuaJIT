/*
** Function handling (prototypes, functions and upvalues).
** Copyright (C) 2005-2026 Mike Pall. See Copyright Notice in luajit.h
*/

#ifndef _LJ_FUNC_H
#define _LJ_FUNC_H

#include "lj_obj.h"

/* Prototypes. */
LJ_FUNC void LJ_FASTCALL lj_func_freeproto(global_State *g, GCproto *pt);

/* Upvalues. */
LJ_FUNCA TValue * LJ_FASTCALL lj_func_closeuv(lua_State *L, TValue *level);
LJ_FUNC void LJ_FASTCALL lj_func_dropuv(lua_State *L, TValue *level);
LJ_FUNC void LJ_FASTCALL lj_func_freeuv(global_State *g, GCupval *uv);

/* To-be-closed variables. Markers in the list of open upvalues. */
#define UV_TBC		2
#define uvistbc(uv)	((uv)->closed == UV_TBC)

LJ_FUNC void lj_func_newtbc(lua_State *L, TValue *slot);
LJ_FUNC int lj_func_hastbc(lua_State *L, TValue *level);
LJ_FUNC int LJ_FASTCALL lj_func_closeopen(lua_State *L, TValue *level);
LJ_FUNC MSize lj_func_tbccount(lua_State *L, TValue *level);
LJ_FUNC TValue *lj_func_tbcpoplow(lua_State *L, TValue *level);
LJ_FUNC void lj_func_closetbc(lua_State *L, TValue *level, cTValue *err);
LJ_FUNC int lj_func_closetbc_err(lua_State *L, TValue *level, int status);
LJ_FUNC int lj_func_tbccall_err(lua_State *L, TValue *o, int status);
LJ_FUNC MSize lj_func_tbcmove(lua_State *L, lua_State *co);

/* Functions (closures). */
LJ_FUNC GCfunc *lj_func_newC(lua_State *L, MSize nelems, GCtab *env);
LJ_FUNC GCfunc *lj_func_newL_empty(lua_State *L, GCproto *pt, GCtab *env);
#if LJ_55
LJ_FUNC int32_t lj_func_envuv(GCfunc *fn);
LJ_FUNC void lj_func_setenv(lua_State *L, GCfunc *fn, cTValue *env,
			    int32_t uvidx);
#endif
LJ_FUNCA GCfunc *lj_func_newL_gc(lua_State *L, GCproto *pt, GCfuncL *parent);
LJ_FUNC void LJ_FASTCALL lj_func_free(global_State *g, GCfunc *c);

#endif
