# ---------------------------------------------------------------------------
# 커널에 넣는 MicroPython (third_party/micropython, 포팅 계층은 64bit/src64/mpport)
#
# 업스트림 소스는 그대로 쓰고, 빌드만 여기서 다시 짠다. 업스트림 py/py.mk를
# 그대로 부르지 않는 이유는 우리 툴체인 옵션(-ffreestanding, -mno-red-zone,
# 크로스 컴파일러)을 쓰면서 필요한 파일만 고르기 위해서다.
#
# mk/x86_64.mk가 여기서 만든 MPY_* 오브젝트 목록을 커널에 링크하므로, 루트
# Makefile은 이 파일을 mk/x86_64.mk보다 먼저 include한다.
# ---------------------------------------------------------------------------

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

# qstr 수집 대상. shared/runtime/pyexec.c는 MP_QSTR_ 토큰(MP_QSTR___file__ 등)을
# 쓰고, shared/readline/readline.c는 기록 버퍼용 MP_REGISTER_ROOT_POINTER()가
# 있다. 둘 다 훑지 않으면 qstrdefs.generated.h / genhdr/root_pointers.h에
# 빠진 채로 생성된다.
# src64/mpport/modmowio.c는 MP_REGISTER_MODULE과 MP_QSTR_를 쓰므로 여기도
# 훑어야 한다. 안 그러면 mowio가 genhdr/moduledefs.h에 안 들어가 import가
# 실패한다. 나머지 포팅 파일에는 아직 그런 토큰이 없다.
MPY_QSTR_SRCS = $(filter-out $(MPY_PY_DIR)/nlr%.c, $(MPY_CORE_SRCS)) \
	$(MPY_DIR)/shared/runtime/pyexec.c \
	$(MPY_DIR)/shared/readline/readline.c \
	$(SRC64_DIR)/mpport/modmowio.c

