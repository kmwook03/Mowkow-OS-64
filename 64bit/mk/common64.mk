# ---------------------------------------------------------------------------
# 64-bit source inventories shared by x86_64 and AArch64.
#
# Keep architecture-neutral sources here.  Architecture makefiles append only
# their platform entry points and drivers; this prevents one port from silently
# omitting a new common subsystem.
# ---------------------------------------------------------------------------

# Each application set retains its own disk and staging tree.
UNIX64_NANO ?= 1
UNIX64_BUSYBOX ?= 1
UNIX64_IMAGE_SUFFIX = $(if $(filter 1,$(UNIX64_NANO)),-nano)$(if $(filter 1,$(UNIX64_BUSYBOX)),-busybox)

# -- 이미지에 넣을 파이썬 소스 (py64/ 바로 아래, 이름이 곧 파일 이름) --
# 머꼬 모듈은 py64/머꼬/ 아래 있고 이미지에서는 루트에 평평하게 놓인다.
PY64_FILES = $(wildcard $(PY64_DIR)/*.PY) $(wildcard $(PY64_DIR)/*.SCM) \
	$(wildcard $(PY64_DIR)/*.py) $(wildcard $(PY64_DIR)/*.scm) \
	$(wildcard $(PY64_DIR)/머꼬/*.py) $(wildcard $(PY64_DIR)/머꼬/*.scm) \
	$(wildcard $(PY64_DIR)/머꼬/*.mk) 64bit/unix64/python/mowio.py

COMMON64_C_SRCS = \
	$(SRC64_DIR)/kernel/address_space64.c \
	$(SRC64_DIR)/drivers/block64.c \
	$(SRC64_DIR)/drivers/graphic64.c \
	$(SRC64_DIR)/kernel/cache64.c \
	$(SRC64_DIR)/kernel/console64.c \
	$(SRC64_DIR)/kernel/console_render64.c \
	$(SRC64_DIR)/kernel/console_editor64.c \
	$(SRC64_DIR)/kernel/console_command64.c \
	$(SRC64_DIR)/kernel/console_queue64.c \
	$(SRC64_DIR)/kernel/console_tty64.c \
	$(SRC64_DIR)/kernel/console_escape64.c \
	$(SRC64_DIR)/kernel/devfs64.c \
	$(SRC64_DIR)/kernel/elf64_loader.c \
	$(SRC64_DIR)/kernel/ext2_64.c \
	$(SRC64_DIR)/kernel/fd64.c \
	$(SRC64_DIR)/kernel/fd64_fat.c \
	$(SRC64_DIR)/kernel/fd64_dir.c \
	$(SRC64_DIR)/kernel/framebuffer64.c \
	$(SRC64_DIR)/kernel/gui64.c \
	$(SRC64_DIR)/kernel/memory64.c \
	$(SRC64_DIR)/kernel/mtask64.c \
	$(SRC64_DIR)/kernel/mutex64.c \
	$(SRC64_DIR)/kernel/net64.c \
	$(SRC64_DIR)/kernel/process64.c \
	$(SRC64_DIR)/kernel/pipe64.c \
	$(SRC64_DIR)/kernel/socket64.c \
	$(SRC64_DIR)/kernel/socket_inet64.c \
	$(SRC64_DIR)/kernel/signal64.c \
	$(SRC64_DIR)/kernel/process_file64.c \
	$(SRC64_DIR)/kernel/process_exec64.c \
	$(SRC64_DIR)/kernel/sheet64.c \
	$(SRC64_DIR)/kernel/shutdown64.c \
	$(SRC64_DIR)/kernel/syscall64.c \
	$(SRC64_DIR)/kernel/tmpfs64.c \
	$(SRC64_DIR)/kernel/pty64.c \
	$(SRC64_DIR)/kernel/tty64.c \
	$(SRC64_DIR)/kernel/unix_bridge64.c \
	$(SRC64_DIR)/kernel/unix_wait64.c \
	$(SRC64_DIR)/kernel/unix_mmap64.c \
	$(SRC64_DIR)/kernel/file_map64.c \
	$(SRC64_DIR)/kernel/credentials64.c \
	$(SRC64_DIR)/kernel/user_access64.c \
	$(SRC64_DIR)/kernel/vfs64.c \
	$(SRC64_DIR)/kernel/vfs_fat64.c \
	$(SRC64_DIR)/kernel/vfs_path64.c \
	$(SRC64_DIR)/kernel/window64.c \
	$(SRC64_DIR)/lib/draw64.c \
	$(SRC64_DIR)/lib/fifo64.c \
	$(SRC64_DIR)/lib/hangul64.c \
	$(SRC64_DIR)/lib/keymap64.c \
	$(SRC64_DIR)/lib/kstring64.c \
	$(SRC64_DIR)/lib/utf864.c

# app64/crt is a runtime, not an application.  Every other direct child is an
# application whose output uses the directory name. GNU nano uses the shared
# multi-source rules; the remaining applications have one primary C source.
APP64_DIRS = $(wildcard $(APP64_DIR)/*/)
APP64_NAMES = $(filter-out crt,$(notdir $(patsubst %/,%,$(APP64_DIRS))))
APP64_SINGLE_NAMES = $(filter-out 나노,$(APP64_NAMES))

# Native gates and wrappers are linked by both app architectures.
APP64_CRT_COMMON_NAMES = syscall syscall_arch64 string

# Nano's private dependencies stay outside app64 discovery. The upstream ELF
# is installed under the existing 나노 name by nano64.mk for both architectures.
NANO64_DIR = 64bit/nano64
NANO64_COMPAT_SRCS = $(NANO64_DIR)/file64.c $(NANO64_DIR)/utf64.c \
	$(NANO64_DIR)/headers64.c $(SRC64_DIR)/lib/utf864.c
NANO64_PORT_SRCS = $(NANO64_DIR)/libc64.c $(NANO64_DIR)/format64.c \
	$(NANO64_DIR)/posix64.c $(NANO64_DIR)/curses64.c $(NANO64_DIR)/message64.c
NANO64_VENDOR_NAMES = chars cut files global help move nano prompt search text utils winio
