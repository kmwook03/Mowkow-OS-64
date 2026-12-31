# ===========================================================================
# Mowkow OS
#
# 트리가 둘이고 툴체인도 둘이다. 빌드에 필요한 파일은 32bit/, 64bit/,
# common/ 으로 나누어 두었고, 규칙도 그 아래에 트리별로 들어 있다.
#
#   common/mk/config.mk    디렉터리, 도구, 컴파일 옵션 (공통)
#   32bit/mk/x86.mk        32비트 트리: 32bit/src, 32bit/app -> img/haribote.img
#   64bit/mk/micropython.mk 사용자 MicroPython 소스 목록
#   64bit/mk/x86_64.mk     64비트 트리: 64bit/src64, 64bit/app64 -> img64/mowkow64-nano-busybox.img
#
# 무엇을 만들 수 있는지는 `make help`.
# ===========================================================================

include common/mk/config.mk
include 32bit/mk/x86.mk
include 64bit/mk/common64.mk
include 64bit/mk/micropython.mk
include 64bit/mk/lwip.mk
include 64bit/mk/x86_64.mk
include 64bit/mk/aarch64.mk
include 64bit/mk/nano64.mk
include 64bit/mk/unix64.mk

# 32비트 이미지가 기본. include 순서와 상관없이 이것이 기본 목표가 되도록
# .DEFAULT_GOAL로 못 박는다.
.DEFAULT_GOAL := default

.PHONY : default help info \
	run iso clean $(APPS) \
	x86_64 run64 run64-ahci parity64 parity64-ahci clean64 mpy-qstr \
	AArch64 aarch64 aarch64-stage aarch64-qemu aarch64-mpy-foundation clean-a64 \
	style64 check64 test64-host test64-qemu test64-qemu-ahci

default : $(IMG_FILE)

AArch64 : aarch64

help :
	@echo "Mowkow OS"
	@echo ""
	@echo "  32비트 (32bit/  ->  img/haribote.img)"
	@echo "    make            이미지 빌드 (기본)"
	@echo "    make run        QEMU로 실행 (플로피)"
	@echo "    make iso        이미지를 ISO로 변환"
	@echo "    make clean      build/ img/ 지우기"
	@echo ""
	@echo "  64비트 (64bit/  ->  $(IMG64_FILE))"
	@echo "    make x86_64     나노·BusyBox 포함 이미지 빌드"
	@echo "    UNIX64_NANO=0 UNIX64_BUSYBOX=0  나노와 BusyBox 없이 빌드"
	@echo "    make run64      QEMU로 실행 (IDE, ATA PIO 경로)"
	@echo "    make run64-ahci QEMU로 실행 (q35 + AHCI 경로)"
	@echo "    make parity64   머꼬 병행 검사 (호스트 CPython과 견주기)"
	@echo "    make parity64-ahci  같은 검사를 q35 + AHCI로 실행"
	@echo "    make clean64    build64/ img64/ 지우기"
	@echo "    BOOT_TEST64=1   부팅 중 파괴적 FAT32 쓰기 검사를 명시적으로 활성화"
	@echo "    TASK_STACK_DEBUG64=1  태스크 스택 guard/사용량 검사를 활성화"
	@echo ""
	@echo "  AArch64 (Raspberry Pi 5, QEMU virt)"
	@echo "    make aarch64    Pi 5 커널·부트 파일·나노와 BusyBox가 담긴 ext2 빌드"
	@echo "    make aarch64-sd  새 SD 카드용 Pi 5 전체 이미지 빌드 (FAT32와 ext2)"
	@echo "    make aarch64-stage  build64/aarch64-boot/ 동기화"
	@echo "    make aarch64-qemu  QEMU virt 커널과 FAT32·ext2 디스크 빌드"
	@echo "    make run-a64-qemu  작업 디스크로 virt 데스크톱 실행 (시스템종료로 저장)"
	@echo "    make test-a64-qemu-boot  디스크 없이 virt 부팅·메모리·타이머 선점 검사"
	@echo "    make test-a64-qemu-storage  virt 마운트·파일 읽기·디스크 오류 검사"
	@echo "    make test-a64-qemu-login  virt 화면·한글 글꼴·UNIX 셸과 init 누락 검사"
	@echo "    make test-a64-qemu-input  virt 한글 입력·창 전환·나노 저장 검사"
	@echo "    make test-a64-qemu-process  virt 두 창에서 프로세스·TLS·부동소수점·예외 격리 검사"
	@echo "    make test-a64-qemu-shutdown  virt 종료 권한·재부팅·한글 파일 보존 검사"
	@echo "    make clean-a64  AArch64 빌드 산출물 지우기"
	@echo ""
	@echo "  64비트 검사"
	@echo "    make style64    자체 소스 스타일 검사"
	@echo "    make check64    스타일·호스트 테스트·양 아키텍처 빌드"
	@echo "    make nano64-compat  nano 파일·UTF 기반 계층 양 아키텍처 빌드"
	@echo "    make nano64-apps    GNU nano ELF 양 아키텍처 링크"
	@echo "    make test64-login[-ahci]    일반 이미지 부팅·로그인·창 재사용·종료 권한 검사"
	@echo "    make test64-qemu       QEMU IDE 회귀 검사"
	@echo "    make test64-qemu-ahci  QEMU AHCI 회귀 검사"
	@echo "    make test64-process[-ahci]  네 앱 동시 실행·문맥 복귀 검사"
	@echo "    make test64-nano-storage[-ahci]  일회용 이미지 nano 저장 검증"
	@echo "    make test64-shutdown[-ahci]  시스템 종료·재부팅 파일 보존 검사"
	@echo "    make test64-ext2[-ahci]      ext2 재부팅 확인·디스크 오류 주입 검사"
	@echo "    make test64-socket[-ahci]    소켓: 연결·거절·부분 전송·대기 중 닫기 검사"
	@echo "    make test64-ipc[-ahci]       파이프·시그널·다단 실행·대기 중 창 닫기 검사"
	@echo "    make test64-thread[-ahci]    thread 선점·종료·exec·시그널·공유 파일·mmap 검사"
	@echo "    make test64-tty[-ahci]       터미널 입력·작업 제어·한글 조합·창 크기·끊김 검사"
	@echo "    make test64-shell[-ahci]     UNIX 셸의 명령·파이프·작업 제어·창 닫기 검사"
	@echo ""
	@echo "  그 밖에"
	@echo "    make info       찾아낸 소스와 앱 목록 보기"
	@echo "    make mpy-qstr   MicroPython 생성 헤더만 만들기"

