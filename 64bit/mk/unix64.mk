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
ifeq ($(UNIX64_BUSYBOX),1)
UNIX64_INIT_NAMES = init
UNIX64_LOGIN_NAMES := $(filter-out id 사용자정보,$(UNIX64_LOGIN_NAMES))
UNIX64_TOOL_NAMES := $(filter-out ls 목록 cat 읽기 wc 세기 mkdir 새폴더 rm 삭제,$(UNIX64_TOOL_NAMES))
endif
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

# What the x86_64 image's ext2 root starts with, besides empty directories.
ROOTFS64 = $(BUILD64_DIR)/rootfs$(UNIX64_IMAGE_SUFFIX)
# Modes go into the image, so they do not depend on the builder's umask. The
# image builder gives /home/NAME to NAME.
ROOTFS64_FILES = $(addprefix $(ROOTFS64)/bin/,$(UNIX64_INIT_NAMES) $(UNIX64_TOOL_NAMES) \
	$(UNIX64_LOGIN_NAMES)) $(addprefix $(ROOTFS64)/etc/,passwd group shadow \
	hosts resolv.conf services)
$(addprefix $(ROOTFS64)/bin/,$(UNIX64_INIT_NAMES)) : $(ROOTFS64)/bin/% : $(UNIX64_BUILD)/x86_64/bin/%.elf
	install -D -m 0755 $< $@
$(addprefix $(ROOTFS64)/bin/,$(UNIX64_TOOL_NAMES)) : $(UNIX64_BUILD)/x86_64/bin/tools.elf
	install -D -m 0755 $< $@
$(addprefix $(ROOTFS64)/bin/,$(UNIX64_LOGIN_NAMES)) : $(UNIX64_BUILD)/x86_64/bin/login.elf
	install -D -m 0755 $< $@
$(addprefix $(ROOTFS64)/etc/,group hosts resolv.conf services) : \
		$(ROOTFS64)/etc/% : $(UNIX64_DIR)/etc/%
	install -D -m 0644 $< $@
$(ROOTFS64)/etc/passwd : $(UNIX64_DIR)/etc/passwd
	install -d -m 0755 $(ROOTFS64)/home
	install -d -m 0700 $(ROOTFS64)/home/user
	install -D -m 0644 $< $@
$(ROOTFS64)/etc/shadow : $(UNIX64_DIR)/etc/shadow
	install -D -m 0600 $< $@
$(IMG64_FILE) : $(ROOTFS64_FILES)

.PHONY : test64-unix-exec test64-unix-exec-ahci
test64-unix-exec : $(IMG64_FILE) unix64-sdk
	$(PYTHON) 64bit/tools/unix_exec_regression64.py \
		$(if $(UNIX_EXEC_LOG64),--log $(UNIX_EXEC_LOG64))

test64-unix-exec-ahci : $(IMG64_FILE) unix64-sdk
	$(PYTHON) 64bit/tools/unix_exec_regression64.py --ahci \
		$(if $(UNIX_EXEC_LOG64),--log $(UNIX_EXEC_LOG64))

# Explicit offline build; archives and Meson/Ninja are environment prerequisites.
UNIX64_MLIBC_ARCH ?= x86_64
.PHONY : unix64-mlibc test64-unix-libc test64-unix-libc-ahci
unix64-mlibc : unix64-sdk
	@test -n "$(UNIX64_ARCHIVES)" -a -n "$(UNIX64_WORK)" || \
		{ echo 'Set UNIX64_ARCHIVES and a new UNIX64_WORK directory'; exit 1; }
	$(PYTHON) 64bit/tools/unix_mlibc64.py --archives "$(UNIX64_ARCHIVES)" \
		--work "$(UNIX64_WORK)" --architecture $(UNIX64_MLIBC_ARCH) \
		--sdk "$(UNIX64_BUILD)/$(UNIX64_MLIBC_ARCH)/sysroot"

test64-unix-libc : $(IMG64_FILE) unix64-sdk
	@test -n "$(UNIX64_LIBC_SYSROOT)" || { echo 'Set UNIX64_LIBC_SYSROOT'; exit 1; }
	$(PYTHON) 64bit/tools/unix_libc_regression64.py --sysroot "$(UNIX64_LIBC_SYSROOT)" \
		$(if $(UNIX64_A64_LIBC_SYSROOT),--aarch64-sysroot "$(UNIX64_A64_LIBC_SYSROOT)") \
		$(if $(UNIX_LIBC_LOG64),--log "$(UNIX_LIBC_LOG64)")

test64-unix-libc-ahci : $(IMG64_FILE) unix64-sdk
	@test -n "$(UNIX64_LIBC_SYSROOT)" || { echo 'Set UNIX64_LIBC_SYSROOT'; exit 1; }
	$(PYTHON) 64bit/tools/unix_libc_regression64.py --ahci \
		--sysroot "$(UNIX64_LIBC_SYSROOT)" \
		$(if $(UNIX64_A64_LIBC_SYSROOT),--aarch64-sysroot "$(UNIX64_A64_LIBC_SYSROOT)") \
		$(if $(UNIX_LIBC_LOG64),--log "$(UNIX_LIBC_LOG64)")
include 64bit/mk/unix_python.mk
include 64bit/mk/unix_nano.mk
include 64bit/mk/unix_busybox.mk

MOWKOW64_LIB = $(ROOTFS64)/lib/mowkow
MOWKOW64_MODULES = $(addprefix $(MOWKOW64_LIB)/,_compat.py _data.py _error.py _eval.py \
	_parse.py mowkow.py library_kor.scm)
MOWKOW64_COMMANDS = $(ROOTFS64)/bin/mowkow $(ROOTFS64)/bin/머꼬
$(MOWKOW64_COMMANDS) : $(UNIX64_BUILD)/x86_64/bin/mowkow.elf
	install -D -m 0755 $< $@
$(MOWKOW64_MODULES) : $(MOWKOW64_LIB)/% : $(PY64_DIR)/머꼬/%
	install -D -m 0644 $< $@
$(MOWKOW64_LIB)/mowio.py : $(UNIX64_DIR)/python/mowio.py
	install -D -m 0644 $< $@
$(MOWKOW64_LIB)/smoke.py : $(PY64_DIR)/smoke.py
	install -D -m 0644 $< $@
$(IMG64_FILE) : $(MOWKOW64_COMMANDS) $(MOWKOW64_MODULES) $(MOWKOW64_LIB)/mowio.py \
	$(MOWKOW64_LIB)/smoke.py
