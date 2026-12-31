# ---------------------------------------------------------------------------
# AArch64 커널과 사용자 프로그램 (Raspberry Pi 5, QEMU virt)
#
A64_CC ?= aarch64-none-elf-gcc
A64_LD ?= aarch64-none-elf-ld
A64_OBJCOPY ?= aarch64-none-elf-objcopy
A64_NM ?= aarch64-none-elf-nm
A64_QEMU ?= qemu-system-aarch64

A64_ARCH_DIR = $(SRC64_DIR)/arch/aarch64
A64_BUILD_DIR = $(BUILD64_DIR)/aarch64
A64_ELF = $(A64_BUILD_DIR)/kernel64.elf
A64_IMAGE = $(A64_BUILD_DIR)/kernel_2712.img
A64_QEMU_BUILD_DIR = $(BUILD64_DIR)/aarch64-qemu
A64_QEMU_ELF = $(A64_QEMU_BUILD_DIR)/kernel64.elf
A64_QEMU_IMAGE = $(A64_QEMU_BUILD_DIR)/Image
A64_APP_BUILD_DIR = $(BUILD64_DIR)/aarch64-app
A64_APP_TARGETS = $(foreach app,$(APP64_NAMES),$(A64_APP_BUILD_DIR)/$(app).elf)
A64_APP_CRT_OBJS = $(A64_APP_BUILD_DIR)/crt0.o \
	$(addprefix $(A64_APP_BUILD_DIR)/,$(addsuffix .o,$(APP64_CRT_COMMON_NAMES)))
A64_APP_EXTRA_OBJS_mtest = $(A64_APP_BUILD_DIR)/malloc.o
A64_APP_EXTRA_OBJS_isotest = $(A64_APP_BUILD_DIR)/malloc.o
A64_BOOT_DIR = $(BUILD64_DIR)/aarch64-boot
A64_BOOT_STAGER = $(TOOL64PATH)/stage_aarch64_boot.py
A64_PI5_CONFIG = 64bit/board/pi5/config.txt
A64_BOOT_STAGE_SPECS = config.txt=$(A64_PI5_CONFIG) \
	kernel_2712.img=$(A64_IMAGE) H04.FNT=$(FONT_DIR)/H04.FNT \
	mowio.py=64bit/unix64/python/mowio.py \
	smoke.py=$(PY64_DIR)/smoke.py float_smoke.py=$(PY64_DIR)/float_smoke.py \
	mowkow.py=$(PY64_DIR)/머꼬/mowkow.py _compat.py=$(PY64_DIR)/머꼬/_compat.py \
	_data.py=$(PY64_DIR)/머꼬/_data.py _error.py=$(PY64_DIR)/머꼬/_error.py \
	_eval.py=$(PY64_DIR)/머꼬/_eval.py _parse.py=$(PY64_DIR)/머꼬/_parse.py \
	library_kor.scm=$(PY64_DIR)/머꼬/library_kor.scm \
	add.mk=$(PY64_DIR)/머꼬/add.mk deep.mk=$(PY64_DIR)/머꼬/deep.mk \
	gcd_lcm.mk=$(PY64_DIR)/머꼬/gcd_lcm.mk greet.mk=$(PY64_DIR)/머꼬/greet.mk \
	hello.mk=$(PY64_DIR)/머꼬/hello.mk lib_all.mk=$(PY64_DIR)/머꼬/lib_all.mk
A64_BOOT_STAGE_INPUTS = $(foreach spec,$(A64_BOOT_STAGE_SPECS),\
	$(word 2,$(subst =, ,$(spec))))

A64_BASE_CFLAGS = -O2 -ffreestanding -nostdlib -mgeneral-regs-only \
	-mcpu=cortex-a76 -mstrict-align -fno-stack-protector -fno-pic \
	-fno-asynchronous-unwind-tables -fno-unwind-tables \
	-ffunction-sections -fdata-sections -MMD -MP -I$(SRC64_DIR)/include
A64_CFLAGS = $(A64_BASE_CFLAGS) $(WARN64_CFLAGS) $(BOOT_TEST64_CFLAGS) \
	$(TASK_STACK_DEBUG64_CFLAGS)
A64_LDFLAGS = -nostdlib --gc-sections -T $(A64_ARCH_DIR)/kernel64.ld