info :
	@echo "[32비트 커널]     $(KERNEL_SRCS)"
	@echo "[32비트 드라이버] $(DRIVERS_SRCS)"
	@echo "[32비트 라이브러리] $(LIB_SRCS)"
	@echo "[32비트 앱]       $(APPS)"
	@echo "[64비트 커널]     $(KERNEL64_C_SRCS)"
	@echo "[64비트 앱]       $(APP64_NAMES)"
	@echo "[커널 크기 상한]  $(KERNEL64_SECTORS) 섹터"

style64 :
	$(PYTHON) $(TOOL64PATH)/check_style64.py

test64-host :
	$(PYTHON) -m unittest discover -s 64bit/tests -p 'test_*.py'

check64 : style64 test64-host x86_64 aarch64 aarch64-qemu nano64-compat nano64-apps \
	unix64-sdk unix64-bin $(APP64_TARGETS) $(A64_APP_TARGETS)

# The Pi firmware loads the kernel by name from FAT. Use the same manifest
# as staging, even if another build has since replaced the staging directory.
A64_SD_DISK = $(IMG64_DIR)/pi5$(UNIX64_IMAGE_SUFFIX).img
.PHONY : aarch64-sd
aarch64-sd : $(A64_SD_DISK)
	@echo "Pi 5 새 SD 카드용 전체 이미지: $<"

$(A64_SD_DISK) : $(A64_ROOT_IMAGE) $(A64_BOOT_STAGE_INPUTS) $(MKFAT32) \
		Makefile 64bit/mk/aarch64.mk
	@$(MKDIR) $(dir $@)
	$(PYTHON) $(MKFAT32) --aarch64 $@ $< $(A64_BOOT_STAGE_SPECS)

