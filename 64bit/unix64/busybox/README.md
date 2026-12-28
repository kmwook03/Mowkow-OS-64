# BusyBox 1.37.0과 ash

[프로젝트 소개](../../../README.md) · [mlibc 빌드](../mlibc/README.md) · [공통 시스템 구조](../../../docs/architecture.md)

`UNIX64_BUSYBOX=1`을 켜면 로그인 셸 `/bin/sh`가 ash로 바뀌고 도구 15개가
설치된다. 한글 이름과 영어 이름 모두 ext2의 `/bin`에 있는 같은 정적 ELF의
하드 링크다. `main.c`가 호출 이름으로 도구를 선택한다.

## 원본 준비

저장소 루트에서 실행한다. 호스트 C 컴파일러, GNU Make, `patch`, Python 3.12
이상이 필요하다. [공식 원본](https://busybox.net/downloads/busybox-1.37.0.tar.bz2)을
mlibc 압축 파일과 같은 `UNIX64_ARCHIVES` 디렉터리에 둔다.

```bash
export UNIX64_ARCHIVES=/tmp/mowkow-archives
mkdir -p "$UNIX64_ARCHIVES"
curl -fL -o "$UNIX64_ARCHIVES/busybox-1.37.0.tar.bz2" \
  https://busybox.net/downloads/busybox-1.37.0.tar.bz2
make unix64-busybox-prepare
```

`64bit/tools/prepare_busybox64.py`가 압축을 풀기 전에 SHA-256을 확인한다.
이미지 빌드에서도 이 준비 단계를 자동으로 실행한다.

`busybox.config`는 `make allnoconfig`에서 출발해 필요한 항목을 선택하고
`KCONFIG_NOTIMESTAMP=1 make oldconfig`로 확정한 전체 설정이다.
도구는 ls, cat, cp, mv, rm, mkdir, ln, grep, sed, head, tail, wc, id, chmod,
chown이며 ash와 sh가 같은 셸을 가리킨다. ash는 작업 제어, UTF-8 줄 편집,
넓은 문자, echo, printf, test, getopts를 켠다. 외부 명령은 exec를 거친다.
SELinux, PAM, utmp, lastlog, Linux reflink는 사용하지 않는다.

준비 단계는 임시 복사본에서 Kconfig와 호스트 코드 생성기를 실행한다.
설정이 바뀌거나 생성한 명령 표가 위 목록과 다르면 실패한다. 결과는
`build64/busybox-upstream`에 둔다. 이 단계만으로는 OS용 ELF를 만들거나
이미지에 명령을 설치하지 않는다. 원본과 생성물은 커밋하지 않는다.

## 정적 링크와 실행

[mlibc 빌드](../mlibc/README.md)를 마친 뒤 대상에 맞는 sysroot를 지정한다.

```bash
export UNIX64_ARCHIVES=/tmp/mowkow-archives
export UNIX64_LIBC_SYSROOT=/tmp/mowkow-mlibc-x86/sysroot
make run64 UNIX64_BUSYBOX=1
```

위 명령은 `img64/mowkow64-busybox.img`를 만든 뒤 IDE로 부팅한다. AHCI에서는
`make run64-ahci UNIX64_BUSYBOX=1`을 사용한다. 아래는 Pi 5용 빌드 예다.

```bash
export UNIX64_A64_LIBC_SYSROOT=/tmp/mowkow-mlibc-a64/sysroot
make aarch64 UNIX64_BUSYBOX=1
```

[Pi 5 설치 절차](../../../docs/platforms/raspberry-pi-5.md#sd-카드-준비와-부팅)에 따라
`build64/aarch64-boot/`와 `build64/aarch64/root-busybox.ext2`를 사용한다.

- `make unix64-busybox`는 x86_64 ELF를 빌드한다. AArch64 sysroot도 설정하면
  양쪽 ELF를 만든다. AArch64만 링크하려면 `make unix64-busybox-aarch64`를 사용한다.
- 이미지 빌드에 `UNIX64_NANO=1`을 함께 주면 파일 이름이
  `mowkow64-nano-busybox.img` 또는 `root-nano-busybox.ext2`가 된다.
  옵션 조합이 다른 이미지의 홈 디렉터리와 계정 정보는 독립적이다.

## 사용 예

로그인 후 다음 명령으로 한글 파일을 만들고 스크립트를 실행한다.

```sh
출력 하나 > 글
출력 둘 >> 글
읽기 글 | 앞줄 -n 2 | 뒷줄 -n 1
검색 하나 글 | 치환 s/하나/한글/
출력 'for i in 하나 둘 ; do 출력 $i ; done | 세기' > ~/시험
셸 ~/시험
```

세 번째 줄은 `둘`, 네 번째 줄은 `한글`을 출력한다. 스크립트의 결과는
`2 2 11`이다. `셸`·`ash`·`명령셸`·`sh`는 같은 셸을 실행한다.
`실행`은 외부 명령 `run`, `교체`는 현재 셸을 대체하는 내장 명령 `exec`다.
`도움말`로 내장 명령을 확인한다. 도구별 사용법은 `복사 --help`처럼 조회한다.

### 파일과 스트림

- `cat` 또는 `읽기`는 파일과 표준 입력(`-`)을 순서대로 출력한다.
- `wc` 또는 `세기`는 옵션이 없을 때 전체 줄·단어·바이트 수를 한 줄에 출력한다.
  `-m`은 문자 수, `-L`은 가장 긴 줄의 표시 폭이다. 한글 음절과 자모는 두 칸이다.
  잘못된 UTF-8은 한 바이트당 대체 문자 하나로 센다.
- `mkdir` 또는 `새폴더`는 `-p`로 상위 폴더도 만들며 `-m`으로 권한을 지정한다.
- `ln` 또는 `연결`은 하드 링크를 만든다. 심볼릭 링크와 기존 파일을 교체하는
  옵션은 파일을 변경하기 전에 거부한다.
- `rm` 또는 `삭제`는 파일을 지운다. `-r`은 하위 폴더도 지우고 `-i`는 확인을 받는다.
- `head` 또는 `앞줄`은 파일이나 표준 입력의 처음 부분을 출력한다.
- `tail` 또는 `뒷줄`은 끝부분을 출력한다.
- 두 명령 모두 `-n`은 줄 수, `-c`는 바이트 수를 받는다.
  예를 들어 `읽기 글 | 앞줄 -n 2 | 뒷줄 -n 1`은 두 번째 줄을 출력한다.
- `목록`(ls), `복사`(cp), `옮기기`(mv), `검색`(grep), `치환`(sed)을 제공한다.
  복사 시 속성 보존과 심볼릭 링크 복사, 마운트 사이 이동, `sed -i`는 지원하지 않는다.
  장치 번호는 UAPI에 없어 0으로 표시한다.
- `사용자정보`(id)는 현재 또는 지정한 사용자의 번호·그룹을 보여 준다.
  `권한변경`(chmod)과 `소유자변경`(chown)은 ext2 권한과 소유자를 바꾸며
  `-R`로 하위 항목에도 적용한다.

## 검증과 패치

```bash
make test64-busybox
make test64-busybox-ahci
make test64-login UNIX64_BUSYBOX=1 UNIX64_NANO=1
make test64-login-ahci UNIX64_BUSYBOX=1 UNIX64_NANO=1
```

처음 두 목표는 BusyBox 옵션을 자동으로 켜고 일반 이미지의 복제본에서 로그인,
한글 명령·경로, 스크립트, 작업 제어, 파이프, 권한과 종료 상태를 확인한다.
`BUSYBOX_LOG64`로 로그 경로를 바꿀 수 있다. 마지막 두 목표는 나노까지 설치한
이미지의 로그인과 창 재사용, 종료 권한을 검사한다.

[패치 순서](series)에 따라 빌드 디렉터리의 사본에만 적용한다.
`0001`은 mlibc 헤더와 스레드별 errno, `0002`는 한글 진단, `0003`은
스트림 처리와 UTF-8, `0004`는 폴더와 하드 링크, `0005`는 권한 및 재귀 순회,
`0006`은 파일 도구, `0007`은 ash와 한글 내장 명령을 다룬다. ash의 프로세스별
CPU 시간과 자원 제한은 지원하지 않는다. BusyBox의 GPLv2 라이선스와 저작권
정보는 원본의 LICENSE와 각 소스에 있다.
