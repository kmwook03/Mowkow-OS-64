# BusyBox 1.37.0

[공식 원본](https://busybox.net/downloads/busybox-1.37.0.tar.bz2)을
`UNIX64_ARCHIVES`에 `busybox-1.37.0.tar.bz2`라는 이름으로 둔다.
`prepare_busybox64.py`가 압축을 풀기 전에 SHA-256을 확인한다.
호스트 C 컴파일러, GNU make, Python 3.12 이상이 필요하다.

```sh
make unix64-busybox-prepare UNIX64_ARCHIVES=/tmp/mowkow-archives
```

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

[mlibc 빌드](../mlibc/README.md)를 마친 뒤 저장소 루트에서 실행한다.
`UNIX64_A64_LIBC_SYSROOT`를 생략하면 x86_64만 빌드한다.

```sh
export UNIX64_ARCHIVES=/tmp/mowkow-archives
export UNIX64_LIBC_SYSROOT=/tmp/mowkow-mlibc-x86/sysroot
export UNIX64_A64_LIBC_SYSROOT=/tmp/mowkow-mlibc-a64/sysroot
make unix64-busybox
make test64-busybox
make test64-busybox-ahci
make run64 UNIX64_BUSYBOX=1
```

`UNIX64_BUSYBOX=1`은 별도 이미지 `img64/mowkow64-busybox.img`를 만든다.
`UNIX64_NANO=1`도 지정하면 이름은 `mowkow64-nano-busybox.img`가 된다.
기본 이미지와 저장 내용은 공유하지 않는다. 로그인과 함께 ash가 열린다.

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

현재 이식한 명령만 대상 ELF에 링크한다. `main.c`가 호출 이름으로 명령을 고르며
각 이름은 ext2의 `/bin`에 둔 하드 링크다. `0001`은 mlibc 헤더와 스레드별 errno에
맞추고 큰 개수와 복사 오류를 검사한다. `0002`는 사용자 진단을 한글로 바꾼다.
`0003`은 기존 셸에서 쓰는 파일 인수 처리와 기본 합계 형식을 유지하고
공용 UTF-8 디코더를 연결한다. `0004`는 폴더·링크 명령의 옵션과 오류 처리를
조정한다. 패치 적용 순서는 `series`에 기록한다.
BusyBox의 GPLv2 라이선스와 저작권 정보는 원본의 LICENSE와 각 소스에 있다.

`0005`는 계정 조회와 재귀 순회의 오류를 처리한다. `id`(사용자정보)는
현재 또는 지정한 사용자의 번호·그룹을 보여 준다. `chmod`(권한변경)와
`chown`(소유자변경)은 실제 ext2 권한을 변경하며 `-R`로 하위 항목에도 적용한다.

`0006`은 목록(ls), 복사(cp), 옮기기(mv), 검색(grep), 치환(sed)을 연결한다.
속성 보존과 심볼릭 링크 복사, 마운트 사이 이동, sed -i는 지원하지 않는다.
원본 또는 대상 파일을 지우기 전에 거부한다. 장치 번호는 UAPI에 없어 0으로 표시한다.

`0007`은 /bin/sh와 ash(셸)에 같은 셸을 설치한다. 기본 프롬프트는 HOME과 그
하위만 줄인다. 한글 내장 명령은 ash의 명령 조회 단계에서 처리한다. 스크립트는
`셸 파일`로 실행한다. `실행`은 run, `교체`는 exec에 대응한다. 프로세스별 CPU 시간과 자원 제한은 지원하지 않는다.
