# 공통 시스템 구조

[프로젝트 소개](../README.md) · [x86_64](platforms/x86_64.md) · [Raspberry Pi 5](platforms/raspberry-pi-5.md)

두 64비트 포트가 공유하는 커널·앱·인터프리터의 책임과 인터페이스를 설명합니다.
부팅, 주소 매핑, syscall 레지스터, 장치와 실행 절차는 각 플랫폼 문서에 있습니다.
셸 명령은 저장소 루트에서 실행합니다. 커널 소스의 짧은 경로는
`64bit/src64/` 기준이며, 빌드·앱·도구 경로는 저장소 루트 기준입니다.

- [아키텍처 개요](#아키텍처-개요)
- [메모리와 태스크](#메모리와-태스크)
- [프로세스와 syscall](#프로세스와-syscall)
- [저장 장치 계층](#저장-장치-계층)
- [네트워크](#네트워크)
- [GUI와 다중 콘솔](#gui와-다중-콘솔)
- [머꼬 인터프리터](#머꼬-인터프리터)
- [빌드와 검증](#빌드와-검증)
- [프로젝트 디렉터리](#프로젝트-디렉터리)
- [공통 한계](#공통-한계)

## 아키텍처 개요

32비트 참조 구현은 교재 툴체인, TSS 하드웨어 전환, LDT 세그먼트 보호와
FAT12 RAM 디스크를 사용합니다. 64비트 트리는 이를 표준 크로스 툴체인,
소프트웨어 문맥 관리, 정적 ELF64와 실제 블록 I/O로 확장했습니다.
64비트 앱은 프로세스별 페이지 테이블과 R/RW/RX 권한으로 분리하며,
syscall은 전체 사용자 범위와 방향별 권한을 검사한 뒤 커널 별칭으로 복사합니다.
Pi 5의 실제 EL0/EL1 격리 검증은 아직 수행하지 않았습니다.

| 영역 | 32비트 참조 | 공용 64비트 구현 |
|-|-|-|
| 소스 | `32bit/src/`, `32bit/app/` | `64bit/src64/`, `64bit/unix64/` |
| 앱 형식 | 교재 `.hrb` (Hari 시그니처) | 정적 ELF64 (`ET_EXEC`, `PT_LOAD`) |
| 저장 장치 | 플로피 FAT12, 전체 이미지를 RAM에 상주 | ext2 루트, FAT32/VFAT 부트 볼륨 |
| 태스크 | TSS 하드웨어 전환 | 공용 run queue와 플랫폼별 소프트웨어 문맥 전환 |
| 스크립트 | C로 다시 쓴 머꼬 | 사용자 MicroPython v1.28 위에서 파이썬 머꼬 실행 |

64비트 트리는 사용자 영역, 시스템 콜 인터페이스, 공용 커널, 하드웨어 추상화 계층(HAL)으로
나뉩니다. MicroPython도 정적 ELF64 앱입니다. 파이썬과 머꼬는 사용자 모드에서
실행하며 UNIX v1 시스템 콜로 파일과 터미널에 접근합니다.

```mermaid
flowchart TB
    subgraph users ["사용자 영역 · Ring 3 / EL0"]
        session["창별 init → login → sh"]
        apps["기본 도구 · MicroPython · 머꼬"]
        optional["정적 mlibc · BusyBox · GNU nano"]
    end
    session --> abi
    apps --> abi
    optional --> abi
    abi["UNIX v1 · int 0x80 / svc #0"]
    subgraph kernel ["공용 커널 · Ring 0 / EL1"]
        abi --> proc["프로세스 · 스레드 · 시그널"]
        proc --> mm["주소 공간 · ELF 로더"]
        proc --> sched["태스크 · 스케줄러"]
        abi --> fd["파일 디스크립터 · 열린 파일"]
        fd --> tty["TTY · PTY"]
        tty --> gui["한글 조합 · 콘솔 · GUI"]
        fd --> ipc["파이프 · 로컬 소켓"]
        fd --> net["IPv4 소켓 · lwIP"]
        fd --> vfs["VFS"]
        vfs --> ram["tmpfs · devfs"]
        vfs --> fat["FAT32 /boot"]
        vfs --> ext["ext2 /"]
        fat --> cache["쓰기 지연 캐시"]
        cache --> block["블록 I/O"]
        ext --> block
    end
    block --> disk["ATA PIO · AHCI · SDHCI"]
    net --> nic["루프백 · x86_64의 e1000/e1000e"]
    sched --> hal["플랫폼별 문맥 전환 · IRQ · 타이머"]
    gui --> video["프레임버퍼 · PS/2 또는 USB HID"]
```

`include/arch/platform64.h`와 각 아키텍처의 `platform64.c`가 IRQ 상태 저장·복원,
정지, 태스크 문맥 전환과 프레임버퍼 갱신을 연결합니다. 타이머와 입력 장치는
플랫폼별 초기화 경로에서 공용 이벤트를 만듭니다. `BLOCK64_OPS`는 전송 장치의
차이를 감춥니다.

주요 모듈의 책임은 다음과 같습니다. 아래 소스 경로는 `64bit/src64/` 기준입니다.

| 영역 | 구현과 경계 |
|-|-|
| 콘솔 | 공개 API `include/console64.h`는 `CONSOLE64` 내부 구조를 숨김. 상태와 모듈 간 연결은 `kernel/console_internal64.h`에 한정 |
| 콘솔 수명·입출력 | `kernel/console64.c`는 슬롯·태스크 수명, `console_queue64.c`는 키 FIFO·raw 이벤트 대기 |
| 콘솔 표시·입력 | `console_render64.c`가 표시, `console_tty64.c`가 터미널 입력과 한글 조합을 담당. 명령 해석은 사용자 셸에서 수행 |
| GUI·그리기 | `kernel/gui64.c`의 `GUI_CONTEXT64`가 창·버퍼 소유권 관리. `lib/draw64.c`와 `kernel/framebuffer64.c`가 경계 검사와 출력 형식 담당 |
| FAT32 | `kernel/fd64.c`는 공개 파일 API·mount·동기화, `fd64_fat.c`는 FAT·클러스터, `fd64_dir.c`는 VFAT 이름·디렉터리 순회. 내부 계약은 `fd64_internal.h` |
| 실행 | `kernel/elf64_loader.c`가 ELF 검증·적재, `process64.c`가 프로세스·스레드 수명, `process_exec64.c`가 이미지 교체 담당 |
| 시스템 콜 | `kernel/syscall64.c`가 ABI를 구분하고 `unix_bridge64.c`가 UNIX 호출 처리 |
| 파일 | `kernel/process_file64.c`가 FD와 열린 파일을 관리하고 `vfs64.c`가 경로·마운트 해석 |
| 터미널 | `kernel/tty64.c`가 줄 편집·전경 그룹, `pty64.c`가 가상 터미널, `console_escape64.c`가 화면 제어 처리 |
| MicroPython | `64bit/unix64/python/main.c`가 VM과 REPL을, `files.c`가 파일과 소스 읽기를 담당 |

## 메모리와 태스크

공용 가용 목록(free list) 기반 할당기 `memory64.c`는 커널 정적 영역과 고정 사용자 이미지 창을
일반 메모리 풀에서 제외합니다. 주소 배치와 매핑 방식은 각 플랫폼 문서에 있습니다.

할당기는 정렬과 주소·크기 overflow, 풀 밖 반환, 중첩·중복 반환을 검사합니다.
free-list 조작은 `platform_irq_save64()`/`platform_irq_restore64()`로 보호하며,
`memman64_validate()`로 정렬·순서·비중첩 조건을 검사할 수 있습니다.

`mtask64.c`는 run queue와 상태 전이를 관리하고, 플랫폼별 문맥 구성·전환 경로를
연결합니다. 레벨 10단, 레벨 안에서 라운드 로빈, 잠든 태스크는 큐에서 제외,
최하위 레벨에 idle 태스크를 두는 정책을 사용합니다.

* `task_kill64` — 닫기 준비를 마친 콘솔을 다른 태스크가 회수할 때 스택을 반납합니다. 현재 태스크 자신은 제거할 수 없습니다.
* `struct TASK64`의 `process`/`is_user`/`kernel_rsp` — 시스템 콜이 현재 실행 중인 프로세스를 태스크에서 찾습니다.
* 상태 검증과 sleep/wake — enum 상태와 IRQ-safe run queue를 사용하고, 대기 준비와 실제 sleep을 나누어 그 사이의 wake를 보존합니다.
* FIFO — put/get은 IRQ-safe하며, 큐 임계 구역을 해제한 뒤 태스크를 깨웁니다. 오버런 횟수도 보존합니다.
* `TASK_STACK_DEBUG64=1` — 태스크 스택의 guard와 최대 사용량 검사를 켭니다. 가드 페이지를 제공하는 기능은 아닙니다.

## 프로세스와 syscall

일반 이미지는 창마다 `/bin/init`을 UNIX v1 프로세스로 시작합니다.
`init`은 창의 세션을 이끌며 `/bin/login`을 실행합니다. 인증을 마치면
`login`은 사용자 권한으로 `/bin/sh`를 실행합니다. 셸은 fork·exec·wait와
프로세스 그룹으로 파이프라인과 전경·배경 작업을 관리합니다.
커널의 PID 1은 부모를 잃은 프로세스를 인계받습니다. 창마다 시작하는 `init`은
별도의 사용자 프로세스입니다. 기본 명령은 UNIX SDK의 시스템 콜을 직접 사용하고,
기본 셸 ash를 제공하는 BusyBox와 nano는 mlibc를 정적으로 링크합니다.

`fork`는 호출한 스레드만 자식에 만들고 전용 메모리를 즉시 복사합니다.
`execve`는 새 주소 공간에 이미지와 스택을 준비합니다. 준비에 실패하면 기존
프로그램이 계속 실행되고, 성공하면 나머지 스레드를 정리한 뒤 같은 PID로
교체합니다. 종료한 자식의 상태는 부모가 `waitpid`로 회수합니다.

한 프로세스의 스레드는 주소 공간, 파일 디스크립터(FD) 표와 현재 디렉터리를
공유합니다. 스레드별로 사용자 레지스터, TLS, 시그널 마스크와 커널 진입
스택을 둡니다. `mmap`은 익명 메모리와 일반 파일의 전용·공유 매핑을 지원합니다.
초기 사용자 스택 양쪽은 매핑하지 않으며 코드 쓰기와 힙·스택 실행을 차단합니다.

ELF 로더는 빌드 아키텍처에 맞는 `EM_X86_64`/`EM_AARCH64` 정적 `ET_EXEC`만
받습니다. UNIX v1은 `PT_NOTE`에 `MOWKOW` 버전 1을 표시합니다.
로더는 헤더와 세그먼트의 범위, 정렬, 겹침을 검사합니다. `PT_LOAD`가 하나 이상
있어야 하고 진입점은 실행 가능한 세그먼트 안에 있어야 합니다. 같은 가상 주소라도
프로세스마다 별도 물리 메모리에 연결하며 한 페이지에 쓰기와 실행 권한이 함께 필요한
ELF는 거절합니다.
스케줄러는 태스크와 CR3/TSS.rsp0 또는 TTBR0/EL1 프레임을 함께 전환합니다.
`user_access64.c`는 사용자 버퍼 전체의 페이지 권한을 읽기·쓰기 방향에 맞게
검사합니다. 파일과 터미널의 입출력에는 커널 버퍼를 사용하며 입력 대기 중에도
사용자 매핑과 물리 메모리를 유지합니다.
사용자 예외는 시그널 처리기로 전달하거나 해당 프로세스를 종료합니다.

syscall 번호와 연산 의미는 두 플랫폼에서 공유합니다. 진입 명령·레지스터 규약은
[x86_64 ABI](platforms/x86_64.md#태스크와-사용자-모드-진입)와
[Pi 5 ABI](platforms/raspberry-pi-5.md#사용자-모드와-syscall)에 있습니다.

공용 [UNIX v1 헤더](../64bit/src64/include/uapi/unix64.h)에 호출 번호와
인자 구조체를 정의합니다. `unix_bridge64.c`는 창 생성, 전원 끄기, 여유 메모리와
태스크 수 조회도 처리합니다. 전원 끄기는 유효 UID가 0인 경우에만 허용합니다.

일반 파일, 터미널, 파이프와 소켓은 같은 FD 표에 들어갑니다. `dup`이나 `fork`로
같은 열린 파일 객체(OFD)를 참조하면 파일 위치와 상태 플래그를 공유합니다.
`CLOEXEC`은 FD별로 설정하며 `execve`가 성공하면 표시된 FD만 닫습니다.
`poll`과 `select`로 여러 FD의 준비 상태를 기다릴 수 있습니다.

x86_64의 `kernel64-test.bin`은 v0 앱과 예전 콘솔을 검사하는 별도 커널입니다.
일반 커널은 v0 호출에 `-ENOSYS`를 반환합니다.

### 나노 편집기

나노는 길이를 받는 UTF-8 디코더로 커서 이동·삭제와 표시 경계를 맞추고,
잘못된 바이트는 원본을 보존하며 U+FFFD로 표시합니다. 파일은 64 KiB까지 읽고,
저장할 전체 크기를 truncate 전에 검사합니다. 저장 중 부분 쓰기는 재시도하고,
쓰기나 close 실패 시 수정 상태를 유지합니다. 기존 파일을 직접 덮어쓰므로 일부만 기록될 수 있습니다.

UNIX 나노는 termios로 입력 모드를 전환하고 pselect로 입력을 기다리며
창 크기 변경 신호를 처리합니다. 종료할 때 원래 터미널 설정을 복원합니다.

## 저장 장치 계층

두 플랫폼 모두 ext2를 `/`에, FAT32를 `/boot`에 연결합니다. 프로그램과
계정 설정은 ext2의 `/bin`과 `/etc`에 둡니다. VFS는 현재 디렉터리부터 상대 경로를
해석하고 마운트 경계와 `..`를 처리합니다. 전체 경로는 끝 NUL 포함 4096바이트,
한 이름은 최대 255바이트이며 각 파일시스템의 제한도 적용합니다.

| 경로 | 구현 | 저장 방식과 제약 |
|---|---|---|
| `/` | `ext2_64.c` | 디렉터리, 하드 링크, 권한·소유자, 이름 변경과 삭제. 심볼릭 링크는 지원하지 않음 |
| `/boot` | `vfs_fat64.c`, `fd64.c` | FAT32 루트의 파일 읽기·쓰기와 VFAT 긴 이름. 하위 디렉터리 탐색 및 삭제·이름 변경 미지원 |
| `/tmp` | `tmpfs64.c` | 메모리의 단일 디렉터리. 최대 64개 파일, 재부팅 시 초기화 |
| `/dev` | `devfs64.c` | `null`, `tty`, `console`, 가상 터미널 `ptmx`와 `pts/N` |

ext2는 첫 `0x83` 파티션을 사용합니다. 블록 크기 4096바이트, inode 크기
128바이트인 revision 1 형식을 사용하므로 빌드 도구가 만든 이미지를 설치합니다.
사용 가능한 ext2가 없으면 FAT32가 `/`가 되지만 기본 부트 볼륨에는
`/bin/init`이 없어 로그인할 수 없습니다.

ext2는 변경 사항을 블록 장치에 직접 쓰고 `fsync`에서 장치 캐시를 비웁니다.
정상 종료하지 않은 볼륨은 읽기 전용으로 마운트합니다. 쓰기나 동기화 오류가
나도 추가 쓰기를 막으며, 호스트에서 마운트를 해제한 상태로 ext2를 검사해야 합니다.
정상 종료 시 공유 매핑을 기록하고 ext2를 정리한 뒤 FAT32 쓰기를 마칩니다.

FAT32의 입출력 경로는 다음과 같습니다.

```
fd64.c 공개 파일 API·mount·동기화
    ├ fd64_fat.c FAT/클러스터 관리
    └ fd64_dir.c VFAT 이름·디렉터리 순회
    ↓
cache64.c Write-back 섹터 캐시 (4 KiB 블록, 4 MiB)
    ↓
block64.c 전송 계층 고르기 + 파티션 시작 위치
    ↓
BLOCK64_OPS를 구현한 플랫폼별 전송 드라이버
```

전송 계층을 추가하고 싶다면 `struct BLOCK64_OPS`만 채우면 됩니다.
그 위 계층은 손대지 않아도 됩니다.

FAT32 공개 API는 태스크 문맥에서만 호출하며, sleepable mutex로 전체
연산을 직렬화합니다. 호출 순서는 `fd64 mutex → cache64 → block64`이고,
캐시 내부 포인터도 이 연산 범위 안에서만 사용합니다.

mount 전에 BPB와 볼륨 geometry를 검증하고, FAT chain은 클러스터 수로 순회를
제한하며 cycle을 검출합니다. 저장 순서는 데이터 → FAT → 디렉터리입니다.
쓰기 실패 시 dirty 캐시를 보존하고 중간 할당을 가능한 범위에서 되돌리며,
복구할 수 없는 동기화 실패 시 볼륨을 읽기 전용으로 전환합니다.

## 네트워크

`socket64.c`는 파일 디스크립터에 소켓을 연결합니다. `AF_UNIX` 스트림은
양방향 파이프를 쓰며 이름이 있는 소켓은 `/tmp`에 만듭니다. IPv4 TCP·UDP는
`socket_inet64.c`에서 lwIP에 연결합니다. `net64.c`가 타이머 틱마다 수신과
시간 제한을 처리합니다. 소켓은 비차단 모드와 `poll` 대기를 지원합니다.

두 플랫폼 모두 IPv4 루프백을 사용합니다. x86_64에서는 `drivers/e1000_64.c`가
지원 장치를 찾으면 DHCP를 시작합니다. Pi 5에는 외부 네트워크 장치 드라이버가
없습니다. 이름 조회는 mlibc가 담당하며 DHCP로 `/etc/resolv.conf`를 갱신하지 않습니다.

## GUI와 다중 콘솔

시트 합성기(`sheet64.c`)는 8bpp 버퍼를 합성합니다. 시트 등록 시 버퍼 용량과
행 stride를 전달하고, window·글꼴 그리기는 `SURFACE64`의 크기와 clip을
검사합니다. 음수 좌표와 폭·높이 계산도 쓰기 전에 검증합니다.

`framebuffer64.c`는 출력 버퍼의 pitch·해상도·용량을 검증한 `FRAMEBUFFER64`를
유지합니다. 시트 변경은 갱신할 영역만 표시합니다. 메인 루프의 `gui64_present()`가
최대 32×8픽셀씩 복사하고 IRQ를 복구한 뒤 출력 형식을 변환합니다. 갱신 범위를 자른 뒤
플랫폼별 cache clean·가시성 barrier를 수행합니다. 시트·surface clip의 끝 좌표는 exclusive, 사각형 채우기는 inclusive입니다.

다중 콘솔을 지원하기 위해 콘솔의 상태를 `struct CONSOLE64`에 저장하고, 콘솔마다 태스크, 256 KiB 스택, 키 FIFO를 둡니다. 콘솔은 한 번에 최대 4개 띄울 수 있습니다.

* 숨긴 콘솔도 계속 실행되고, GUI는 반응합니다.
* 바탕화면 아이콘이 새 콘솔을 띄우고, 작업 표시줄이 숨긴 콘솔을 되살립니다.
* 전체 화면 전환(F12)은 콘솔 0 전용입니다. 화면 크기 버퍼가 있는 콘솔이 0번뿐이기 때문입니다.

키 입력은 포커스가 있는 콘솔의 태스크로 전달하며, 콘솔이 아닌 창이 활성이면
전달하지 않습니다. 플랫폼별 입력 생산 경로는 각 플랫폼 문서에서 설명합니다.

`gui64.c`의 `GUI_CONTEXT64`가 창, 포커스, 드래그, 화면 버퍼와 지연 해제
목록을 관리합니다. 창 생성은 준비 → 태스크 시작 → 공개 순서로 진행하며,
실패하면 획득한 자원을 정리합니다. 렌더러 참조가 남은 버퍼는 resize·close로
무효화하지 않고, 해제 실패는 소유권을 유지한 채 재시도합니다.

창을 닫으면 터미널을 끊고 세션 리더와 전경 프로세스 그룹에 SIGHUP과 SIGCONT를
보냅니다. 1초가 지나거나 다시 닫기를 요청하면 창에 남은 프로세스는 사용자 모드로
복귀하는 지점에서 종료됩니다. `setsid`로 창을 떠난 프로세스는 계속 실행됩니다.
`console64_reap_closed()`가 남은 참조와 태스크를 정리한 뒤에 슬롯을 재사용합니다.

기존 셸(`UNIX64_BUSYBOX=0`)에서는 TTY가 줄 편집을, 콘솔이 한글 조합을 처리합니다. 조합 중인 글자는
화면에만 표시하고 확정된 UTF-8 바이트를 프로그램에 넘깁니다. ash와 nano는
터미널 모드를 바꿔 직접 입력을 처리합니다. 창 크기가 바뀌면 전경 그룹에
SIGWINCH를 보냅니다. v0 회귀 앱의 raw 이벤트 링은 별도로 유지합니다.

## 머꼬 인터프리터

UNIX 셸에서 `머꼬 [파일]`이나 `mowkow [파일]`을 실행하면
`/bin/python`이 `/lib/mowkow/mowkow.py`를 읽습니다. 기본 라이브러리는
스크립트와 같은 디렉터리에서, 사용자가 지정한 상대 경로는 현재 디렉터리에서
찾습니다. `py`와 `파이썬`도 두 플랫폼 모두 ext2의 `/bin`에 설치합니다.

`64bit/py64/머꼬/upstream/`은 동작 비교용입니다. 실행 사본은
`64bit/py64/머꼬/`에 있고 `_compat.py`가 CPython과의 차이를 보완합니다.
`64bit/unix64/python/mowio.py`가 입력, 파일, 인수, 시간을 연결합니다.
한글 조합과 줄 편집은 UNIX 터미널이 담당합니다.

실행마다 독립된 4 MiB GC 힙을 할당하고 머꼬는 `library_kor.scm`을 읽어
기본 환경을 만듭니다. 한 REPL 안에서는 같은 환경을 사용합니다. 종료 시
프로세스와 함께 VM이 사라집니다. 소스는 열린 일반 파일의 크기만큼 읽은 뒤
파일을 닫고 lexer에 넘깁니다. 읽기가 부족하면 EIO를 보고합니다.

## 빌드와 검증

저장소 루트에서 실행합니다. 처음 빌드할 때는 MicroPython과 lwIP를 준비합니다.

```bash
git submodule update --init --recursive
make style64       # 자체 소스 스타일과 금지 API
make test64-host   # Python unittest와 C 호스트 테스트
make check64       # 위 검사와 두 아키텍처의 증분 빌드
```

`check64`에는 양쪽 OS, `unix64-sdk`, `unix64-bin`, v0 앱과 나노 호환 계층·앱
빌드가 포함됩니다. 기본 SDK에는 UAPI, 시스템 콜 래퍼, CRT 진입점과 링커 스크립트가
들어갑니다. [mlibc](../64bit/unix64/mlibc/README.md)와 이를 사용하는 UNIX nano,
[BusyBox](../64bit/unix64/busybox/README.md)도 두 아키텍처에서 함께 빌드합니다.

| 검사 | 확인할 수 있는 범위 |
|---|---|
| `make test64-login`, `make test64-login-ahci` | 일반 이미지에서 로그인, 한글 명령, 창 재사용, 종료 권한 |
| [QEMU 회귀 검사](platforms/x86_64.md#회귀-검사) | IDE·AHCI의 파일 보존, 작업 제어, 앱, 스레드와 소켓 등 목표별 실행 |
| [Pi 5 보드 확인](platforms/raspberry-pi-5.md#검증과-문제-해결) | 실제 SD 부팅, HDMI, USB, 종료와 재부팅 |

QEMU와 실기 실행은 `check64`에 포함되지 않습니다.
[UNIX 전환 검증 기록](unix/b3.md#b-최종-회귀)에서 단계별로 실행한 검사를 확인할 수 있습니다.

## 프로젝트 디렉터리

| 경로 | 역할 |
|---|---|
| `Makefile`, `common/mk/config.mk` | 빌드 진입점과 공통 경로·도구 설정. 기본 목표는 `32bit/` 참조 구현 |
| `64bit/mk/common64.mk` | 공용 커널 소스, v0 앱 자동 탐색과 CRT 목록 |
| `64bit/mk/x86_64.mk`, `64bit/mk/aarch64.mk` | 플랫폼별 도구와 소스, 디스크 이미지·부트 파일 생성 |
| `64bit/mk/lwip.mk`, `64bit/mk/micropython.mk`, `64bit/mk/nano64.mk` | lwIP 빌드, MicroPython 소스 목록, v0 나노 빌드 |
| `64bit/mk/unix64.mk` | 양쪽 SDK, 프로그램, 계정 설정과 ext2 루트 구성. `unix_python.mk`, `unix_nano.mk`, `unix_busybox.mk` 포함 |
| `64bit/src64/boot/`, `64bit/src64/arch/` | x86 BIOS 로더와 플랫폼별 부팅·예외 처리·주소 공간 |
| `64bit/src64/kernel/`, `64bit/src64/drivers/`, `64bit/src64/lib/` | 공용 커널, 장치 드라이버, 한글·UTF-8·그리기 등의 라이브러리 |
| `64bit/src64/netport/`, `64bit/src64/mpport/` | lwIP 설정과 MicroPython 포트의 헤더·수학 함수 |
| `64bit/unix64/` | UNIX CRT, 기본 명령, Python 실행기, mlibc 이식 코드와 BusyBox 설정·패치 |
| `64bit/py64/`, `64bit/nano64/`, `64bit/app64/` | 예제와 머꼬, 나노 이식 코드, v0 회귀용 앱 |
| `64bit/tools/`, `64bit/tests/` | 이미지 생성기·QEMU 실행 도구와 호스트 테스트 |
| `third_party/` | MicroPython·lwIP 서브모듈과 GNU nano 원본 |
| `docs/unix/`, `unix_plan.md` | 단계별 근거와 UNIX 전환 계획 |

## 공통 한계

- 신뢰된 내장 앱을 대상으로 합니다. 정적 ELF64만 지원하며 동적 링크, ASLR, SMP는
  지원하지 않습니다. Pi 5의 사용자 모드 격리는 실기 검증이 남아 있습니다.
- `process64.h`에는 커널 PID 1을 포함해 프로세스 슬롯 32개가 있습니다.
  `user_layout64.h`의 주소 공간은 최대 24개이며 `execve` 준비 중에도 하나가 더 필요합니다.
  한 프로세스의 FD는 표준 입출력을 포함해 32개, 스레드는 첫 스레드를 포함해 16개입니다.
- ext2에는 저널이 없습니다. FAT32는 루트 파일만 지원하고 4 MiB 직접 사상 캐시를 씁니다.
  쓰기 도중 전원이 끊어지면 마지막 변경을 잃거나 파일시스템 복구가 필요할 수 있습니다.
- 머꼬는 MicroPython 위에서 구문 트리를 해석합니다. 긴 스크립트나 계산량이 많은
  프로그램에서는 실행 시간이 길어질 수 있습니다.