.PHONY : test-a64-qemu-input
test-a64-qemu-input : $(A64_QEMU_IMAGE) $(A64_QEMU_DISK)
	$(PYTHON) -B $(TOOL64PATH)/aarch64_input64.py --qemu $(A64_QEMU) \
		--image $(A64_QEMU_IMAGE) --disk $(A64_QEMU_DISK) \
		--log $(A64_QEMU_BUILD_DIR)/input$(UNIX64_IMAGE_SUFFIX).log \
		$(if $(filter 0,$(UNIX64_NANO)),--no-nano)

A64_SESSION_PROBE = $(A64_QEMU_BUILD_DIR)/session.elf
$(A64_SESSION_PROBE) : 64bit/tests/aarch64_session64.c $(UNIX64_DIR)/bin/lib.c \
		$(UNIX64_DIR)/bin/lib.h $(UNIX64_aarch64_LIB)/crt1.o \
		$(UNIX64_aarch64_LIB)/syscall64.o $(UNIX64_aarch64_LIB)/unix64.ld Makefile
	@$(MKDIR) $(dir $@)
	$(A64_CC) $(UNIX64_BIN_FLAGS) -mgeneral-regs-only -I$(UNIX64_aarch64_INCLUDE) \
		-I$(UNIX64_DIR)/bin -nostdlib -static -Wl,-z,noexecstack \
		-Wl,-T,$(UNIX64_aarch64_LIB)/unix64.ld -o $@ $(UNIX64_aarch64_LIB)/crt1.o \
		$< $(UNIX64_DIR)/bin/lib.c $(UNIX64_aarch64_LIB)/syscall64.o

.PHONY : test-a64-qemu-process
test-a64-qemu-process : $(A64_QEMU_IMAGE) $(A64_QEMU_DISK) $(A64_SESSION_PROBE)
	$(PYTHON) -B $(TOOL64PATH)/aarch64_process64.py --qemu $(A64_QEMU) \
		--image $(A64_QEMU_IMAGE) --disk $(A64_QEMU_DISK) --probe $(A64_SESSION_PROBE) \
		--log $(A64_QEMU_BUILD_DIR)/process$(UNIX64_IMAGE_SUFFIX).log

.PHONY : test-a64-qemu-shutdown
test-a64-qemu-shutdown : $(A64_QEMU_IMAGE) $(A64_QEMU_DISK)
	$(PYTHON) -B $(TOOL64PATH)/aarch64_shutdown64.py --qemu $(A64_QEMU) \
		--image $(A64_QEMU_IMAGE) --disk $(A64_QEMU_DISK) \
		--log $(A64_QEMU_BUILD_DIR)/shutdown$(UNIX64_IMAGE_SUFFIX)

test64-qemu : $(TEST_IMG64_FILE)
	$(PYTHON) $(TOOL64PATH)/app_regression64.py --image $(TEST_IMG64_FILE)

test64-qemu-ahci : $(TEST_IMG64_FILE)
	$(PYTHON) $(TOOL64PATH)/app_regression64.py --image $(TEST_IMG64_FILE) --ahci

.PHONY : test64-shutdown test64-shutdown-ahci
test64-shutdown : $(TEST_IMG64_FILE)
	$(PYTHON) $(TOOL64PATH)/shutdown_regression64.py --image $(TEST_IMG64_FILE) \
		$(if $(SHUTDOWN_LOG64),--log $(SHUTDOWN_LOG64))

test64-shutdown-ahci : $(TEST_IMG64_FILE)
	$(PYTHON) $(TOOL64PATH)/shutdown_regression64.py --image $(TEST_IMG64_FILE) --ahci \
		$(if $(SHUTDOWN_LOG64),--log $(SHUTDOWN_LOG64))

# ext2 readback across reboots, then QEMU read, write and flush faults.
.PHONY : test64-ext2 test64-ext2-ahci
test64-ext2 : $(TEST_IMG64_FILE) unix64-sdk
	$(PYTHON) $(TOOL64PATH)/ext2_regression64.py $(if $(EXT2_LOG64),--log $(EXT2_LOG64))

test64-ext2-ahci : $(TEST_IMG64_FILE) unix64-sdk
	$(PYTHON) $(TOOL64PATH)/ext2_regression64.py --ahci $(if $(EXT2_LOG64),--log $(EXT2_LOG64))

