A64_SESSION_PROBE = $(A64_QEMU_BUILD_DIR)/session.elf
$(A64_SESSION_PROBE) : 64bit/tests/aarch64_session64.c $(UNIX64_DIR)/bin/lib.c \
		$(UNIX64_DIR)/bin/lib.h $(UNIX64_aarch64_LIB)/crt1.o \
		$(UNIX64_aarch64_LIB)/syscall64.o $(UNIX64_aarch64_LIB)/unix64.ld 64bit/mk/aarch64_tests.mk
	@$(MKDIR) $(dir $@)
	$(A64_CC) $(UNIX64_BIN_FLAGS) -mgeneral-regs-only -I$(UNIX64_aarch64_INCLUDE) \
		-I$(UNIX64_DIR)/bin -nostdlib -static -Wl,-z,noexecstack \
		-Wl,-T,$(UNIX64_aarch64_LIB)/unix64.ld -o $@ $(UNIX64_aarch64_LIB)/crt1.o \
		$< $(UNIX64_DIR)/bin/lib.c $(UNIX64_aarch64_LIB)/syscall64.o

# Keep each standalone check and the ordered regression on the same command.
A64_TEST_STAGES = boot storage login input process shutdown
A64_TEST_LOG = $(A64_QEMU_BUILD_DIR)/$(1)$(UNIX64_IMAGE_SUFFIX)
A64_TEST_ARGS_storage = --root $(A64_ROOT_IMAGE) --font $(FONT_DIR)/H04.FNT \
	$(if $(filter 1,$(BOOT_TEST64)),--destructive)
A64_TEST_ARGS_input = --log $(call A64_TEST_LOG,input).log \
	$(if $(filter 0,$(UNIX64_NANO)),--no-nano)
A64_TEST_ARGS_process = --log $(call A64_TEST_LOG,process).log --probe $(A64_SESSION_PROBE)
A64_TEST_ARGS_shutdown = --log $(call A64_TEST_LOG,shutdown)
A64_TEST_COMMAND = $(PYTHON) -B -u $(TOOL64PATH)/aarch64_$(1)64.py --qemu $(A64_QEMU) \
	--image $(A64_QEMU_IMAGE) $(if $(filter-out boot,$(1)),--disk $(A64_QEMU_DISK)) \
	$(A64_TEST_ARGS_$(1))

A64_TEST_GOALS = $(addprefix test-a64-qemu-,$(A64_TEST_STAGES))
.PHONY : test-a64-qemu $(A64_TEST_GOALS)
$(A64_TEST_GOALS) : test-a64-qemu-% : $(A64_QEMU_IMAGE)
	$(call A64_TEST_COMMAND,$*)
$(filter-out test-a64-qemu-boot,$(A64_TEST_GOALS)) : $(A64_QEMU_DISK)
test-a64-qemu-process : $(A64_SESSION_PROBE)

# Enforce a wall clock bound even if a sequence of successful QMP calls
# never reaches its final assertion. timeout owns the whole process group.
test-a64-qemu : $(A64_QEMU_IMAGE) $(A64_QEMU_DISK) $(A64_SESSION_PROBE)
	@set -e; log="$(call A64_TEST_LOG,regression).log"; last=none; \
	: > "$$log"; echo "virt 회귀 기록: $$log"; \
	run_stage() { \
		stage=$$1; shift; \
		echo "[$$stage] START (180s)" | tee -a "$$log"; \
		if timeout -s INT -k 10s 180s "$$@" >> "$$log" 2>&1; then \
			last=$$stage; echo "[$$stage] PASS" | tee -a "$$log"; \
		else \
			status=$$?; tail -25 "$$log"; \
			echo "[$$stage] FAIL status=$$status last=$$last" | tee -a "$$log"; \
			exit "$$status"; \
		fi; \
	}; \
	$(foreach stage,$(A64_TEST_STAGES),run_stage $(stage) $(call A64_TEST_COMMAND,$(stage));)