# Paths here are relative to each board's object directory. Even common code
# is compiled separately so board-specific dependencies cannot leak across builds.
A64_CPU_OBJS = boot64.o vectors64.o user64.o fptest64.o font64.o \
	address_space64.o user_signal64.o exception64.o gic64.o gtimer64.o sched64.o \
	platform64.o poll64.o mmu64.o keyboard64.o boot_runtime64.o boot_smoke64.o
A64_PI5_OBJS = board64.o gioaon64.o mailbox64.o fb64.o \
	sdhci64.o pcie64.o rp164.o xhci64.o usb_xhci64.o usbhid64.o usb_smoke64.o \
	pi5_power64.o
A64_VIRT_OBJS = virt/board64.o virt/pl011_64.o virt/dtb64.o virt/ramfb64.o \
	virt/virtio64.o virt/virtio_blk64.o virt/virtio_input64.o virt/input_event64.o
A64_COMMON_OBJS = $(A64_CPU_OBJS) $(COMMON64_C_SRCS:$(SRC64_DIR)/%.c=%.o) \
	$(LWIP_NAMES:%=lwip/%.o)
A64_OBJS = $(addprefix $(A64_BUILD_DIR)/,$(A64_COMMON_OBJS) $(A64_PI5_OBJS))
A64_QEMU_OBJS = $(addprefix $(A64_QEMU_BUILD_DIR)/,$(A64_COMMON_OBJS) $(A64_VIRT_OBJS))

# Only these boot objects compile in destructive FAT probes. A switch back
# to the default must retire both the call site and the implementation.
A64_BOOT_TEST_STAMP = $(BUILD64_DIR)/config/aarch64-boot-tests
.PHONY : aarch64-boot-tests-force
aarch64-boot-tests-force :

$(A64_BOOT_TEST_STAMP) : aarch64-boot-tests-force
	@$(MKDIR) $(dir $@)
	@if test ! -f $@ || test "$$(cat $@)" != "$(BOOT_TEST64)"; then \
		echo "$(BOOT_TEST64)" > $@; \
	fi

$(A64_QEMU_BUILD_DIR)/boot64.o : private A64_CFLAGS += -DAARCH64_VIRT_IMAGE

# $(1) build directory, $(2) object list, $(3) guest RAM base
define A64_KERNEL_RULES
$(1)/%.o : $(A64_ARCH_DIR)/%.S
	@$$(MKDIR) $$(dir $$@)
	$$(A64_CC) $$(A64_CFLAGS) -DKERNEL_RAM_BASE64=$(3) -c $$< -o $$@

$(1)/%.o : $(A64_ARCH_DIR)/%.c
	@$$(MKDIR) $$(dir $$@)
	$$(A64_CC) $$(A64_CFLAGS) -DKERNEL_RAM_BASE64=$(3) -c $$< -o $$@

$(1)/%.o : $(SRC64_DIR)/%.c
	@$$(MKDIR) $$(dir $$@)
	$$(A64_CC) $$(A64_CFLAGS) -DKERNEL_RAM_BASE64=$(3) -c $$< -o $$@

$(1)/kernel/mtask64.o : $(TASK_STACK_DEBUG64_STAMP)
$(1)/boot_runtime64.o $(1)/boot_smoke64.o : $(A64_BOOT_TEST_STAMP)
$(1)/font64.o : $(FONT_DIR)/hankaku.bin $(FONT_DIR)/H04.FNT
$(1)/vectors64.o $(1)/user64.o : $(A64_ARCH_DIR)/exception_macros64.inc \
	$(SRC64_DIR)/include/arch/exception_frame64.h

$(1)/kernel64.elf $(1)/kernel64.map &: $(2) $(A64_ARCH_DIR)/kernel64.ld 64bit/mk/aarch64.mk
	@$$(MKDIR) $$(dir $$@)
	$$(A64_LD) --defsym=KERNEL_RAM_BASE=$(3) $$(A64_LDFLAGS) \
		-Map=$(1)/kernel64.map -o $(1)/kernel64.elf $(2)

$(call A64_LWIP_RULES,$(1))
endef

$(eval $(call A64_KERNEL_RULES,$(A64_BUILD_DIR),$(A64_OBJS),0))
$(eval $(call A64_KERNEL_RULES,$(A64_QEMU_BUILD_DIR),$(A64_QEMU_OBJS),0x40000000))

$(A64_IMAGE) : $(A64_ELF) $(A64_BUILD_DIR)/kernel64.map
$(A64_QEMU_IMAGE) : $(A64_QEMU_ELF) $(A64_QEMU_BUILD_DIR)/kernel64.map
$(A64_IMAGE) $(A64_QEMU_IMAGE) :
	$(A64_OBJCOPY) -O binary $< $@

