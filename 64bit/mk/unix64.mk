# Separate SDK seed; no libc, legacy CRT, or automatic OS image installation.
UNIX64_DIR = 64bit/unix64
UNIX64_BUILD = $(BUILD64_DIR)/unix64
UNIX64_UAPI = $(SRC64_DIR)/include/uapi/unix64.h
UNIX64_FLAGS = -O2 -ffreestanding -fno-pic -fno-pie -fno-stack-protector \
	-fno-asynchronous-unwind-tables $(WARN64_CFLAGS)

define UNIX64_SDK_RULES
UNIX64_$(1)_ROOT = $(UNIX64_BUILD)/$(1)/sysroot
UNIX64_$(1)_INCLUDE = $(UNIX64_BUILD)/$(1)/sysroot/usr/include
UNIX64_$(1)_LIB = $(UNIX64_BUILD)/$(1)/sysroot/usr/lib

$$(UNIX64_$(1)_INCLUDE)/mowkow/unix64.h : $(UNIX64_UAPI)
	@$$(MKDIR) $$(dir $$@)
	cp $$< $$@

$$(UNIX64_$(1)_INCLUDE)/mowkow/syscall64.h : $(UNIX64_DIR)/include/syscall64.h
	@$$(MKDIR) $$(dir $$@)
	cp $$< $$@

$$(UNIX64_$(1)_LIB)/crt1.o : $(UNIX64_DIR)/crt/crt1.S \
	$$(UNIX64_$(1)_INCLUDE)/mowkow/unix64.h 64bit/mk/unix64.mk
	@$$(MKDIR) $$(dir $$@)
	$$($(2)) $$(UNIX64_FLAGS) $(3) -I$$(UNIX64_$(1)_INCLUDE) -c $$< -o $$@

$$(UNIX64_$(1)_LIB)/syscall64.o : $(UNIX64_DIR)/crt/syscall64.c \
	$$(UNIX64_$(1)_INCLUDE)/mowkow/unix64.h \
	$$(UNIX64_$(1)_INCLUDE)/mowkow/syscall64.h 64bit/mk/unix64.mk
	@$$(MKDIR) $$(dir $$@)
	$$($(2)) $$(UNIX64_FLAGS) $(3) -I$$(UNIX64_$(1)_INCLUDE) -c $$< -o $$@

$$(UNIX64_$(1)_LIB)/unix64.ld : $(UNIX64_DIR)/unix64.ld
	@$$(MKDIR) $$(dir $$@)
	cp $$< $$@

.PHONY : unix64-sdk-$(1)
unix64-sdk-$(1) : $$(UNIX64_$(1)_LIB)/crt1.o \
	$$(UNIX64_$(1)_LIB)/syscall64.o $$(UNIX64_$(1)_LIB)/unix64.ld
endef

$(eval $(call UNIX64_SDK_RULES,x86_64,X64_CC,-mno-red-zone))
$(eval $(call UNIX64_SDK_RULES,aarch64,A64_CC,-mgeneral-regs-only))

.PHONY : unix64-sdk
unix64-sdk : unix64-sdk-x86_64 unix64-sdk-aarch64

# Programs of the system itself: no libc, only the SDK seed above.
UNIX64_BIN_NAMES = init sh tools login mowkow
UNIX64_TOOL_NAMES = new 새창 shutdown 시스템종료 mem 메모리 tasks 태스크 clear 지우기 run 실행 \
	ls cat wc sleep mkdir rmdir rm 목록 읽기 세기 대기 새폴더 폴더삭제 삭제
UNIX64_LOGIN_NAMES = login su passwd id 로그인 사용자전환 비밀번호 사용자정보
UNIX64_INIT_NAMES = init sh
UNIX64_BIN_FLAGS = $(UNIX64_FLAGS) -fno-tree-loop-distribute-patterns