# mpport_headers64.c directly audits config/libc/HAL/private headers under the
# strict port policy, even when vendor system headers would suppress them.
MPY_PORT_SRCS = $(wildcard $(SRC64_DIR)/mpport/*.c) $(wildcard $(SRC64_DIR)/mpport/libc/*.c)

MPY_GEN_DIR = $(BUILD64_DIR)/mpgen
# 코어 파일들이 "genhdr/xxx.h" 꼴로 include한다(업스트림 관례). 그래서 생성한
# 헤더는 -I 경로 아래 genhdr/ 디렉터리에 있어야 한다.
MPY_GENHDR_DIR = $(MPY_GEN_DIR)/genhdr
MPY_OBJS_DIR = $(BUILD64_DIR)/upy

MPY_OBJS = $(patsubst $(MPY_PY_DIR)/%.c, $(MPY_OBJS_DIR)/%.o, $(MPY_CORE_SRCS))
MPY_PORT_OBJS = $(patsubst $(SRC64_DIR)/mpport/%.c, $(MPY_OBJS_DIR)/mpport/%.o, $(MPY_PORT_SRCS))

# gchelper_generic.c: gc_collect()가 쓰는 레지스터 저장 + 스택 훑기. x86_64용
#   경로가 이미 있어서 아키텍처별 어셈블리를 새로 쓸 필요가 없다.
# pyexec.c: REPL 루프 자체(pyexec_friendly_repl, python_porting.md Stage 2).
# interrupt_char.c: pyexec의 Ctrl-C 처리.
# readline.c: pyexec가 쓰는 줄 편집기.
# 넷 다 업스트림 그대로 쓴다.
MPY_SHARED_OBJS = $(MPY_OBJS_DIR)/shared/runtime/gchelper_generic.o \
	$(MPY_OBJS_DIR)/shared/runtime/pyexec.o \
	$(MPY_OBJS_DIR)/shared/runtime/interrupt_char.o \
	$(MPY_OBJS_DIR)/shared/readline/readline.o

# Mark upstream headers as system headers.  Port sources still use the strict
# first-party warning policy, while diagnostics originating in vendor headers
# stay in the vendor lane.
MPY_BASE_INCLUDES = -I$(SRC64_DIR)/mpport -I$(SRC64_DIR)/mpport/libc \
	-isystem $(MPY_DIR) -isystem $(MPY_PY_DIR)
MPY_INCLUDES = $(MPY_BASE_INCLUDES) -I$(MPY_GEN_DIR)
MPY_QSTR_INCLUDES = -I$(SRC64_DIR)/mpport -I$(SRC64_DIR)/mpport/libc \
	-I$(MPY_DIR) -I$(MPY_PY_DIR) -I$(MPY_GEN_DIR)
MPY_VENDOR_CFLAGS = $(X64_BASE_CFLAGS) $(VENDOR64_WARNINGS) $(MPY_INCLUDES)
MPY_PORT_CFLAGS = $(X64_CFLAGS) $(MPY_INCLUDES)
# qstr preprocessing consumes vendor and port sources in one invocation.  It
# does not compile objects, so use the vendor warning policy here.
MPY_QSTR_CFLAGS = $(X64_BASE_CFLAGS) $(VENDOR64_WARNINGS) \
	$(MPY_QSTR_INCLUDES) -DNO_QSTR

MPY_GENHDRS = $(MPY_GENHDR_DIR)/qstrdefs.generated.h \
	$(MPY_GENHDR_DIR)/moduledefs.h \
	$(MPY_GENHDR_DIR)/root_pointers.h

# -- qstr / module / root-pointer 코드 생성 (python_porting.md Stage 1.4) --
$(MPY_GENHDR_DIR)/mpversion.h :
	@$(MKDIR) $(MPY_GENHDR_DIR)
	$(PYTHON) $(MPY_PY_DIR)/makeversionhdr.py $@

$(MPY_GEN_DIR)/qstr.i.last : $(MPY_QSTR_SRCS) $(SRC64_DIR)/mpport/mpconfigport.h | $(MPY_GENHDR_DIR)/mpversion.h
	@$(MKDIR) $(MPY_GEN_DIR)
	$(PYTHON) $(MPY_PY_DIR)/makeqstrdefs.py pp $(X64_CC) -E output $@ \
		cflags $(MPY_QSTR_CFLAGS) cxxflags \
		sources $(MPY_QSTR_SRCS) \
		dependencies $(SRC64_DIR)/mpport/mpconfigport.h \
		changed_sources $(MPY_QSTR_SRCS)

$(MPY_GEN_DIR)/qstr.split : $(MPY_GEN_DIR)/qstr.i.last
	$(PYTHON) $(MPY_PY_DIR)/makeqstrdefs.py split qstr $< $(MPY_GEN_DIR)/qstr _
	touch $@

$(MPY_GEN_DIR)/qstrdefs.collected.h : $(MPY_GEN_DIR)/qstr.split
	$(PYTHON) $(MPY_PY_DIR)/makeqstrdefs.py cat qstr _ $(MPY_GEN_DIR)/qstr $@

$(MPY_GEN_DIR)/module.split : $(MPY_GEN_DIR)/qstr.i.last
	$(PYTHON) $(MPY_PY_DIR)/makeqstrdefs.py split module $< $(MPY_GEN_DIR)/module _
	touch $@

$(MPY_GEN_DIR)/moduledefs.collected : $(MPY_GEN_DIR)/module.split
	$(PYTHON) $(MPY_PY_DIR)/makeqstrdefs.py cat module _ $(MPY_GEN_DIR)/module $@

$(MPY_GEN_DIR)/root_pointer.split : $(MPY_GEN_DIR)/qstr.i.last
	$(PYTHON) $(MPY_PY_DIR)/makeqstrdefs.py split root_pointer $< $(MPY_GEN_DIR)/root_pointer _
	touch $@

$(MPY_GEN_DIR)/root_pointers.collected : $(MPY_GEN_DIR)/root_pointer.split
	$(PYTHON) $(MPY_PY_DIR)/makeqstrdefs.py cat root_pointer _ $(MPY_GEN_DIR)/root_pointer $@

$(MPY_GENHDR_DIR)/qstrdefs.generated.h : $(MPY_GEN_DIR)/qstrdefs.collected.h $(MPY_PY_DIR)/qstrdefs.h $(MPY_PY_DIR)/makeqstrdata.py
	@$(MKDIR) $(MPY_GENHDR_DIR)
	cat $(MPY_PY_DIR)/qstrdefs.h $(MPY_GEN_DIR)/qstrdefs.collected.h | sed 's/^Q(.*)/"&"/' | $(X64_CC) -E $(MPY_QSTR_CFLAGS) - | sed 's/^"\(Q(.*)\)"/\1/' > $(MPY_GEN_DIR)/qstrdefs.preprocessed.h
	$(PYTHON) $(MPY_PY_DIR)/makeqstrdata.py $(MPY_GEN_DIR)/qstrdefs.preprocessed.h > $@

$(MPY_GENHDR_DIR)/moduledefs.h : $(MPY_GEN_DIR)/moduledefs.collected $(MPY_PY_DIR)/makemoduledefs.py
	@$(MKDIR) $(MPY_GENHDR_DIR)
	$(PYTHON) $(MPY_PY_DIR)/makemoduledefs.py $< > $@

$(MPY_GENHDR_DIR)/root_pointers.h : $(MPY_GEN_DIR)/root_pointers.collected $(MPY_PY_DIR)/make_root_pointers.py
	@$(MKDIR) $(MPY_GENHDR_DIR)
	$(PYTHON) $(MPY_PY_DIR)/make_root_pointers.py $< > $@

mpy-qstr : $(MPY_GENHDRS)

# -- 컴파일 (코어 / 포팅 계층 / 공용 런타임) --
$(MPY_OBJS_DIR)/%.o : $(MPY_PY_DIR)/%.c $(SRC64_DIR)/mpport/mpconfigport.h | $(MPY_GENHDRS)
	@$(MKDIR) $(dir $@)
	$(X64_CC) $(MPY_VENDOR_CFLAGS) $(X64_DEPFLAGS) -c $< -o $@

# The compiler proper runs once per script or REPL line: small, not fast.
$(addprefix $(MPY_OBJS_DIR)/,lexer.o parse.o scope.o compile.o emitcommon.o emitbc.o) : \
	MPY_VENDOR_CFLAGS += -Os

$(MPY_OBJS_DIR)/mpport/%.o : $(SRC64_DIR)/mpport/%.c $(SRC64_DIR)/mpport/mpconfigport.h | $(MPY_GENHDRS)
	@$(MKDIR) $(dir $@)
	$(X64_CC) $(MPY_PORT_CFLAGS) $(X64_DEPFLAGS) -c $< -o $@

$(MPY_OBJS_DIR)/shared/runtime/%.o : $(MPY_DIR)/shared/runtime/%.c $(SRC64_DIR)/mpport/mpconfigport.h | $(MPY_GENHDRS)
	@$(MKDIR) $(dir $@)
	$(X64_CC) $(MPY_VENDOR_CFLAGS) $(X64_DEPFLAGS) -c $< -o $@

$(MPY_OBJS_DIR)/shared/readline/%.o : $(MPY_DIR)/shared/readline/%.c $(SRC64_DIR)/mpport/mpconfigport.h | $(MPY_GENHDRS)
	@$(MKDIR) $(dir $@)
	$(X64_CC) $(MPY_VENDOR_CFLAGS) $(X64_DEPFLAGS) -c $< -o $@

# -- AArch64 build instance (M9a) --
#
# Source inventories above are shared deliberately, but generated headers and
# objects must never be shared with x86_64.  A64_CFLAGS is defined by
# aarch64.mk (included after this file); recursive expansion resolves it when
# the recipes run.  Only MicroPython/mpport drops -mgeneral-regs-only so the
# compiler may use FP/SIMD.  The ordinary AArch64 kernel keeps that flag.
A64_MPY_GEN_DIR = $(BUILD64_DIR)/aarch64-mpgen
A64_MPY_GENHDR_DIR = $(A64_MPY_GEN_DIR)/genhdr
A64_MPY_OBJS_DIR = $(BUILD64_DIR)/aarch64-upy

A64_MPY_OBJS = $(patsubst $(MPY_PY_DIR)/%.c, $(A64_MPY_OBJS_DIR)/%.o, $(MPY_CORE_SRCS))

# libc/math.c contains the established x86 SSE2/x87 implementation.  AArch64
# uses math_aarch64.c instead, keeping both implementations isolated.
A64_MPY_PORT_SRCS = $(filter-out $(SRC64_DIR)/mpport/libc/math.c,$(MPY_PORT_SRCS))
A64_MPY_PORT_OBJS = $(patsubst $(SRC64_DIR)/mpport/%.c, \
	$(A64_MPY_OBJS_DIR)/mpport/%.o, $(A64_MPY_PORT_SRCS))
A64_MPY_SHARED_OBJS = $(A64_MPY_OBJS_DIR)/shared/runtime/gchelper_generic.o \
	$(A64_MPY_OBJS_DIR)/shared/runtime/pyexec.o \
	$(A64_MPY_OBJS_DIR)/shared/runtime/interrupt_char.o \
	$(A64_MPY_OBJS_DIR)/shared/readline/readline.o
A64_MPY_LINK_OBJS = $(A64_MPY_OBJS) $(A64_MPY_PORT_OBJS) $(A64_MPY_SHARED_OBJS)
A64_MPY_FOUNDATION_OBJ = $(A64_MPY_OBJS_DIR)/micropython-foundation.o
A64_MPY_FOUNDATION_MAP = $(A64_MPY_OBJS_DIR)/micropython-foundation.map

A64_MPY_INCLUDES = $(MPY_BASE_INCLUDES) -I$(A64_MPY_GEN_DIR)
A64_MPY_QSTR_INCLUDES = -I$(SRC64_DIR)/mpport \
	-I$(SRC64_DIR)/mpport/libc -I$(MPY_DIR) -I$(MPY_PY_DIR) \
	-I$(A64_MPY_GEN_DIR)
A64_MPY_BASE_CFLAGS = $(filter-out -mgeneral-regs-only -MMD -MP,\
	$(A64_BASE_CFLAGS)) $(A64_MPY_INCLUDES)
A64_MPY_VENDOR_CFLAGS = $(A64_MPY_BASE_CFLAGS) $(VENDOR64_WARNINGS)
A64_MPY_PORT_CFLAGS = $(A64_MPY_BASE_CFLAGS) $(WARN64_CFLAGS)
A64_MPY_QSTR_CFLAGS = $(filter-out -mgeneral-regs-only -MMD -MP,\
	$(A64_BASE_CFLAGS)) $(A64_MPY_QSTR_INCLUDES) $(VENDOR64_WARNINGS) \
	-DNO_QSTR
A64_MPY_GENHDRS = $(A64_MPY_GENHDR_DIR)/qstrdefs.generated.h \
	$(A64_MPY_GENHDR_DIR)/moduledefs.h \
	$(A64_MPY_GENHDR_DIR)/root_pointers.h

$(A64_MPY_GENHDR_DIR)/mpversion.h :
	@$(MKDIR) $(A64_MPY_GENHDR_DIR)
	$(PYTHON) $(MPY_PY_DIR)/makeversionhdr.py $@

$(A64_MPY_GEN_DIR)/qstr.i.last : $(MPY_QSTR_SRCS) $(SRC64_DIR)/mpport/mpconfigport.h | $(A64_MPY_GENHDR_DIR)/mpversion.h
	@$(MKDIR) $(A64_MPY_GEN_DIR)
	$(PYTHON) $(MPY_PY_DIR)/makeqstrdefs.py pp $(A64_CC) -E output $@ \
		cflags $(A64_MPY_QSTR_CFLAGS) cxxflags \
		sources $(MPY_QSTR_SRCS) \
		dependencies $(SRC64_DIR)/mpport/mpconfigport.h \
		changed_sources $(MPY_QSTR_SRCS)

$(A64_MPY_GEN_DIR)/qstr.split : $(A64_MPY_GEN_DIR)/qstr.i.last
	$(PYTHON) $(MPY_PY_DIR)/makeqstrdefs.py split qstr $< $(A64_MPY_GEN_DIR)/qstr _
	touch $@

$(A64_MPY_GEN_DIR)/qstrdefs.collected.h : $(A64_MPY_GEN_DIR)/qstr.split
	$(PYTHON) $(MPY_PY_DIR)/makeqstrdefs.py cat qstr _ $(A64_MPY_GEN_DIR)/qstr $@

$(A64_MPY_GEN_DIR)/module.split : $(A64_MPY_GEN_DIR)/qstr.i.last
	$(PYTHON) $(MPY_PY_DIR)/makeqstrdefs.py split module $< $(A64_MPY_GEN_DIR)/module _
	touch $@

$(A64_MPY_GEN_DIR)/moduledefs.collected : $(A64_MPY_GEN_DIR)/module.split
	$(PYTHON) $(MPY_PY_DIR)/makeqstrdefs.py cat module _ $(A64_MPY_GEN_DIR)/module $@

$(A64_MPY_GEN_DIR)/root_pointer.split : $(A64_MPY_GEN_DIR)/qstr.i.last
	$(PYTHON) $(MPY_PY_DIR)/makeqstrdefs.py split root_pointer $< $(A64_MPY_GEN_DIR)/root_pointer _
	touch $@

$(A64_MPY_GEN_DIR)/root_pointers.collected : $(A64_MPY_GEN_DIR)/root_pointer.split
	$(PYTHON) $(MPY_PY_DIR)/makeqstrdefs.py cat root_pointer _ $(A64_MPY_GEN_DIR)/root_pointer $@

$(A64_MPY_GENHDR_DIR)/qstrdefs.generated.h : $(A64_MPY_GEN_DIR)/qstrdefs.collected.h $(MPY_PY_DIR)/qstrdefs.h $(MPY_PY_DIR)/makeqstrdata.py
	@$(MKDIR) $(A64_MPY_GENHDR_DIR)
	cat $(MPY_PY_DIR)/qstrdefs.h $(A64_MPY_GEN_DIR)/qstrdefs.collected.h | sed 's/^Q(.*)/"&"/' | $(A64_CC) -E $(A64_MPY_QSTR_CFLAGS) - | sed 's/^"\(Q(.*)\)"/\1/' > $(A64_MPY_GEN_DIR)/qstrdefs.preprocessed.h
	$(PYTHON) $(MPY_PY_DIR)/makeqstrdata.py $(A64_MPY_GEN_DIR)/qstrdefs.preprocessed.h > $@

$(A64_MPY_GENHDR_DIR)/moduledefs.h : $(A64_MPY_GEN_DIR)/moduledefs.collected $(MPY_PY_DIR)/makemoduledefs.py
	@$(MKDIR) $(A64_MPY_GENHDR_DIR)
	$(PYTHON) $(MPY_PY_DIR)/makemoduledefs.py $< > $@

$(A64_MPY_GENHDR_DIR)/root_pointers.h : $(A64_MPY_GEN_DIR)/root_pointers.collected $(MPY_PY_DIR)/make_root_pointers.py
	@$(MKDIR) $(A64_MPY_GENHDR_DIR)
	$(PYTHON) $(MPY_PY_DIR)/make_root_pointers.py $< > $@

$(A64_MPY_OBJS_DIR)/%.o : $(MPY_PY_DIR)/%.c $(SRC64_DIR)/mpport/mpconfigport.h | $(A64_MPY_GENHDRS)
	@$(MKDIR) $(dir $@)
	$(A64_CC) $(A64_MPY_VENDOR_CFLAGS) -MMD -MP -c $< -o $@

$(A64_MPY_OBJS_DIR)/mpport/%.o : $(SRC64_DIR)/mpport/%.c $(SRC64_DIR)/mpport/mpconfigport.h | $(A64_MPY_GENHDRS)
	@$(MKDIR) $(dir $@)
	$(A64_CC) $(A64_MPY_PORT_CFLAGS) -MMD -MP -c $< -o $@

$(A64_MPY_OBJS_DIR)/shared/runtime/%.o : $(MPY_DIR)/shared/runtime/%.c $(SRC64_DIR)/mpport/mpconfigport.h | $(A64_MPY_GENHDRS)
	@$(MKDIR) $(dir $@)
	$(A64_CC) $(A64_MPY_VENDOR_CFLAGS) -MMD -MP -c $< -o $@

$(A64_MPY_OBJS_DIR)/shared/readline/%.o : $(MPY_DIR)/shared/readline/%.c $(SRC64_DIR)/mpport/mpconfigport.h | $(A64_MPY_GENHDRS)
	@$(MKDIR) $(dir $@)
	$(A64_CC) $(A64_MPY_VENDOR_CFLAGS) -MMD -MP -c $< -o $@

$(A64_MPY_FOUNDATION_OBJ) : $(A64_MPY_LINK_OBJS)
	$(A64_LD) -r -Map=$(A64_MPY_FOUNDATION_MAP) -o $@ $(A64_MPY_LINK_OBJS)

$(A64_MPY_OBJS_DIR)/nlr-selection.ok : $(A64_MPY_FOUNDATION_OBJ)
	@grep -q 'nlraarch64.o' $(A64_MPY_FOUNDATION_MAP)
	@$(A64_NM) $(A64_MPY_FOUNDATION_OBJ) | grep -q ' T nlr_push$$'
	@$(A64_NM) $(A64_MPY_FOUNDATION_OBJ) | grep -q ' T nlr_jump$$'
	@if $(A64_NM) $(A64_MPY_OBJS_DIR)/nlrx64.o | grep -q ' T nlr_push$$'; then \
		echo "error: x64 NLR selected in AArch64 MicroPython build"; exit 1; \
	fi
	@touch $@

aarch64-mpy-foundation : $(A64_MPY_GENHDRS) $(A64_MPY_FOUNDATION_OBJ) \
	$(A64_MPY_OBJS_DIR)/nlr-selection.ok
