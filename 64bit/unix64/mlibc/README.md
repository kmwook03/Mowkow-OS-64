# Mowkow OS용 정적 mlibc 6.3.1

[프로젝트 소개](../../../README.md) · [공통 시스템 구조](../../../docs/architecture.md) · [BusyBox](../busybox/README.md)

## 기본 빌드

`make run64`, `make x86_64`, `make aarch64-sd`는 대상 아키텍처의 mlibc를 준비해
GNU nano와 BusyBox에 정적으로 링크한다. `make check64`는 두 아키텍처를 모두 빌드한다.
`UNIX64_NANO=0 UNIX64_BUSYBOX=0`을 함께 주면 두 앱과 mlibc를 생략한다.

- GNU Make 4.3 이상, Python 3.12 이상, 호스트 C 컴파일러, `curl`, `patch`와
  대상의 `gcc`, `g++`, `ar`, `strip`이 필요하다. 크로스 도구 접두사는
  `x86_64-elf-` 또는 `aarch64-none-elf-`다.
- Meson 1.3 이상과 Ninja를 PATH에 둔다. 둘 중 하나가 없으면 Linux x86_64와
  AArch64에서 `python3 -m pip`로 [해시를 고정한 도구](host-tools.txt)를
  `out/unix64/` 아래에만 설치한다.
- 첫 빌드에서 mlibc 원본 네 개와 [BusyBox 원본](../busybox/README.md)을 내려받아
  SHA-256 확인 후 `out/unix64/archives/`에 보관한다. 나노는 `third_party/nano`에 있다.
  `out/unix64/{x86_64,aarch64}/sysroot/`는 `make clean64` 후에도 유지된다.
  이식 코드·패치·SDK 소스가 바뀌면 해당 라이브러리를 다시 빌드한다.
- 직접 준비한 sysroot는 `UNIX64_LIBC_SYSROOT` 또는 `UNIX64_A64_LIBC_SYSROOT`로
  지정할 수 있다. 자동 준비로 돌아갈 때는 이전 설정을 해제한다.

```bash
unset UNIX64_ARCHIVES UNIX64_LIBC_SYSROOT UNIX64_A64_LIBC_SYSROOT
make run64
```

## 오프라인 빌드와 원본 준비

`UNIX64_ARCHIVES`에 원본 디렉터리를 지정하면 다운로드하지 않는다.
Meson과 Ninja를 미리 설치하고, BusyBox를 포함할 때는 같은 디렉터리에
`busybox-1.37.0.tar.bz2`도 준비한다. 아래의 수동 `make unix64-mlibc`는
`unix64-sdk`에 의존하므로 두 대상의 GCC가 필요하다.

[고정 버전과 SHA-256 목록](sources.json)의 URL에서 네 원본을 내려받는다.
다음은 `curl`을 사용해 새 디렉터리에 저장하는 예다. 이미 파일이 있다면
`UNIX64_ARCHIVES`를 해당 디렉터리로 설정하고 다운로드는 건너뛴다.

```bash
export UNIX64_ARCHIVES=/tmp/mowkow-archives
mkdir -p "$UNIX64_ARCHIVES"
python3 - <<'PYTHON'
import json
import os
import subprocess
from pathlib import Path

archives = Path(os.environ["UNIX64_ARCHIVES"])
sources = json.loads(Path("64bit/unix64/mlibc/sources.json").read_text())
for name, source in sources.items():
    target = archives / f"{name}.tar.gz"
    subprocess.run(["curl", "-fL", "-o", target, source["url"]], check=True)
PYTHON
```

빌드 도구는 `mlibc.tar.gz`, `freestnd-c-hdrs.tar.gz`, `freestnd-cxx-hdrs.tar.gz`,
`frigg.tar.gz`의 SHA-256을 각각 압축을 풀기 전에 확인한다. 빌드 자체는 오프라인이다.

## 별도 sysroot 수동 빌드

필요한 대상의 명령만 실행한다. `UNIX64_WORK`는 아직 존재하지 않는 경로여야 한다.
다시 빌드할 때는 새 경로를 지정하고 아래 sysroot 변수도 함께 바꾼다.

```bash
make unix64-mlibc UNIX64_MLIBC_ARCH=x86_64 UNIX64_WORK=/tmp/mowkow-mlibc-x86
export UNIX64_LIBC_SYSROOT=/tmp/mowkow-mlibc-x86/sysroot
```