define UNIX64_BIN_RULES
$(UNIX64_BUILD)/$(1)/bin/%.elf : $(UNIX64_DIR)/bin/%.c $(UNIX64_DIR)/bin/lib.c \
	$(UNIX64_DIR)/bin/lib.h $(UNIX64_DIR)/bin/sha256crypt.h $$(UNIX64_$(1)_LIB)/crt1.o \
	$$(UNIX64_$(1)_LIB)/syscall64.o $$(UNIX64_$(1)_LIB)/unix64.ld
	@$$(MKDIR) $$(dir $$@)
	$$($(2)) $$(UNIX64_BIN_FLAGS) $(3) -I$$(UNIX64_$(1)_INCLUDE) -nostdlib -static \
		-Wl,-z,noexecstack -Wl,-T,$$(UNIX64_$(1)_LIB)/unix64.ld \
		-o $$@ $$(UNIX64_$(1)_LIB)/crt1.o $$< $(UNIX64_DIR)/bin/lib.c \
		$$(UNIX64_$(1)_LIB)/syscall64.o
endef

$(eval $(call UNIX64_BIN_RULES,x86_64,X64_CC,-mno-red-zone))
$(eval $(call UNIX64_BIN_RULES,aarch64,A64_CC,-mgeneral-regs-only))

.PHONY : unix64-bin
unix64-bin : $(foreach a,x86_64 aarch64,$(UNIX64_BIN_NAMES:%=$(UNIX64_BUILD)/$(a)/bin/%.elf))

.PHONY : test64-unix-exec test64-unix-exec-ahci
test64-unix-exec : $(TEST_IMG64_FILE) unix64-sdk
	$(PYTHON) 64bit/tools/unix_exec_regression64.py \
		$(if $(UNIX_EXEC_LOG64),--log $(UNIX_EXEC_LOG64))

test64-unix-exec-ahci : $(TEST_IMG64_FILE) unix64-sdk
	$(PYTHON) 64bit/tools/unix_exec_regression64.py --ahci \
		$(if $(UNIX_EXEC_LOG64),--log $(UNIX_EXEC_LOG64))

include 64bit/mk/unix_deps.mk

# Explicit offline build; archives and Meson/Ninja are environment prerequisites.
UNIX64_MLIBC_ARCH ?= x86_64
.PHONY : unix64-mlibc test64-unix-libc test64-unix-libc-ahci
unix64-mlibc : unix64-sdk
	@test -n "$(UNIX64_ARCHIVES)" -a -n "$(UNIX64_WORK)" || \
		{ echo 'Set UNIX64_ARCHIVES and a new UNIX64_WORK directory'; exit 1; }
	$(PYTHON) 64bit/tools/unix_mlibc64.py --archives "$(UNIX64_ARCHIVES)" \
		--work "$(UNIX64_WORK)" --architecture $(UNIX64_MLIBC_ARCH) \
		--sdk "$(UNIX64_BUILD)/$(UNIX64_MLIBC_ARCH)/sysroot"

test64-unix-libc : $(TEST_IMG64_FILE) unix64-sdk $(UNIX64_X86_LIBC)/usr/lib/libc.a
	$(PYTHON) 64bit/tools/unix_libc_regression64.py --sysroot "$(UNIX64_X86_LIBC)" \
		$(if $(UNIX64_A64_LIBC_SYSROOT),--aarch64-sysroot "$(UNIX64_A64_LIBC_SYSROOT)") \
		$(if $(UNIX_LIBC_LOG64),--log "$(UNIX_LIBC_LOG64)")

test64-unix-libc-ahci : $(TEST_IMG64_FILE) unix64-sdk $(UNIX64_X86_LIBC)/usr/lib/libc.a
	$(PYTHON) 64bit/tools/unix_libc_regression64.py --ahci \
		--sysroot "$(UNIX64_X86_LIBC)" \
		$(if $(UNIX64_A64_LIBC_SYSROOT),--aarch64-sysroot "$(UNIX64_A64_LIBC_SYSROOT)") \
		$(if $(UNIX_LIBC_LOG64),--log "$(UNIX_LIBC_LOG64)")
include 64bit/mk/unix_python.mk
include 64bit/mk/unix_nano.mk
include 64bit/mk/unix_busybox.mk

