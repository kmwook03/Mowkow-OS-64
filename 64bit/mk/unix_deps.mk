# Keep downloaded inputs and per-target libc outside clean64. Explicit sysroots
# and archive directories are user-owned and must never be populated by Make.
UNIX64_CACHE = out/unix64
UNIX64_X86_LIBC = $(or $(UNIX64_LIBC_SYSROOT),$(UNIX64_CACHE)/x86_64/sysroot)
UNIX64_A64_LIBC = $(or $(UNIX64_A64_LIBC_SYSROOT),$(UNIX64_CACHE)/aarch64/sysroot)
UNIX64_DEPS = $(TOOL64PATH)/unix_deps64.py
UNIX64_PORT = $(UNIX64_DIR)/mlibc
UNIX64_LIBC_INPUTS = $(UNIX64_DEPS) $(TOOL64PATH)/unix_mlibc64.py \
	$(TOOL64PATH)/unix_libc_probe64.py 64bit/mk/unix_deps.mk 64bit/mk/unix64.mk \
	$(UNIX64_UAPI) $(UNIX64_DIR)/include/syscall64.h $(UNIX64_DIR)/unix64.ld \
	$(UNIX64_DIR)/crt/crt1.S $(UNIX64_DIR)/crt/syscall64.c \
	$(UNIX64_PORT)/sources.json $(UNIX64_PORT)/meson.build $(UNIX64_PORT)/host-tools.txt \
	$(wildcard $(UNIX64_PORT)/*.cpp $(UNIX64_PORT)/*.patch)

# The seed may have been recreated by clean64. Only its sources invalidate libc.
define UNIX64_CACHE_RULES
$(addprefix $(UNIX64_CACHE)/$(1)/sysroot/usr/lib/,libc.a crt1.o unix64.ld) &: \
		$(UNIX64_LIBC_INPUTS) | unix64-sdk-$(1)
	$(PYTHON) $(UNIX64_DEPS) $(1) --sdk "$$(UNIX64_$(1)_ROOT)" \
		$(if $(UNIX64_ARCHIVES),--archives "$(UNIX64_ARCHIVES)")
endef
$(eval $(call UNIX64_CACHE_RULES,x86_64))
$(eval $(call UNIX64_CACHE_RULES,aarch64))

$(UNIX64_CACHE)/archives/busybox-1.37.0.tar.bz2 :
	$(PYTHON) $(UNIX64_DEPS) busybox
