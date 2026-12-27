# Separate source and image trees keep the freestanding app usable without mlibc.
UNANO64_STAGE = $(BUILD64_DIR)/unix-nano-upstream
UNANO64_PATCH = $(NANO64_DIR)/patches/0002-unix.patch
UNANO64_SOURCES = $(addprefix $(NANO64_DIR)/,curses64.c message64.c utf64.c \
	unix/files64.c unix/terminal64.c) $(SRC64_DIR)/lib/utf864.c
UNANO64_INPUTS = 64bit/mk/unix_nano.mk $(NANO64_MAKE_INPUTS)

.PHONY : unix64-nano-force
unix64-nano-force :

$(UNANO64_STAGE)/.prepared.json : $(NANO64_VENDOR_INPUTS) $(NANO64_PATCH) $(UNANO64_PATCH) \
	64bit/tools/prepare_nano64.py
	$(PYTHON) 64bit/tools/prepare_nano64.py --unix $(UNANO64_STAGE)

# $(1) architecture, $(2) compiler, $(3) mlibc sysroot, $(4) target flags.
define UNANO64_RULES
UNANO64_$(1) = $(UNIX64_BUILD)/$(1)/nano
UNANO64_$(1)_FLAGS = -DNANO_UNIX64 -D__mowkow__ -D_GNU_SOURCE -Os -ffreestanding \
	-fno-stack-protector -fno-pie -fno-pic -ffunction-sections -fdata-sections $(4) \
	-MMD -MP -nostdinc -I$(NANO64_DIR)/unix -I$(NANO64_DIR)/include -I$(NANO64_DIR) \
	-isystem $(3)/usr/include -isystem $$$$($(2) -print-file-name=include) \
	-idirafter $(SRC64_DIR)/include
UNANO64_$(1)_PORT = $$(addprefix $$(UNANO64_$(1))/,$$(UNANO64_SOURCES:.c=.o))
UNANO64_$(1)_CORE = $$(addprefix $$(UNANO64_$(1))/vendor/,$$(addsuffix .o,$$(NANO64_VENDOR_NAMES)))

.PHONY : unix64-nano-$(1)
unix64-nano-$(1) : $(UNIX64_BUILD)/$(1)/bin/nano.elf

ifeq ($(strip $(3)),)
$(UNIX64_BUILD)/$(1)/bin/nano.elf : unix64-nano-force
	@echo "Set the $(1) mlibc sysroot for nano"; exit 1
else
# A different sysroot may have older headers and archives.
$$(UNANO64_$(1))/.sysroot : unix64-nano-force
	@$$(MKDIR) $$(dir $$@)
	@if test ! -f $$@ || test "$$$$(cat $$@)" != "$(abspath $(3))"; then \
		echo "$(abspath $(3))" > $$@; \
	fi

$$(UNANO64_$(1)_PORT) $$(UNANO64_$(1)_CORE) : $$(UNANO64_$(1))/.sysroot \
	$(UNANO64_INPUTS) $(3)/usr/lib/libc.a

$$(UNANO64_$(1)_PORT) : $$(UNANO64_$(1))/%.o : %.c
	@$$(MKDIR) $$(dir $$@)
	$(2) $$(UNANO64_$(1)_FLAGS) $$(WARN64_CFLAGS) -c $$< -o $$@

$$(UNANO64_$(1)_CORE) : $$(UNANO64_$(1))/vendor/%.o : $(UNANO64_STAGE)/.prepared.json
	@$$(MKDIR) $$(dir $$@)
	$(2) $$(UNANO64_$(1)_FLAGS) -DHAVE_CONFIG_H $$(VENDOR64_WARNINGS) \
		-Werror=implicit-function-declaration -c $(UNANO64_STAGE)/src/$$*.c -o $$@

$(UNIX64_BUILD)/$(1)/bin/nano.elf : $$(UNANO64_$(1)_PORT) $$(UNANO64_$(1)_CORE) \
	$(3)/usr/lib/unix64.ld $(3)/usr/lib/crt1.o
	@$$(MKDIR) $$(dir $$@)
	$(2) $(4) -nostdlib -static -no-pie -Wl,-z,noexecstack,--gc-sections \
		-Wl,-T,$(3)/usr/lib/unix64.ld -o $$@ $(3)/usr/lib/crt1.o \
		$$$$($(2) -print-file-name=crtbegin.o) $$(UNANO64_$(1)_PORT) $$(UNANO64_$(1)_CORE) \
		-L$(3)/usr/lib -Wl,--start-group -lc -lgcc -Wl,--end-group \
		$$$$($(2) -print-file-name=crtend.o)

-include $$(UNANO64_$(1)_PORT:.o=.d) $$(UNANO64_$(1)_CORE:.o=.d)
endif
endef

$(eval $(call UNANO64_RULES,x86_64,$(X64_CC),$(UNIX64_LIBC_SYSROOT),-mno-red-zone))
$(eval $(call UNANO64_RULES,aarch64,$(A64_CC),$(UNIX64_A64_LIBC_SYSROOT),-mno-outline-atomics))

.PHONY : unix64-nano
unix64-nano : unix64-nano-x86_64 $(if $(UNIX64_A64_LIBC_SYSROOT),unix64-nano-aarch64)

ifeq ($(UNIX64_NANO),1)
$(ROOTFS64)/bin/nano $(ROOTFS64)/bin/나노 : $(UNIX64_BUILD)/x86_64/bin/nano.elf
	install -D -m 0755 $< $@
$(IMG64_FILE) : $(ROOTFS64)/bin/nano $(ROOTFS64)/bin/나노

.PHONY : test64-unix-nano test64-unix-nano-ahci
test64-unix-nano test64-unix-nano-ahci : $(IMG64_FILE)
	$(PYTHON) 64bit/tools/unix_nano_regression64.py --image "$<" \
		$(if $(filter %-ahci,$@),--ahci) --log "$(or $(UNIX_NANO_LOG64),$(BUILD64_DIR)/$@.log)"
endif
