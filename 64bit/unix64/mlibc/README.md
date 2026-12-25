# Mowkow mlibc adapter

고정 mlibc 6.3.1의 Mowkow 정적 링크 adapter다. Linux sysdeps와 legacy CRT를
사용하지 않는다. 소스 archive와 SHA256은
[`sources.json`](sources.json)을 따른다. 각 항목의 URL에서 내려받아
`UNIX64_ARCHIVES`에 항목 이름과 `.tar.gz`를 붙여 저장한다.
파일 이름은 `mlibc.tar.gz`, `freestnd-c-hdrs.tar.gz`, `freestnd-cxx-hdrs.tar.gz`,
`frigg.tar.gz`이다. 빌드 도구가 압축을 풀기 전에 해시를 검사한다.
`0000` 패치는 `puts`가 마지막 줄바꿈 쓰기 결과를 잘못 판정하는 문제를 고친다.

Meson, Ninja, Python 3.12+, `x86_64-elf-{gcc,g++,ar,strip}` 및
`aarch64-none-elf-{gcc,g++,ar,strip}`가 PATH에 있어야 한다. 외부 도구·원본은
저장소에 포함하지 않는다. 빌드는 오프라인이며 기존 work 디렉터리를 덮어쓰지 않는다.

```sh
PYTHONDONTWRITEBYTECODE=1 make unix64-mlibc \
  UNIX64_ARCHIVES=/tmp/mowkow-a1-archives \
  UNIX64_WORK=/tmp/mowkow-mlibc-x86 UNIX64_MLIBC_ARCH=x86_64
PYTHONDONTWRITEBYTECODE=1 make unix64-mlibc \
  UNIX64_ARCHIVES=/tmp/mowkow-a1-archives \
  UNIX64_WORK=/tmp/mowkow-mlibc-a64 UNIX64_MLIBC_ARCH=aarch64
PYTHONDONTWRITEBYTECODE=1 make test64-unix-libc \
  UNIX64_LIBC_SYSROOT=/tmp/mowkow-mlibc-x86/sysroot \
  UNIX64_A64_LIBC_SYSROOT=/tmp/mowkow-mlibc-a64/sysroot \
  UNIX_LIBC_LOG64=/tmp/mowkow-libc-ide.log
PYTHONDONTWRITEBYTECODE=1 make test64-unix-libc-ahci \
  UNIX64_LIBC_SYSROOT=/tmp/mowkow-mlibc-x86/sysroot \
  UNIX64_A64_LIBC_SYSROOT=/tmp/mowkow-mlibc-a64/sysroot \
  UNIX_LIBC_LOG64=/tmp/mowkow-libc-ahci.log
```

`build.log`에는 도구 버전과 실제 command/output을 남긴다. source와 build,
완성 sysroot는 지정한 work 아래에만 생성한다. `make check64`는 seed를 빌드하고,
이 선택적 외부 libc 빌드를 자동 실행하지 않는다. libc probe도 disposable image에만
설치한다. AArch64 probe는 cross-link만 검사하며 Pi 5 실행 결과를 뜻하지 않는다.

패치는 disposable upstream copy에만 적용한다. P0의 puts 패치는 newline
오류 판정을 고친다. `0001-bare-metal-fast-types.patch`는 `__mowkow__`에서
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
버전·패치를 임의로
갱신하거나 최신 mlibc sysdeps 인터페이스를 이 6.3.1 포트에 섞지 않는다.

