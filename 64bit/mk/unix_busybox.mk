# Optional upstream input. No fetches or host configuration in the normal gate.
BUSYBOX64_DIR = $(UNIX64_DIR)/busybox
BUSYBOX64_STAGE = $(BUILD64_DIR)/busybox-upstream
BUSYBOX64_ARCHIVE = $(UNIX64_ARCHIVES)/busybox-1.37.0.tar.bz2

.PHONY : unix64-busybox-prepare
unix64-busybox-prepare : $(BUSYBOX64_STAGE)/.prepared

$(BUSYBOX64_STAGE)/.prepared : $(BUSYBOX64_DIR)/busybox.config \
	64bit/tools/prepare_busybox64.py 64bit/tools/unix_libc_probe64.py \
	$(if $(UNIX64_ARCHIVES),$(BUSYBOX64_ARCHIVE))
	@test -n "$(UNIX64_ARCHIVES)" || { echo 'Set UNIX64_ARCHIVES'; exit 1; }
	$(PYTHON) 64bit/tools/prepare_busybox64.py --archive "$(BUSYBOX64_ARCHIVE)" \
		--output "$(BUSYBOX64_STAGE)"
