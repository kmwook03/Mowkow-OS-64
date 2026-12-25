# Each architecture generates its own qstr, module and GC root tables.
UPY64 = $(UNIX64_DIR)/python
UPY64_PORT = $(UPY64)/main.c $(UPY64)/files.c
UPY64_QSTR = $(filter-out $(MPY_PY_DIR)/nlr%.c,$(MPY_CORE_SRCS)) $(UPY64_PORT)
UPY64_SHARED = $(MPY_DIR)/shared/runtime/interrupt_char.c $(MPY_DIR)/shared/runtime/gchelper_generic.c
UPY64_LOCAL = $(UPY64_PORT) $(SRC64_DIR)/mpport/mpport_headers64.c \
	$(UNIX64_DIR)/bin/lib.c $(SRC64_DIR)/lib/kstring64.c
UPY64_CONFIG = $(SRC64_DIR)/mpport/mpconfigport.h $(SRC64_DIR)/mpport/mphalport.h \
	64bit/mk/unix_python.mk 64bit/mk/micropython.mk

# $(1) architecture, $(2) compiler, $(3) target options, $(4) math implementation.
define UPY64_RULES
UPY64_$(1) = $(UNIX64_BUILD)/$(1)/python
UPY64_$(1)_INC = -I$(SRC64_DIR)/mpport -I$(UNIX64_DIR)/bin -I$$(UNIX64_$(1)_INCLUDE) \
	-I$(SRC64_DIR)/mpport/libc -idirafter $(SRC64_DIR)/include -I$$(UPY64_$(1))
UPY64_$(1)_FLAGS = -Os -ffreestanding -fno-pic -fno-pie -fno-stack-protector \
	-fno-asynchronous-unwind-tables -ffunction-sections -fdata-sections -DNDEBUG -DUNIX64_KSTRING \
	$(3) $$(UPY64_$(1)_INC) -isystem $(MPY_DIR) -isystem $(MPY_PY_DIR)
UPY64_$(1)_GEN = $$(addprefix $$(UPY64_$(1))/genhdr/,qstrdefs.generated.h \
	moduledefs.h root_pointers.h)
UPY64_$(1)_CORE = $$(addprefix $$(UPY64_$(1))/,$$(patsubst %.c,%.o,$$(MPY_CORE_SRCS) $$(UPY64_SHARED)))
UPY64_$(1)_PORT = $$(addprefix $$(UPY64_$(1))/,$$(patsubst %.c,%.o,$$(UPY64_LOCAL) \
	$(SRC64_DIR)/mpport/libc/$(4).c))
UPY64_$(1)_OBJS = $$(UPY64_$(1)_CORE) $$(UPY64_$(1)_PORT)

$$(UPY64_$(1))/genhdr/mpversion.h :
	@$$(MKDIR) $$(dir $$@)
	$$(PYTHON) $(MPY_PY_DIR)/makeversionhdr.py $$@

$$(UPY64_$(1))/sources.i : $$(UPY64_QSTR) $$(UPY64_CONFIG) \
	$$(UNIX64_$(1)_LIB)/syscall64.o $$(UPY64_$(1))/genhdr/mpversion.h
	$(2) $$(subst -isystem ,-I,$$(UPY64_$(1)_FLAGS)) -DNO_QSTR -E $$(UPY64_QSTR) > $$@

$$(UPY64_$(1))/%.collected : $$(UPY64_$(1))/sources.i
	$$(PYTHON) $(MPY_PY_DIR)/makeqstrdefs.py split $$* $$< $$(dir $$@)$$* _
	$$(PYTHON) $(MPY_PY_DIR)/makeqstrdefs.py cat $$* _ $$(dir $$@)$$* $$@

$$(UPY64_$(1))/genhdr/qstrdefs.generated.h : $$(UPY64_$(1))/qstr.collected $(MPY_PY_DIR)/qstrdefs.h \
	$$(UPY64_CONFIG)
	cat $(MPY_PY_DIR)/qstrdefs.h $$< | sed 's/^Q(.*)/"&"/' | \
		$(2) -E $$(subst -isystem ,-I,$$(UPY64_$(1)_FLAGS)) -DNO_QSTR - | \
		sed 's/^"\(Q(.*)\)"/\1/' > $$@.i
	$$(PYTHON) $(MPY_PY_DIR)/makeqstrdata.py $$@.i > $$@.tmp && mv $$@.tmp $$@

$$(UPY64_$(1))/genhdr/moduledefs.h : $$(UPY64_$(1))/module.collected
	$$(PYTHON) $(MPY_PY_DIR)/makemoduledefs.py $$< > $$@

$$(UPY64_$(1))/genhdr/root_pointers.h : $$(UPY64_$(1))/root_pointer.collected
	$$(PYTHON) $(MPY_PY_DIR)/make_root_pointers.py $$< > $$@

$$(UPY64_$(1)_CORE) : UPY_WARN = $$(VENDOR64_WARNINGS)
$$(UPY64_$(1)_PORT) : UPY_WARN = $$(WARN64_CFLAGS)
$$(UPY64_$(1)_OBJS) : $$(UPY64_$(1))/%.o : %.c $$(UPY64_CONFIG) $$(UPY64_$(1)_GEN)
	@$$(MKDIR) $$(dir $$@)
	$(2) $$(UPY64_$(1)_FLAGS) $$(UPY_WARN) -MMD -MP -c $$< -o $$@

$(UNIX64_BUILD)/$(1)/bin/python.elf : $$(UNIX64_$(1)_LIB)/crt1.o \
	$$(UPY64_$(1)_OBJS) $$(UNIX64_$(1)_LIB)/syscall64.o $$(UNIX64_$(1)_LIB)/unix64.ld
	@$$(MKDIR) $$(dir $$@)
	$(2) $(3) -nostdlib -static -Wl,-z,noexecstack,--gc-sections \
		-Wl,-T,$$(UNIX64_$(1)_LIB)/unix64.ld -o $$@ $$(filter %.o,$$^) -lgcc

-include $$(UPY64_$(1)_OBJS:.o=.d)
endef

$(eval $(call UPY64_RULES,x86_64,$(X64_CC),-mno-red-zone,math))
$(eval $(call UPY64_RULES,aarch64,$(A64_CC),-mno-outline-atomics -mstrict-align,math_aarch64))

unix64-bin : $(foreach a,x86_64 aarch64,$(UNIX64_BUILD)/$(a)/bin/python.elf)
$(ROOTFS64)/bin/python $(ROOTFS64)/bin/파이썬 : $(UNIX64_BUILD)/x86_64/bin/python.elf
	install -D -m 0755 $< $@
$(IMG64_FILE) : $(ROOTFS64)/bin/python $(ROOTFS64)/bin/파이썬

mpy-qstr : $(UPY64_x86_64_GEN)

aarch64-mpy-foundation : $(UNIX64_BUILD)/aarch64/bin/python.elf
	@$(A64_NM) $< | grep -q ' T nlr_push$$'
	@$(A64_NM) $< | grep -q ' T nlr_jump$$'
