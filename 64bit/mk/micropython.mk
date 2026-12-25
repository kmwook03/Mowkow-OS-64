# third_party/micropython/py/py.mk의 PY_CORE_O_BASENAME과 같은 목록. 업스트림을
# 새로 받으면 손으로 맞춰 줘야 한다.
MPY_CORE_BASENAMES = \
	mpstate nlr nlrx86 nlrx64 nlrthumb nlraarch64 nlrmips nlrpowerpc nlrxtensa nlrrv32 \
	nlrrv64 nlrsetjmp malloc gc pystack qstr vstr mpprint unicode mpz reader lexer parse \
	scope compile emitcommon emitbc asmbase asmx64 emitnx64 asmx86 emitnx86 asmthumb \
	emitnthumb emitinlinethumb asmarm emitnarm asmxtensa emitnxtensa emitinlinextensa \
	emitnxtensawin asmrv32 emitnrv32 emitinlinerv32 emitndebug formatfloat parsenumbase \
	parsenum emitglue persistentcode runtime runtime_utils scheduler nativeglue pairheap \
	ringbuf cstack stackctrl argcheck warning profile map obj objarray objattrtuple objbool \
	objboundmeth objcell objclosure objcode objcomplex objdeque objdict objenumerate \
	objexcept objfilter objfloat objfun objgenerator objgetitemiter objint objint_longlong \
	objint_mpz objlist objmap objmodule objobject objpolyiter objproperty objnone \
	objnamedtuple objrange objreversed objringio objset objsingleton objslice objstr \
	objstrunicode objstringio objtemplate objtuple objtype objzip opmethods sequence stream \
	binary builtinimport builtinevex builtinhelp modarray modbuiltins modcollections modgc \
	modio modmath modcmath modmicropython modstring modstruct modsys moderrno modthread \
	modweakref vm bc showbc repl smallint frozenmod

MPY_CORE_SRCS = $(addprefix $(MPY_PY_DIR)/, $(addsuffix .c, $(MPY_CORE_BASENAMES)))