# Sockets between processes and threads.
.PHONY : test64-socket test64-socket-ahci
test64-socket : $(TEST_IMG64_FILE) unix64-sdk
	$(PYTHON) $(TOOL64PATH)/socket_regression64.py $(if $(SOCKET_LOG64),--log $(SOCKET_LOG64))

test64-socket-ahci : $(TEST_IMG64_FILE) unix64-sdk
	$(PYTHON) $(TOOL64PATH)/socket_regression64.py --ahci \
		$(if $(SOCKET_LOG64),--log $(SOCKET_LOG64))

# Pipes, signals and groups between processes, and closing one that waits.
.PHONY : test64-ipc test64-ipc-ahci
test64-ipc : $(TEST_IMG64_FILE) unix64-sdk
	$(PYTHON) $(TOOL64PATH)/ipc_regression64.py $(if $(IPC_LOG64),--log $(IPC_LOG64))

test64-ipc-ahci : $(TEST_IMG64_FILE) unix64-sdk
	$(PYTHON) $(TOOL64PATH)/ipc_regression64.py --ahci $(if $(IPC_LOG64),--log $(IPC_LOG64))

# Threads of one process: preemption, exit, exec, signals and shared files.
.PHONY : test64-thread test64-thread-ahci
test64-thread : $(TEST_IMG64_FILE) unix64-sdk
	$(PYTHON) $(TOOL64PATH)/thread_regression64.py $(if $(THREAD_LOG64),--log $(THREAD_LOG64))

test64-thread-ahci : $(TEST_IMG64_FILE) unix64-sdk
	$(PYTHON) $(TOOL64PATH)/thread_regression64.py --ahci $(if $(THREAD_LOG64),--log $(THREAD_LOG64))

# The terminal of a UNIX program: line and raw input, jobs, Hangul, resize, hangup.
.PHONY : test64-tty test64-tty-ahci
test64-tty : $(TEST_IMG64_FILE) unix64-sdk
	$(PYTHON) $(TOOL64PATH)/tty_regression64.py $(if $(TTY_LOG64),--log $(TTY_LOG64))

test64-tty-ahci : $(TEST_IMG64_FILE) unix64-sdk
	$(PYTHON) $(TOOL64PATH)/tty_regression64.py --ahci $(if $(TTY_LOG64),--log $(TTY_LOG64))

# The bundled shell: commands, pipelines, job control and closed windows.
.PHONY : test64-shell test64-shell-ahci
test64-shell : $(TEST_IMG64_FILE) unix64-sdk
	$(PYTHON) $(TOOL64PATH)/shell_regression64.py $(if $(SHELL_LOG64),--log $(SHELL_LOG64))

test64-shell-ahci : $(TEST_IMG64_FILE) unix64-sdk
	$(PYTHON) $(TOOL64PATH)/shell_regression64.py --ahci \
		$(if $(SHELL_LOG64),--log $(SHELL_LOG64))

# Concurrent private processes, user-copy boundaries and isolated protection faults.
.PHONY : test64-process test64-process-ahci
test64-process : $(TEST_IMG64_FILE)
	$(PYTHON) $(TOOL64PATH)/process_regression64.py --image $(TEST_IMG64_FILE) \
		$(if $(PROCESS_LOG64),--log $(PROCESS_LOG64))

test64-process-ahci : $(TEST_IMG64_FILE)
	$(PYTHON) $(TOOL64PATH)/process_regression64.py --image $(TEST_IMG64_FILE) --ahci \
		$(if $(PROCESS_LOG64),--log $(PROCESS_LOG64))

# Exercise the shipped editor on disposable images, including exact readback.
.PHONY : test64-nano-storage test64-nano-storage-ahci
test64-nano-storage : $(TEST_IMG64_FILE) $(NANO64_APP_BUILD)/x86_64/nano.elf
	$(PYTHON) $(TOOL64PATH)/nano_storage_regression64.py \
		$(if $(NANO_STORAGE_LOG64),--log $(NANO_STORAGE_LOG64))

test64-nano-storage-ahci : $(TEST_IMG64_FILE) $(NANO64_APP_BUILD)/x86_64/nano.elf
	$(PYTHON) $(TOOL64PATH)/nano_storage_regression64.py --ahci \
		$(if $(NANO_STORAGE_LOG64),--log $(NANO_STORAGE_LOG64))