.PHONY : test64-login test64-login-ahci
test64-login test64-login-ahci : $(IMG64_FILE)
	$(PYTHON) 64bit/tools/login_regression64.py --image "$<" \
		$(if $(filter %-ahci,$@),--ahci) --log "$(or $(LOGIN_LOG64),$(BUILD64_DIR)/$@.log)"

# Both ports boot /bin/init. Only the final disk wrapper is architecture-specific.
ROOTFS64 = $(BUILD64_DIR)/rootfs$(UNIX64_IMAGE_SUFFIX)
A64_ROOTFS64 = $(BUILD64_DIR)/aarch64-rootfs$(UNIX64_IMAGE_SUFFIX)
A64_ROOT_IMAGE = $(A64_BUILD_DIR)/root$(UNIX64_IMAGE_SUFFIX).ext2
MOWKOW64_MODULES = _compat.py _data.py _error.py _eval.py _parse.py mowkow.py library_kor.scm
UNIX64_ETC = passwd group shadow hosts resolv.conf services

# $(1) architecture, $(2) staging root, $(3) images, $(4) BusyBox names, $(5) nano
define UNIX64_ROOT_RULES
$(3) : $(addprefix $(2)/bin/,$(UNIX64_INIT_NAMES) $(UNIX64_TOOL_NAMES) $(UNIX64_LOGIN_NAMES) \
	python py 파이썬 mowkow 머꼬) $(addprefix $(2)/etc/,$(UNIX64_ETC)) \
	$(addprefix $(2)/lib/mowkow/,$(MOWKOW64_MODULES) mowio.py smoke.py)
$(addprefix $(2)/bin/,$(filter-out $(4),$(UNIX64_INIT_NAMES))) : $(2)/bin/% : \
		$(UNIX64_BUILD)/$(1)/bin/%.elf
	install -D -m 0755 $$< $$@
$(addprefix $(2)/bin/,$(filter-out $(4),$(UNIX64_TOOL_NAMES))) : \
		$(UNIX64_BUILD)/$(1)/bin/tools.elf
	install -D -m 0755 $$< $$@
$(addprefix $(2)/bin/,$(filter-out $(4),$(UNIX64_LOGIN_NAMES))) : \
		$(UNIX64_BUILD)/$(1)/bin/login.elf
	install -D -m 0755 $$< $$@
$(2)/bin/py $(2)/bin/python $(2)/bin/파이썬 : $(UNIX64_BUILD)/$(1)/bin/python.elf
	install -D -m 0755 $$< $$@
$(2)/bin/mowkow $(2)/bin/머꼬 : $(UNIX64_BUILD)/$(1)/bin/mowkow.elf
	install -D -m 0755 $$< $$@
$(addprefix $(2)/etc/,$(filter-out passwd shadow,$(UNIX64_ETC))) : $(2)/etc/% : $(UNIX64_DIR)/etc/%
	install -D -m 0644 $$< $$@
$(2)/etc/passwd : $(UNIX64_DIR)/etc/passwd
	install -d -m 0755 $(2)/home
	install -d -m 0700 $(2)/home/user
	install -D -m 0644 $$< $$@
$(2)/etc/shadow : $(UNIX64_DIR)/etc/shadow
	install -D -m 0600 $$< $$@
$(addprefix $(2)/lib/mowkow/,$(MOWKOW64_MODULES)) : $(2)/lib/mowkow/% : $(PY64_DIR)/머꼬/%
	install -D -m 0644 $$< $$@
$(2)/lib/mowkow/mowio.py : $(UNIX64_DIR)/python/mowio.py
	install -D -m 0644 $$< $$@
$(2)/lib/mowkow/smoke.py : $(PY64_DIR)/smoke.py
	install -D -m 0644 $$< $$@
ifeq ($(strip $(5)),1)
$(2)/bin/nano $(2)/bin/나노 : $(UNIX64_BUILD)/$(1)/bin/nano.elf
	install -D -m 0755 $$< $$@
