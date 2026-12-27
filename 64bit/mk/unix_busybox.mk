# Optional upstream input. No fetches or host configuration in the normal gate.
BUSYBOX64_DIR = $(UNIX64_DIR)/busybox
BUSYBOX64_STAGE = $(BUILD64_DIR)/busybox-upstream
BUSYBOX64_ARCHIVE = $(UNIX64_ARCHIVES)/busybox-1.37.0.tar.bz2

.PHONY : unix64-busybox-prepare
unix64-busybox-prepare : $(BUSYBOX64_STAGE)/.prepared

$(BUSYBOX64_STAGE)/.prepared : $(BUSYBOX64_DIR)/busybox.config \
	$(BUSYBOX64_DIR)/series $(addprefix $(BUSYBOX64_DIR)/,$(file <$(BUSYBOX64_DIR)/series)) \
	64bit/tools/prepare_busybox64.py 64bit/tools/unix_libc_probe64.py \
	$(if $(UNIX64_ARCHIVES),$(BUSYBOX64_ARCHIVE))
	@test -n "$(UNIX64_ARCHIVES)" || { echo 'Set UNIX64_ARCHIVES'; exit 1; }
	$(PYTHON) 64bit/tools/prepare_busybox64.py --archive "$(BUSYBOX64_ARCHIVE)" \
		--output "$(BUSYBOX64_STAGE)"

# Only link the libbb helpers used by the selected commands. The upstream
# target makefiles also compile Linux-specific helpers unconditionally.
BUSYBOX64_APPLETS = coreutils/head coreutils/tail coreutils/cat coreutils/wc \
	coreutils/mkdir coreutils/rm coreutils/ln coreutils/id coreutils/chmod coreutils/chown \
	coreutils/cp coreutils/mv coreutils/ls coreutils/libcoreutils/cp_mv_stat \
	findutils/grep editors/sed shell/ash shell/ash_ptr_hack shell/math shell/shell_common \
	coreutils/echo coreutils/printf coreutils/test coreutils/test_ptr_hack procps/kill
BUSYBOX64_LIB = bb_cat common_bufsiz copyfd default_error_retval fclose_nonstdin \
	fflush_stdout_and_exit full_write get_line_from_file getopt32 llist messages \
	perror_msg perror_nomsg_and_die read safe_strncpy safe_write verror_msg \
	wfopen wfopen_input xatonum xfunc_die xfuncs_printf \
	ask_confirmation concat_path_file concat_subpath_file get_last_path_component \
	isdirectory last_char_is make_directory parse_mode remove_file \
	bb_pwd bb_strtonum recursive_action copy_file inode_hash xfuncs mode_string procps \
	auto_string xrealloc_vector printable_string unicode xreadlink xregcomp \
	lineedit lineedit_ptr_hack endofname read_key read_printf safe_poll signals \
	u_signal_names compare_string_array time skip_whitespace single_argv bb_getgroups \
	process_escape_sequence
BUSYBOX64_SOURCES = $(BUSYBOX64_APPLETS) libpwdgrp/uidgid_get \
	 $(addprefix libbb/,$(BUSYBOX64_LIB))

.PHONY : unix64-busybox-force
unix64-busybox-force :

# $(1) architecture, $(2) compiler, $(3) mlibc sysroot, $(4) target flags.
define BUSYBOX64_RULES
BB64_$(1) = $(UNIX64_BUILD)/$(1)/busybox
BB64_$(1)_FLAGS = -D__mowkow__ -D_GNU_SOURCE -DBB_VER='"1.37.0"' -Os -ffreestanding \
	-fno-stack-protector -fno-pie -fno-pic -ffunction-sections -fdata-sections $(4) \
	-I$(BUSYBOX64_DIR) -idirafter $(SRC64_DIR)/include \
	-MMD -MP -nostdinc -isystem $(BUSYBOX64_STAGE)/include -include autoconf.h \
	-isystem $(3)/usr/include -isystem $$$$($(2) -print-file-name=include)
BB64_$(1)_CORE = $$(addprefix $$(BB64_$(1))/,$$(addsuffix .o,$$(BUSYBOX64_SOURCES)))
BB64_$(1)_OBJS = $$(BB64_$(1))/main.o $$(BB64_$(1))/utf864.o $$(BB64_$(1)_CORE)