```bash
make unix64-mlibc UNIX64_MLIBC_ARCH=aarch64 UNIX64_WORK=/tmp/mowkow-mlibc-a64
export UNIX64_A64_LIBC_SYSROOT=/tmp/mowkow-mlibc-a64/sysroot
```

각 작업 디렉터리에 `source/`, `build/`, `build.log`, `sources.json`과 `sysroot/`가
생긴다. `sysroot/usr/lib/`에서 `libc.a`, `crt1.o`, `syscall64.o`, `unix64.ld`를
확인할 수 있다. 새 터미널에서는 사용할 대상의 `export` 명령을 다시 실행한다.

## 나노 설치와 검사

```bash
make run64        # x86_64, img64/mowkow64-nano-busybox.img
make aarch64-sd   # Pi 5, img64/pi5-nano-busybox.img
```

두 이미지에 `/bin/nano`와 `/bin/나노`를 설치한다. Pi 5용 이미지는
[Raspberry Pi Imager](../../../docs/platforms/raspberry-pi-5.md#sd-카드-준비와-부팅)로
microSD 카드에 기록하고 검증한다. ELF만 만들려면
`make unix64-nano-x86_64` 또는 `make unix64-nano-aarch64`를 실행한다.

```bash
make test64-unix-libc UNIX_LIBC_LOG64=/tmp/mowkow-libc-ide.log
make test64-unix-libc-ahci UNIX_LIBC_LOG64=/tmp/mowkow-libc-ahci.log
make test64-unix-nano
make test64-unix-nano-ahci
```

libc 검사는 x86_64 일회용 디스크에서 초기화·TLS·fork·exec·wait, pthread,
소켓과 DNS를 검사한다. AArch64 sysroot도 지정하면 해당 프로그램을 추가로
교차 링크한다. 나노 검사는 선택 이미지의 로그인 셸에서 편집과 저장, 재부팅,
동기화 오류 후 복구를 확인한다. 각 로그 경로는 `UNIX_LIBC_LOG64`와
`UNIX_NANO_LOG64`로 지정한다. 두 libc 검사의 기본 로그 경로가 같으므로
위와 같이 분리하면 결과가 덮어써지지 않는다. Pi 5 실기 검사는 별도다.

## 패치 관리

`64bit/tools/unix_mlibc64.py`는 작업 디렉터리의 원본 사본에만 패치를 적용한다.
`0000-puts-newline-result.patch`는 `puts`의 마지막 줄바꿈 쓰기 오류 판정을 고친다.
`0001-bare-metal-fast-types.patch`는 `__mowkow__`에서
bare-metal GCC의 fast integer types와 libc 정의를 맞춘다.
`0002-path-truncate.patch`는 6.3.1에서 abort하던 `truncate()`를 weak
`sys_truncate` hook으로 연결한다. `0003-nanosleep-remaining.patch`는 EINTR 때
`nanosleep()`이 남은 시간을 돌려주게 한다. `0004-pty.patch`는 `TIOCNOTTY`를 더하고
`forkpty()`의 자식이 master를 닫게 하여 끊김이 전달되게 한다. `0005-threads.patch`는
join·detach 뒤의 스택·TCB 회수, 스레드 생성 실패의 EAGAIN, 마지막 스레드의 `exit(0)`,
시간 제한 mutex·semaphore, 유실되던 동시 `sem_post`, 남의 mutex를 풀던 unlock, 프로세스
전체의 atfork 목록, 자기 스레드로 가는 `raise()`, 메모리 부족 때의 NULL을 다룬다. `0006-cancellation.patch`는
futex 대기를 취소 지점으로 만들고 stdio가 잠금을 쥔 채 취소되지 않게 한다. `0007-shared-memory.patch`는 shm 객체를
tmpfs에 둔다. `0008-users.patch`는 NGROUPS_MAX를 커널의 16으로 맞춘다.
`0009-stream-list.patch`는 여러 스레드의 fopen·fclose·`fflush(NULL)`이 공유하는 stream 목록을
잠그고 `fputc()`가 쓴 문자를 돌려주게 한다. `0010-accounts.patch`는 사용자·그룹
조회의 작은 버퍼(ERANGE), 없는 이름, 잘못되거나 긴 줄, 메모리 누수와 `initgroups()`를 고친다.
`0011-sockets.patch`는 DNS 응답 해석을 다시 써서 길이·압축 이름·질문을 검사하고 시간 제한과
재전송을 둔다. 옵션 오류의 errno, 여러 서비스일 때의 `getaddrinfo()` 목록, 역방향 질의,
`/etc/hosts`·`/etc/services`의 별칭, `getnameinfo()`의 서비스와 `inet_pton()`의 판정도 고친다.
`0012-directories.patch`는 디렉터리 스트림의 오류를 errno로 전하고, closedir·scandir의
자원 누수를 고친다. readdir는 한 번에 한 항목을 읽고 EOF에서 errno를 보존한다.
`0013-korean-diagnostics.patch`는 strerror·strsignal·gai_strerror의 진단과 알 수 없는 값의 안내를 한글로 제공한다.
이 패치와 `sysdeps.cpp`는 위에 고정한 mlibc 6.3.1 인터페이스를 기준으로 한다.

## 지원 API와 제약

### 실행과 파일

`crt1.o`가 UNIX v1 ELF에 ABI 노트를 넣고 `__mlibc_entry`에 초기 스택과
`main`을 전달한다. 이 포트는 정적 초기화와 종료, TLS와 스레드별 errno,
fork·exec·wait, PID, private futex를 지원한다. `sysdeps.cpp`는 Mowkow 시스템 콜의
음수 오류를 양수 errno로 바꾸고 성공한 결과를 출력 인자로 전달한다.

- ext2 `/`, FAT32 `/boot`, tmpfs `/tmp`, devfs `/dev`를 통해 경로를 해석한다.
  ext2에서는 mkdir·rmdir·unlink·rename·link·remove를 지원한다.
  `unlinkat`의 dirfd는 AT_FDCWD만 허용한다.
- open의 O_CREAT·O_EXCL·O_TRUNC·O_APPEND, read·write·pread·pwrite,
  ftruncate·truncate·fsync·fdatasync·sync·stat·fstat를 제공한다.
- 표준 입출력, 일반 파일, pipe·pipe2와 소켓은 같은 FD 표를 쓴다.
  fork와 dup·dup2는 열린 파일의 위치를 공유한다. fcntl은 F_DUPFD,
  F_DUPFD_CLOEXEC, F_GETFD, F_SETFD, F_GETFL, F_SETFL을 지원한다.
- chdir·getcwd를 제공한다. fchdir는 디렉터리에 ENOTSUP, 그 밖의 경우
  ENOTDIR 또는 EBADF를 반환한다.

디렉터리는 O_RDONLY | O_DIRECTORY로 연다. opendir·fdopendir·dirfd·readdir·readdir_r·
closedir·rewinddir·seekdir·telldir·scandir를 제공한다. 읽는 중 변경된 항목의 순서는
보장하지 않는다. FAT는 루트만 읽는다.

### 시그널과 시계

sigaction·signal·sigprocmask·sigpending·sigsuspend·kill·raise와 setpgid·getpgid·
setsid·getsid, waitpid의 WUNTRACED·WCONTINUED를 제공한다. SA_SIGINFO와
SA_ONSTACK은 ENOTSUP이며 `longjmp`로 handler를 벗어날 수 있다.
poll·select·pselect(최대 32개, 10 ms 단위로 올림)와 sleep·nanosleep·usleep을
제공한다. CLOCK_REALTIME은 부팅 때 읽은 RTC(UTC) 기준이며 설정할 수 없고, Pi 5에서는
1970년부터 센다. alarm·setitimer·getitimer는 ITIMER_REAL만 있다. 정지·재개는 남은 시간을 바꾸지 않는다. POLLPRI는 생기지 않는다.

### 스레드와 메모리

pthread 취소는 deferred만 있고 asynchronous는 ENOTSUP이다. 취소 지점은 read·write·pread·
pwrite·open·close·fsync·waitpid·poll·select·sleep·sigsuspend·pause·tcdrain,
cond·semaphore 대기, join과 testcancel이다. stdio 함수는 취소 지점이 아니다. adapter는
SIGCANCEL을 내부 signal 32로 받으며, `mowkow_cancel_syscall64`의 구간 안에서 온 것만
그 자리에서 스레드를 끝낸다. pthread의 create·join·detach·exit·once·key·mutex·cond·rwlock과 이름 없는 semaphore를
제공한다. 프로세스당 스레드는 16개, 기본 스택은 256 KiB와 guard 1페이지이며 즉시 할당한다.
detach된 스레드의 메모리는 다음 `pthread_create()`가 회수한다. robust·PI·pshared 동기화
객체는 init이 ENOTSUP(semaphore는 ENOSYS)이다. 여러 스레드인 프로세스에서 fork한 자식은
다른 스레드가 쥔 libc 잠금을 물려받을 수 있어 exec 전까지 async-signal-safe 함수만
써야 한다.

malloc은 익명 mmap을 쓰며 프로세스의 매핑 합계 64 MiB를 넘으면 NULL과 ENOMEM이다.
mmap은 익명과 일반 파일의
PRIVATE·SHARED를 지원한다. 파일 끝을 넘는 페이지는 ENXIO, PRIVATE는 즉시 복사이고, SHARED는
read·write와 일치하며 msync·fsync와 마지막 unmap·exec·종료 때 파일에 기록된다. 매핑된 뒤 커진
부분은 기존 매핑이 모두 풀려야 매핑할 수 있다(ENOMEM). shm_open의 객체는 `/tmp/shm.이름`이다.

### 터미널과 권한

로그인할 때 표준 입출력은 창의 제어 터미널에 연결된다. posix_openpt·grantpt·unlockpt·ptsname·openpty·
forkpty·login_tty로 가상 터미널을 만든다. 터미널을 열어도 세션의 제어 터미널이
되지는 않으며 TIOCSCTTY가 필요하다(TIOCNOTTY는 세션 리더만). tcgetattr·tcsetattr·tcflush·tcflow·tcdrain,
tcgetpgrp·tcsetpgrp·tcgetsid, TIOCGWINSZ·TIOCSWINSZ, ttyname(창은 `/dev/tty`, 가상 터미널은 `/dev/pts/N`)을
제공한다. tcsendbreak은 upstream에서 abort한다. `dup()`·`dup2()`로 복제·리다이렉션할 수 있다. F_SETFL은 O_APPEND·O_NONBLOCK만
바꾼다.

getuid·setuid·seteuid·setreuid·setresuid와 GID 대응, getgroups·setgroups는 프로세스의 모든
스레드에 함께 적용된다. kill은 실제·유효 UID를 대상의 실제·저장 UID와 비교한다.
open·mkdir의 mode, umask, chmod·fchmod·fchmodat, chown·lchown·fchown·fchownat, access·faccessat을
제공한다(dirfd는 AT_FDCWD만). FAT 파일은 root 소유로 모드는 기본 0755이고 읽기 전용 속성이 있으면
쓰기 비트를 뺀다. 소유자와 모드 변경은 ENOTSUP이다. 읽기는 접근 시각을 바꾸지 않는다. UID나 GID가 바뀔 set-ID 프로그램의 실행은 ENOTSUP이다.

### 소켓과 이름 조회

소켓은 AF_UNIX stream과 AF_INET의 TCP·UDP다. socket·socketpair·bind·listen·accept·accept4·
connect·shutdown·send·sendto·sendmsg·recv·recvfrom·recvmsg·getsockname·getpeername·getsockopt·
setsockopt를 제공한다. accept·connect와 송수신은 취소 지점이다. MSG_PEEK·DONTWAIT·WAITALL·
NOSIGNAL만 뜻이 있고(MORE는 무시) MSG_OOB와 control message(SCM_RIGHTS 등)는 EOPNOTSUPP다.
SO_LINGER, IPv6, raw socket, 파일 없는(abstract) AF_UNIX 이름은 없다. iovec이 여럿이면 한 번에
65507바이트까지 옮기며 그만큼 스택을 쓴다. getaddrinfo·getnameinfo·gethostbyname은 숫자, `/etc/hosts`, `/etc/services`,
`/etc/resolv.conf`의 첫 서버(UDP, 2초씩 세 번, IPv4만) 순으로 찾는다. 512바이트를 넘어
잘린 응답은 온전한 record만 쓰고 TCP로 다시 묻지 않는다. gethostbyaddr·getservent·getprotobyname 등은
upstream에서 abort한다. 기본 `/etc/resolv.conf`의 서버는 QEMU 사용자 네트워크의
`10.0.2.3`이며 DHCP가 고치지 않는다. Pi 5의 IPv4 통신은 루프백으로 제한된다.
