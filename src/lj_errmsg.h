/*
** VM error messages.
** Copyright (C) 2005-2026 Mike Pall. See Copyright Notice in luajit.h
*/

/* This file may be included multiple times with different ERRDEF macros. */

/* Basic error handling. */
ERRDEF(ERRMEM,	"not enough memory")
ERRDEF(ERRERR,	"error in error handling")
ERRDEF(ERRCPP,	"C++ exception")

/* Allocations. */
ERRDEF(STROV,	"string length overflow")
ERRDEF(UDATAOV,	"userdata length overflow")
ERRDEF(STKOV,	"stack overflow")
ERRDEF(STKOVM,	"stack overflow (%s)")
ERRDEF(TABOV,	"table overflow")

/* Table indexing. */
ERRDEF(NANIDX,	"table index is NaN")
ERRDEF(NILIDX,	"table index is nil")
ERRDEF(NEXTIDX,	"invalid key to " LUA_QL("next"))

/* Metamethod resolving. */
ERRDEF(BADCALL,	"attempt to call a %s value")
#if LJ_55
ERRDEF(BADOPRT,	"attempt to %s a %s value (%s " LUA_QS ")")
#else
ERRDEF(BADOPRT,	"attempt to %s %s " LUA_QS " (a %s value)")
#endif
ERRDEF(BADOPRV,	"attempt to %s a %s value")
ERRDEF(BADCMPT,	"attempt to compare %s with %s")
ERRDEF(BADCMPV,	"attempt to compare two %s values")
#if LJ_55
ERRDEF(BADSTRAR,	"attempt to %s a " LUA_QS " with a " LUA_QS)
ERRDEF(GETLOOP,	LUA_QL("__index") " chain too long; possible loop")
ERRDEF(SETLOOP,	LUA_QL("__newindex") " chain too long; possible loop")
#else
ERRDEF(GETLOOP,	"loop in gettable")
ERRDEF(SETLOOP,	"loop in settable")
#endif
ERRDEF(OPCALL,	"call")
ERRDEF(OPINDEX,	"index")
ERRDEF(OPARITH,	"perform arithmetic on")
ERRDEF(OPBIT,	"perform bitwise operation on")
ERRDEF(OPCAT,	"concatenate")
ERRDEF(OPLEN,	"get length of")

/* Type checks. */
ERRDEF(BADSELF,	"calling " LUA_QS " on bad self (%s)")
ERRDEF(BADARG,	"bad argument #%d to " LUA_QS " (%s)")
ERRDEF(BADTYPE,	"%s expected, got %s")
ERRDEF(BADVAL,	"invalid value")
ERRDEF(NOVAL,	"value expected")
ERRDEF(NOINTREP,	"number has no integer representation")
#if LJ_55
ERRDEF(NOINTREPV,	"number (%s " LUA_QS ") has no integer representation")
ERRDEF(NARGS,	"wrong number of arguments")
ERRDEF(RNDEMPTY,	"interval is empty")
#endif
ERRDEF(NOCORO,	"coroutine expected")
ERRDEF(NOTABN,	"nil or table expected")
ERRDEF(NOLFUNC,	"Lua function expected")
ERRDEF(NOFUNCL,	"function or level expected")
ERRDEF(NOSFT,	"string/function/table expected")
ERRDEF(NOPROXY,	"boolean or proxy expected")
ERRDEF(FORINIT,	LUA_QL("for") " initial value must be a number")
ERRDEF(FORLIM,	LUA_QL("for") " limit must be a number")
ERRDEF(FORSTEP,	LUA_QL("for") " step must be a number")
ERRDEF(VARGN,	"vararg table has no proper " LUA_QL("n"))
ERRDEF(FORSTEP0,	LUA_QL("for") " step is zero")
ERRDEF(FORBAD,	"bad " LUA_QL("for") " %s (number expected, got %s)")
ERRDEF(CALLCHAIN,	LUA_QL("__call") " chain too long")
#if LJ_55
ERRDEF(FORBIG,	LUA_QL("for") " loop value beyond 2^53")
#endif

/* C API checks. */
ERRDEF(NOENV,	"no calling environment")
#if LJ_55
ERRDEF(CYIELD,	"attempt to yield across a C-call boundary")
ERRDEF(CYIELDM,	"attempt to yield from outside a coroutine")
#else
ERRDEF(CYIELD,	"attempt to yield across C-call boundary")
#endif
ERRDEF(BADLU,	"bad light userdata pointer")
ERRDEF(NOGCMM,	"bad action while in __gc metamethod")
#if LJ_TARGET_WINDOWS
ERRDEF(BADFPU,	"bad FPU precision (use D3DCREATE_FPU_PRESERVE with DirectX)")
#endif