지원 범위는 단일 실행 흐름의 startup/exit, TLS/errno, allocation, console stdio,
ext2 `/`, FAT `/boot`, tmpfs `/tmp`, 장치 `/dev`(null·tty·console·ptmx·pts/N) 경로(`/`, `.`, `..` 해석) file 읽기·쓰기(O_CREAT·O_EXCL·O_TRUNC·O_APPEND),
ext2의 mkdir·rmdir·unlink·rename·link·remove(`unlinkat`은 AT_FDCWD만), fork/exec(VFS 경로, 디렉터리는 EACCES)/wait, 공유 OFD offset, pipe·pipe2, stdio·FAT FD의
fcntl(F_DUPFD·F_DUPFD_CLOEXEC·F_GETFD·F_SETFD·F_GETFL·F_SETFL)·dup·dup2, chdir·getcwd·fchdir(디렉터리는 ENOTSUP, 그 외 ENOTDIR/EBADF), FAT 파일 pread·pwrite·ftruncate·truncate·fsync·fdatasync·stat·fstat와 sync, PID, private futex와
monotonic clock이다. syscall 실패는 positive errno와 성공 out parameter라는
mlibc 계약으로 변환한다.
디렉터리는 O_RDONLY | O_DIRECTORY로 연다. opendir·fdopendir·dirfd·readdir·readdir_r·
closedir·rewinddir·seekdir·telldir·scandir를 제공한다. 읽는 중 변경된 항목의 순서는
보장하지 않는다. FAT는 루트만 읽는다.
sigaction·signal·sigprocmask·sigpending·sigsuspend·kill·raise와 setpgid·getpgid·
setsid·getsid, waitpid의 WUNTRACED·WCONTINUED를 제공한다. SA_SIGINFO와
SA_ONSTACK은 ENOTSUP이며 `longjmp`로 handler를 벗어날 수 있다.
poll·select·pselect(최대 32개, 10 ms 단위로 올림)와 sleep·nanosleep·usleep을
제공한다. CLOCK_REALTIME은 부팅 때 읽은 RTC(UTC) 기준이며 설정할 수 없고, Pi 5에서는
1970년부터 센다. alarm·setitimer·getitimer는 ITIMER_REAL만 있다. 정지·재개는 남은 시간을 바꾸지 않는다. POLLPRI는 생기지 않는다.
pthread 취소는 deferred만 있고 asynchronous는 ENOTSUP이다. 취소 지점은 read·write·pread·
pwrite·open·close·fsync·waitpid·poll·select·sleep·sigsuspend·pause·tcdrain,
cond·semaphore 대기, join과 testcancel이다. stdio 함수는 취소 지점이 아니다. adapter는
SIGCANCEL을 내부 signal 32로 받으며, `mowkow_cancel_syscall64`의 구간 안에서 온 것만
그 자리에서 스레드를 끝낸다. pthread의 create·join·detach·exit·once·key·mutex·cond·rwlock과 이름 없는 semaphore를
제공한다. 프로세스당 스레드는 16개, 기본 스택은 256 KiB와 guard 1페이지이며 즉시 할당한다.
detach된 스레드의 메모리는 다음 `pthread_create()`가 회수한다. robust·PI·pshared 동기화
객체는 init이 ENOTSUP(semaphore는 ENOSYS)이다. 여러 스레드인 프로세스에서 fork한 자식은
다른 스레드가 쥔 libc 잠금을 물려받을 수 있어 exec 전까지 async-signal-safe 함수만
써야 한다. mmap은 익명과 일반 파일의
PRIVATE·SHARED를 지원한다. 파일 끝을 넘는 페이지는 ENXIO, PRIVATE는 즉시 복사이고, SHARED는
read·write와 일치하며 msync·fsync와 마지막 unmap·exec·종료 때 파일에 기록된다. 매핑된 뒤 커진
부분은 기존 매핑이 모두 풀려야 매핑할 수 있다(ENOMEM). shm_open의 객체는 `/tmp/shm.이름`이다. 내부 signal 32의
등록·전달·커널 snapshot 복귀는 raw UAPI로 검증하며 libc cancellation과 구분한다.
stdio는 창마다 하나인 터미널의 OFD다. posix_openpt·grantpt·unlockpt·ptsname·openpty·
forkpty·login_tty로 가상 터미널을 만든다. 터미널을 열어도 세션의 제어 터미널이
되지는 않으며 TIOCSCTTY가 필요하다(TIOCNOTTY는 세션 리더만). tcgetattr·tcsetattr·tcflush·tcflow·tcdrain,
tcgetpgrp·tcsetpgrp·tcgetsid, TIOCGWINSZ·TIOCSWINSZ, ttyname(창은 `/dev/tty`, 가상 터미널은 `/dev/pts/N`)을
제공한다. tcsendbreak은 upstream에서 abort한다. `dup()`·`dup2()`로 복제·리다이렉션할 수 있다. F_SETFL은 O_APPEND·O_NONBLOCK만
바꾼다.
getuid·setuid·seteuid·setreuid·setresuid와 GID 대응, getgroups·setgroups는 프로세스의 모든
스레드에 함께 적용된다. kill은 실제·유효 UID를 대상의 실제·저장 UID와 비교한다.
open·mkdir의 mode, umask, chmod·fchmod·fchmodat, chown·lchown·fchown·fchownat, access·faccessat을
제공한다(dirfd는 AT_FDCWD만). FAT 파일은 모두 root의 0755이고 바꿀 수 없으며(ENOTSUP), 읽기는
접근 시각을 바꾸지 않는다. UID나 GID가 바뀔 set-ID 프로그램의 실행은 ENOTSUP이다.
malloc은 익명 mmap을 쓰며 프로세스의 매핑 합계 64 MiB를 넘으면 NULL과 ENOMEM이다.
소켓은 AF_UNIX stream과 AF_INET의 TCP·UDP다. socket·socketpair·bind·listen·accept·accept4·
connect·shutdown·send·sendto·sendmsg·recv·recvfrom·recvmsg·getsockname·getpeername·getsockopt·
setsockopt를 제공한다. accept·connect와 송수신은 취소 지점이다. MSG_PEEK·DONTWAIT·WAITALL·
NOSIGNAL만 뜻이 있고(MORE는 무시) MSG_OOB와 control message(SCM_RIGHTS 등)는 EOPNOTSUPP다.
SO_LINGER, IPv6, raw socket, 파일 없는(abstract) AF_UNIX 이름은 없다. iovec이 여럿이면 한 번에
65507바이트까지 옮기며 그만큼 스택을 쓴다. getaddrinfo·getnameinfo·gethostbyname은 숫자, `/etc/hosts`, `/etc/services`,
`/etc/resolv.conf`의 첫 서버(UDP, 2초씩 세 번, IPv4만) 순으로 찾는다. 512바이트를 넘어
잘린 응답은 온전한 record만 쓰고 TCP로 다시 묻지 않는다. gethostbyaddr·getservent·getprotobyname 등은
upstream에서 abort한다. `/etc/resolv.conf`는 고정 파일이며 DHCP가 고치지 않는다.