$(3) : $(2)/bin/nano $(2)/bin/나노
endif
ifneq ($(strip $(4)),)
# mke2fs preserves hard links. Each name is a real path to one ELF.
$(2)/bin/head : $(UNIX64_BUILD)/$(1)/bin/busybox.elf
	install -D -m 0755 $$< $$@
$(addprefix $(2)/bin/,$(filter-out head,$(4))) : $(2)/bin/head
	ln -f $$< $$@
$(3) : $(addprefix $(2)/bin/,$(4))
endif
endef

# v0 probes and shell fixtures always need the original sh and tools.
ifeq ($(UNIX64_IMAGE_SUFFIX),)
$(eval $(call UNIX64_ROOT_RULES,x86_64,$(ROOTFS64),$(IMG64_FILE) $(TEST_IMG64_FILE)))
else
$(eval $(call UNIX64_ROOT_RULES,x86_64,$(TEST_ROOTFS64),$(TEST_IMG64_FILE)))
$(eval $(call UNIX64_ROOT_RULES,x86_64,$(ROOTFS64),$(IMG64_FILE),$(BUSYBOX64_NAMES),\
	$(UNIX64_NANO)))
endif
$(eval $(call UNIX64_ROOT_RULES,aarch64,$(A64_ROOTFS64),$(A64_ROOT_IMAGE),\
	$(BUSYBOX64_NAMES),$(UNIX64_NANO)))

$(A64_ROOT_IMAGE) : $(MKFAT32)
	@$(MKDIR) $(dir $@)
	$(PYTHON) $(MKFAT32) --ext2-only $(A64_ROOTFS64) $@

A64_QEMU_DISK = $(IMG64_DIR)/aarch64-qemu$(UNIX64_IMAGE_SUFFIX).img
$(A64_QEMU_DISK) : $(A64_ROOT_IMAGE) $(FONT_DIR)/H04.FNT $(PY64_FILES) $(MKFAT32) \
		64bit/mk/unix64.mk 64bit/mk/common64.mk
	@$(MKDIR) $(dir $@)
	$(PYTHON) $(MKFAT32) --virt $@ $< $(FONT_DIR)/H04.FNT \
		$(foreach f,$(PY64_FILES),$(notdir $(f))=$(f))

aarch64-stage : $(A64_ROOT_IMAGE)
aarch64-qemu : $(A64_QEMU_DISK)

# User data outlives both clean-a64 and clean64. Never give a destructive
# boot probe the persistent copy, even with a custom work disk.
A64_QEMU_WORK_DISK ?= out/aarch64-qemu/work$(UNIX64_IMAGE_SUFFIX).img
.PHONY : run-a64-qemu
run-a64-qemu : $(A64_QEMU_IMAGE) $(A64_QEMU_DISK)
	$(PYTHON) -B $(TOOL64PATH)/aarch64_run64.py --qemu $(A64_QEMU) \
		--image $(A64_QEMU_IMAGE) --disk $(A64_QEMU_DISK) \
		$(if $(filter 1,$(BOOT_TEST64)),--disposable,--work-disk "$(A64_QEMU_WORK_DISK)")

.PHONY : test-a64-qemu-storage
test-a64-qemu-storage : $(A64_QEMU_IMAGE) $(A64_QEMU_DISK)
	$(PYTHON) -B $(TOOL64PATH)/aarch64_storage64.py --qemu $(A64_QEMU) \
		--image $(A64_QEMU_IMAGE) --disk $(A64_QEMU_DISK) --root $(A64_ROOT_IMAGE) \
		--font $(FONT_DIR)/H04.FNT $(if $(filter 1,$(BOOT_TEST64)),--destructive)

.PHONY : test-a64-qemu-login
test-a64-qemu-login : $(A64_QEMU_IMAGE) $(A64_QEMU_DISK)
	$(PYTHON) -B $(TOOL64PATH)/aarch64_login64.py --qemu $(A64_QEMU) \
		--image $(A64_QEMU_IMAGE) --disk $(A64_QEMU_DISK)