/* Standard library function errors. */
ERRDEF(ASSERT,	"assertion failed!")
ERRDEF(PROTMT,	"cannot change a protected metatable")
ERRDEF(UNPACK,	"too many results to unpack")
ERRDEF(RDRSTR,	"reader function must return a string")
#if LJ_55
ERRDEF(PRTOSTR,	LUA_QL("__tostring") " must return a string")
#else
ERRDEF(PRTOSTR,	LUA_QL("tostring") " must return a string to " LUA_QL("print"))
#endif
ERRDEF(NUMRNG,	"number out of range")
ERRDEF(IDXRNG,	"index out of range")
ERRDEF(BASERNG,	"base out of range")
ERRDEF(LVLRNG,	"level out of range")
ERRDEF(INVLVL,	"invalid level")
ERRDEF(INVOPT,	"invalid option")
ERRDEF(INVOPTM,	"invalid option " LUA_QS)
ERRDEF(INVFMT,	"invalid format")
ERRDEF(SETFENV,	LUA_QL("setfenv") " cannot change environment of given object")
ERRDEF(CORUN,	"cannot resume running coroutine")
ERRDEF(COCLOSEM,	"cannot close main thread")
ERRDEF(COCLOSEN,	"cannot close a normal coroutine")
ERRDEF(CODEAD,	"cannot resume dead coroutine")
ERRDEF(COSUSP,	"cannot resume non-suspended coroutine")
ERRDEF(PRNGSD,	"PRNG seeding failed")
ERRDEF(TABINS,	"wrong number of arguments to " LUA_QL("insert"))
ERRDEF(TABCAT,	"invalid value (%s) at index %d in table for " LUA_QL("concat"))
ERRDEF(TABSORT,	"invalid order function for sorting")
ERRDEF(IOCLFL,	"attempt to use a closed file")
ERRDEF(IOSTDCL,	"standard file is closed")
ERRDEF(OSUNIQF,	"unable to generate a unique filename")
ERRDEF(OSDATEF,	"field " LUA_QS " missing in date table")
#if LJ_55
ERRDEF(OSDATEI,	"field " LUA_QS " is not an integer")
ERRDEF(OSDATEB,	"field " LUA_QS " is out-of-bound")
ERRDEF(OSDATEC,	"invalid conversion specifier " LUA_QL("%%%s"))
ERRDEF(IOOPEN,	"cannot open file " LUA_QS " (%s)")
ERRDEF(IOMODE,	"invalid mode")
#endif
ERRDEF(STRDUMP,	"unable to dump given function")
ERRDEF(STRSLC,	"string slice too long")
ERRDEF(STRPATB,	"missing " LUA_QL("[") " after " LUA_QL("%f") " in pattern")
ERRDEF(STRPATC,	"invalid pattern capture")
ERRDEF(STRPATE,	"malformed pattern (ends with " LUA_QL("%") ")")
ERRDEF(STRPATM,	"malformed pattern (missing " LUA_QL("]") ")")
ERRDEF(STRPATU,	"unbalanced pattern")
ERRDEF(STRPATX,	"pattern too complex")
ERRDEF(STRCAPI,	"invalid capture index")
ERRDEF(STRCAPN,	"too many captures")
ERRDEF(STRCAPU,	"unfinished capture")
#if LJ_55
ERRDEF(STRFMT,	"invalid conversion " LUA_QS " to " LUA_QL("format"))
ERRDEF(STRFMTS,	"invalid conversion specification: " LUA_QS)
ERRDEF(STRFMTL,	"invalid format (too long)")
ERRDEF(STRFMTQ,	"specifier " LUA_QL("%q") " cannot have modifiers")
ERRDEF(STRFMTN,	"no value")
ERRDEF(STRFMTLIT,	"value has no literal form")
ERRDEF(STRREP,	"resulting string too large")
ERRDEF(VALRNG,	"value out of range")
#else
ERRDEF(STRFMT,	"invalid option " LUA_QS " to " LUA_QL("format"))
#endif
ERRDEF(STRGSRV,	"invalid replacement value (a %s)")
ERRDEF(PACKNOINT,	"number has no integer representation")
ERRDEF(PACKISZ,	"integral size (%d) out of limits [1,%d]")
ERRDEF(PACKCSZ,	"missing size for format option " LUA_QL("c"))
ERRDEF(PACKOPT,	"invalid format option " LUA_QL("%c"))
ERRDEF(PACKXOPT,	"invalid next option for option " LUA_QL("X"))
ERRDEF(PACKALGN,	"format asks for alignment not power of 2")
ERRDEF(PACKLONG,	"result too long")
ERRDEF(PACKIOV,	"integer overflow")
ERRDEF(PACKUOV,	"unsigned overflow")
ERRDEF(PACKSLEN,	"string longer than given size")
ERRDEF(PACKSFIT,	"string length does not fit in given size")
ERRDEF(PACKZERO,	"string contains zeros")
ERRDEF(PACKVAR,	"variable-length format")
ERRDEF(PACKBIG,	"format result too large")
ERRDEF(PACKIFIT,	"%d-byte integer does not fit into Lua Integer")
ERRDEF(PACKPOS,	"initial position out of string")
ERRDEF(PACKSHRT,	"data string too short")
ERRDEF(PACKZSTR,	"unfinished string for format " LUA_QL("z"))
ERRDEF(BADMODN,	"name conflict for module " LUA_QS)
#if LJ_HASJIT
ERRDEF(JITPROT,	"runtime code generation failed, restricted kernel?")
ERRDEF(NOJIT,	"JIT compiler disabled")
#elif defined(LJ_ARCH_NOJIT)
ERRDEF(NOJIT,	"no JIT compiler for this architecture (yet)")
#else
ERRDEF(NOJIT,	"JIT compiler permanently disabled by build option")
#endif
ERRDEF(JITOPT,	"unknown or malformed optimization flag " LUA_QS)