.PHONY : unix64-busybox-$(1)
unix64-busybox-$(1) : $(UNIX64_BUILD)/$(1)/bin/busybox.elf

ifeq ($(strip $(3)),)
$(UNIX64_BUILD)/$(1)/bin/busybox.elf : unix64-busybox-force
	@echo "Set the $(1) mlibc sysroot for BusyBox"; exit 1
else
$$(BB64_$(1))/.sysroot : unix64-busybox-force
	@$$(MKDIR) $$(dir $$@)
	@if test ! -f $$@ || test "$$$$(cat $$@)" != "$(abspath $(3))"; then \
		echo "$(abspath $(3))" > $$@; \
	fi

$$(BB64_$(1)_OBJS) : $(BUSYBOX64_STAGE)/.prepared 64bit/mk/unix_busybox.mk \
	$$(BB64_$(1))/.sysroot $(3)/usr/lib/libc.a

$$(BB64_$(1))/utf864.o : $(SRC64_DIR)/lib/utf864.c
$$(BB64_$(1))/main.o : $(BUSYBOX64_DIR)/main.c
$$(BB64_$(1))/main.o $$(BB64_$(1))/utf864.o :
	$(2) $$(BB64_$(1)_FLAGS) $$(WARN64_CFLAGS) -c $$(filter %.c,$$^) -o $$@

$$(BB64_$(1)_CORE) : $$(BB64_$(1))/%.o :
	@$$(MKDIR) $$(dir $$@)
	$(2) $$(BB64_$(1)_FLAGS) $$(VENDOR64_WARNINGS) -Werror=implicit-function-declaration \
		-c $(BUSYBOX64_STAGE)/$$*.c -o $$@

$(UNIX64_BUILD)/$(1)/bin/busybox.elf : $$(BB64_$(1)_OBJS) $(3)/usr/lib/unix64.ld $(3)/usr/lib/crt1.o
	@$$(MKDIR) $$(dir $$@)
	$(2) $(4) -nostdlib -static -no-pie -Wl,-z,noexecstack,--gc-sections \
		-Wl,-T,$(3)/usr/lib/unix64.ld -o $$@ $(3)/usr/lib/crt1.o \
		$$$$($(2) -print-file-name=crtbegin.o) $$(BB64_$(1)_OBJS) \
		-L$(3)/usr/lib -Wl,--start-group -lc -lgcc -Wl,--end-group \
		$$$$($(2) -print-file-name=crtend.o)

-include $$(BB64_$(1)_OBJS:.o=.d)
endif
endef

$(eval $(call BUSYBOX64_RULES,x86_64,$(X64_CC),$(UNIX64_LIBC_SYSROOT),-mno-red-zone))
$(eval $(call BUSYBOX64_RULES,aarch64,$(A64_CC),$(UNIX64_A64_LIBC_SYSROOT),-mno-outline-atomics))

.PHONY : unix64-busybox
unix64-busybox : unix64-busybox-x86_64 $(if $(UNIX64_A64_LIBC_SYSROOT),unix64-busybox-aarch64)

ifeq ($(UNIX64_BUSYBOX),1)
BUSYBOX64_FILES = $(addprefix $(ROOTFS64)/bin/,head 앞줄 tail 뒷줄 cat 읽기 wc 세기 \
	mkdir 새폴더 rm 삭제 ln 연결 id 사용자정보 chmod 권한변경 chown 소유자변경 \
	ls 목록 cp 복사 mv 옮기기 grep 검색 sed 치환 ash 셸 sh 명령셸)
$(ROOTFS64)/bin/head : $(UNIX64_BUILD)/x86_64/bin/busybox.elf
	install -D -m 0755 $< $@
# mke2fs preserves hard links, so every command gets a real path at the
# cost of one executable on the ext2 volume.
$(filter-out $(ROOTFS64)/bin/head,$(BUSYBOX64_FILES)) : $(ROOTFS64)/bin/head
	ln -f $< $@
$(IMG64_FILE) : $(BUSYBOX64_FILES)

.PHONY : test64-busybox test64-busybox-ahci
test64-busybox test64-busybox-ahci : $(IMG64_FILE)
	$(PYTHON) 64bit/tools/busybox_regression64.py --image "$<" \
		$(if $(filter %-ahci,$@),--ahci) --log "$(or $(BUSYBOX_LOG64),$(BUILD64_DIR)/$@.log)"
endif