A64_APP_BASE_CFLAGS = -O2 -ffreestanding -nostdlib -mgeneral-regs-only \
	-fno-stack-protector -fno-pic -fno-pie -fno-asynchronous-unwind-tables \
	-fno-unwind-tables -I$(APP64_DIR)/crt/include
A64_APP_CFLAGS = $(A64_APP_BASE_CFLAGS) $(WARN64_CFLAGS)

$(A64_APP_BUILD_DIR)/crt0.o : $(APP64_DIR)/crt/crt0_aarch64.S
	@$(MKDIR) $(dir $@)
	$(A64_CC) $(A64_APP_CFLAGS) -c $< -o $@

$(addprefix $(A64_APP_BUILD_DIR)/,$(addsuffix .o,$(APP64_CRT_COMMON_NAMES))) : \
	$(A64_APP_BUILD_DIR)/%.o : $(APP64_DIR)/crt/%.c
	@$(MKDIR) $(dir $@)
	$(A64_CC) $(A64_APP_CFLAGS) -c $< -o $@

$(A64_APP_BUILD_DIR)/malloc.o : $(APP64_DIR)/crt/malloc.c
	@$(MKDIR) $(dir $@)
	$(A64_CC) $(A64_APP_CFLAGS) -c $< -o $@

define A64_APP_RULES
$(A64_APP_BUILD_DIR)/$(1).o : $(APP64_DIR)/$(1)/$(1).c
	@$$(MKDIR) $$(dir $$@)
	$$(A64_CC) $$(A64_APP_CFLAGS) -c $$< -o $$@

$(A64_APP_BUILD_DIR)/$(1).elf : $(A64_APP_BUILD_DIR)/$(1).o \
	$$(A64_APP_CRT_OBJS) $$(A64_APP_EXTRA_OBJS_$(1)) \
	$(APP64_DIR)/app64.ld
	$$(A64_CC) -nostdlib -static -T $(APP64_DIR)/app64.ld \
		-Wl,-Map=$(A64_APP_BUILD_DIR)/$(1).map -o $$@ \
		$(A64_APP_BUILD_DIR)/$(1).o $$(A64_APP_CRT_OBJS) \
		$$(A64_APP_EXTRA_OBJS_$(1))
endef

$(foreach app,$(APP64_SINGLE_NAMES),$(eval $(call A64_APP_RULES,$(app))))

aarch64-stage : aarch64-mpy-foundation $(A64_BOOT_STAGE_INPUTS) $(A64_BOOT_STAGER)
	$(PYTHON) $(A64_BOOT_STAGER) $(A64_BOOT_DIR) $(A64_BOOT_STAGE_SPECS)

aarch64 : aarch64-stage
	@echo "Pi 5 로그인에는 부트 파일과 별도 루트 파티션이 필요합니다 ($(A64_ROOT_IMAGE))."
	@echo "새 SD 카드용 전체 이미지는 make aarch64-sd로 만드세요."

aarch64-qemu : aarch64-mpy-foundation $(A64_QEMU_IMAGE)

.PHONY : test-a64-qemu-boot
test-a64-qemu-boot : $(A64_QEMU_IMAGE)
	$(PYTHON) $(TOOL64PATH)/aarch64_boot64.py --qemu $(A64_QEMU) --image $<

clean-a64 :
	$(DEL) $(A64_BUILD_DIR) $(A64_QEMU_BUILD_DIR) $(A64_APP_BUILD_DIR) $(A64_BOOT_TEST_STAMP) \
		$(A64_BOOT_DIR) \
		$(A64_BOOT_DIR).tmp $(BUILD64_DIR)/aarch64-rootfs \
		$(BUILD64_DIR)/aarch64-rootfs-nano $(BUILD64_DIR)/aarch64-rootfs-busybox \
		$(BUILD64_DIR)/aarch64-rootfs-nano-busybox \
		$(IMG64_DIR)/pi5.img $(IMG64_DIR)/pi5-nano.img \
		$(IMG64_DIR)/pi5-busybox.img $(IMG64_DIR)/pi5-nano-busybox.img \
		$(IMG64_DIR)/aarch64-qemu.img $(IMG64_DIR)/aarch64-qemu-nano.img \
		$(IMG64_DIR)/aarch64-qemu-busybox.img $(IMG64_DIR)/aarch64-qemu-nano-busybox.img

-include $(A64_OBJS:.o=.d) $(A64_QEMU_OBJS:.o=.d)