/* Lexer/parser errors. */
#if LJ_55
ERRDEF(XMODE,	"attempt to load a %s chunk (mode is " LUA_QS ")")
#else
ERRDEF(XMODE,	"attempt to load chunk with wrong mode")
#endif
#if LJ_55
ERRDEF(XNEAR,	"%s near %s")
#else
ERRDEF(XNEAR,	"%s near " LUA_QS)
#endif
ERRDEF(XLINES,	"chunk has too many lines")
ERRDEF(XLEVELS,	"chunk has too many syntax levels")
ERRDEF(XNUMBER,	"malformed number")
#if LJ_55
ERRDEF(XLSTR,	"unfinished long string (starting at line %d)")
ERRDEF(XLCOM,	"unfinished long comment (starting at line %d)")
#else
ERRDEF(XLSTR,	"unfinished long string")
ERRDEF(XLCOM,	"unfinished long comment")
#endif
ERRDEF(XSTR,	"unfinished string")
ERRDEF(XESC,	"invalid escape sequence")
#if LJ_55
ERRDEF(XHEXESC,	"hexadecimal digit expected")
ERRDEF(XDECESC,	"decimal escape too large")
ERRDEF(XUTF8ESC,	"UTF-8 value too large")
ERRDEF(XUOPEN,	"missing " LUA_QL("{"))
ERRDEF(XUCLOSE,	"missing " LUA_QL("}"))
#endif
ERRDEF(XLDELIM,	"invalid long string delimiter")
ERRDEF(XTOKEN,	LUA_QS " expected")
ERRDEF(XJUMP,	"control structure too long")
ERRDEF(XSLOTS,	"function or expression too complex")
ERRDEF(XLIMC,	"chunk has more than %d local variables")
ERRDEF(XLIMM,	"main function has more than %d %s")
ERRDEF(XLIMF,	"function at line %d has more than %d %s")
ERRDEF(XMATCH,	LUA_QS " expected (to close " LUA_QS " at line %d)")
ERRDEF(XFIXUP,	"function too long for return fixup")
ERRDEF(XPARAM,	"<name> or " LUA_QL("...") " expected")
#if !LJ_52
ERRDEF(XAMBIG,	"ambiguous syntax (function call x new statement)")
#endif
ERRDEF(XFUNARG,	"function arguments expected")
ERRDEF(XSYMBOL,	"unexpected symbol")
ERRDEF(XDOTS,	"cannot use " LUA_QL("...") " outside a vararg function")
ERRDEF(XSYNTAX,	"syntax error")
ERRDEF(XFOR,	LUA_QL("=") " or " LUA_QL("in") " expected")
#if LJ_55
ERRDEF(XBREAK,	"break outside loop")
#else
ERRDEF(XBREAK,	"no loop to break")
#endif
ERRDEF(XCONT,	"no loop to continue")
#if LJ_55
ERRDEF(XLUNDEF,	"no visible label " LUA_QS " for <goto> at line %d")
ERRDEF(XLDUP,	"label " LUA_QS " already defined on line %d")
ERRDEF(XGSCOPE,	"<goto %s> at line %d jumps into the scope of " LUA_QS)
#else
ERRDEF(XLUNDEF,	"undefined label " LUA_QS)
ERRDEF(XLDUP,	"duplicate label " LUA_QS)
ERRDEF(XGSCOPE,	"<goto %s> jumps into the scope of local " LUA_QS)
#endif
ERRDEF(XCSCOPE,	"<continue> jumps into the scope of local " LUA_QS)
ERRDEF(XCONSTA,	"attempt to assign to const variable " LUA_QS)
ERRDEF(XCONSTR,	"attempt to re-declare const variable " LUA_QS)
ERRDEF(XCLOSE,	"variable " LUA_QS " got a non-closable value")
ERRDEF(XATTRIB,	"unknown attribute " LUA_QS)
ERRDEF(XTBCMULT,	"multiple to-be-closed variables in local list")
ERRDEF(XGTBC,	"global variables cannot be to-be-closed")
ERRDEF(XGUNDECL,	"variable " LUA_QS " not declared")
ERRDEF(XGDEF,	"global " LUA_QS " already defined")
ERRDEF(XENV,	"cannot assign a %s value to _ENV")
ERRDEF(XLINEDIR,	"malformed line number directive")

/* Bytecode reader errors. */
ERRDEF(BCFMT,	"cannot load incompatible bytecode")
ERRDEF(BCBAD,	"cannot load malformed bytecode")

#if LJ_HASFFI
/* FFI errors. */
ERRDEF(FFI_INVTYPE,	"invalid C type")
ERRDEF(FFI_INVSIZE,	"size of C type is unknown or too large")
ERRDEF(FFI_BADSCL,	"bad storage class")
ERRDEF(FFI_DECLSPEC,	"declaration specifier expected")
ERRDEF(FFI_BADTAG,	"undeclared or implicit tag " LUA_QS)
ERRDEF(FFI_REDEF,	"attempt to redefine " LUA_QS)
ERRDEF(FFI_NUMPARAM,	"wrong number of type parameters")
ERRDEF(FFI_INITOV,	"too many initializers for " LUA_QS)
ERRDEF(FFI_BADCONV,	"cannot convert " LUA_QS " to " LUA_QS)
ERRDEF(FFI_BADLEN,	"attempt to get length of " LUA_QS)
ERRDEF(FFI_BADCONCAT,	"attempt to concatenate " LUA_QS " and " LUA_QS)
ERRDEF(FFI_BADARITH,	"attempt to perform arithmetic on " LUA_QS " and " LUA_QS)
ERRDEF(FFI_BADCOMP,	"attempt to compare " LUA_QS " with " LUA_QS)
ERRDEF(FFI_BADCALL,	LUA_QS " is not callable")
ERRDEF(FFI_NUMARG,	"wrong number of arguments for function call")
ERRDEF(FFI_BADMEMBER,	LUA_QS " has no member named " LUA_QS)
ERRDEF(FFI_BADIDX,	LUA_QS " cannot be indexed")
ERRDEF(FFI_BADIDXW,	LUA_QS " cannot be indexed with " LUA_QS)
ERRDEF(FFI_BADMM,	LUA_QS " has no " LUA_QS " metamethod")
ERRDEF(FFI_WRCONST,	"attempt to write to constant location")
ERRDEF(FFI_NODECL,	"missing declaration for symbol " LUA_QS)
ERRDEF(FFI_BADCBACK,	"bad callback")
#if LJ_OS_NOJIT
ERRDEF(FFI_CBACKOV,	"no support for callbacks on this OS")
#else
ERRDEF(FFI_CBACKOV,	"too many callbacks")
#endif
ERRDEF(FFI_NYIPACKBIT,	"NYI: packed bit fields")
ERRDEF(FFI_NYICALL,	"NYI: cannot call this C function (yet)")
#endif

#if LJ_HASBUFFER
/* String buffer errors. */
ERRDEF(BUFFER_SELF,	"cannot put buffer into itself")
ERRDEF(BUFFER_BADOPT,	"bad options table")
ERRDEF(BUFFER_BADENC,	"cannot serialize " LUA_QS)
ERRDEF(BUFFER_BADDEC,	"cannot deserialize tag 0x%02x")
ERRDEF(BUFFER_BADDICTX,	"cannot deserialize dictionary index %d")
ERRDEF(BUFFER_DEPTH,	"too deep to serialize")
ERRDEF(BUFFER_DUPKEY,	"duplicate table key")
ERRDEF(BUFFER_EOB,	"unexpected end of buffer")
ERRDEF(BUFFER_LEFTOV,	"left-over data in buffer")
#endif

#undef ERRDEF

/* Detecting unused error messages:
   awk -F, '/^ERRDEF/ { gsub(/ERRDEF./, ""); printf "grep -q LJ_ERR_%s *.[ch] || echo %s\n", $1, $1}' lj_errmsg.h | sh
*/
