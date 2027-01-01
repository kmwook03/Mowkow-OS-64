# Mowkow OS 64

Mowkow OS는 한글로 명령어를 입력하고 프로그램을 작성할 수 있는 교육용 운영체제입니다.

『OS 구조와 원리』의 커널에 한글 입력기와 부산대학교 우균 교수님이 개발한
머꼬 인터프리터를 결합한 [Mowkow OS](https://github.com/yonghun8343/Mowkow-OS)를
바탕으로 만들었습니다.

## 목차

1. [실행 화면](#실행-화면)
2. [처음 실행하기](#처음-실행하기)
3. [명령어](#명령어)
4. [BusyBox ash와 나노](#busybox-ash와-나노)

**관련 문서**

- [x86_64 빌드와 실행](docs/platforms/x86_64.md)
- [AArch64 QEMU virt 실행과 파일 보존](docs/platforms/aarch64-qemu.md)
- [Pi 5 빌드와 SD 카드 준비](docs/platforms/raspberry-pi-5.md)
- [공통 시스템 구조](docs/architecture.md)

## 실행 화면

### 창 모드와 전체 화면

![F12로 창 모드에 들어가 새창을 실행한 모습](screenshots/gui_test.png)

![기본 셸에서 한글 명령, 파이프, 파이썬과 머꼬 실행](screenshots/cli_test.png)

### 파이썬과 머꼬 대화형 실행

![두 인터프리터에서 변수 정의와 계산, 한글 출력](screenshots/py_mk_repl_test.png)

### 나노에서 작성하고 셸에서 실행하기

| 언어 | 편집 | 실행 결과 |
|---|---|---|
| 파이썬 | ![계산.py 편집](screenshots/nano_py_test.png) | ![파이썬 계산.py 실행](screenshots/py_script_test.png) |
| 머꼬 | ![계산.mk 편집](screenshots/nano_mk_test.png) | ![머꼬 계산.mk 실행](screenshots/mk_script_test.png) |

## 처음 실행하기

[x86_64 준비물](docs/platforms/x86_64.md#준비물)에 따라 크로스 툴체인과 QEMU를 설치한 뒤
저장소 루트에서 실행합니다. 처음에는 MicroPython과 lwIP 서브모듈을 모두 받습니다.

```bash
git submodule update --init --recursive
make run64
```

기본 이미지에는 **GNU nano와 BusyBox ash**가 들어 있습니다. 첫 빌드에서 필요한 원본을
내려받아 SHA-256을 확인하고 대상 아키텍처의 mlibc와 두 앱을 빌드합니다.
이후에는 `out/unix64/`에 저장한 원본과 mlibc를 재사용합니다.
[오프라인 빌드와 준비물](64bit/unix64/mlibc/README.md)을 참고하세요.

새 이미지에서는 비밀번호가 설정된 계정이 없어 바로 root 셸이 열립니다.
`~ $`가 보이면 아래 명령을 한 줄씩 입력해 보세요. 기본 입력은 한글이며
**Shift+Space**로 한영을 전환합니다. `~`는 현재 사용자의 홈 디렉터리입니다.

```sh
위치
사용자정보
도움말
출력 한글 > ~/글
읽기 ~/글 | 세기
파이썬 -c 'print(21*2)'
머꼬 /boot/hello.mk
```

root의 홈은 `/home`입니다. `세기`는 줄·단어·바이트 수를 차례로 세어
`1 1 7`을 출력합니다. 마지막 두 명령의 결과는 `42`와 `(안녕, 머꼬?)`입니다.

**QEMU에서는 편집한 내용을 저장한 뒤 root 셸에서 `시스템종료` 또는 `shutdown`을 입력하세요.**
QEMU를 강제로 닫거나 전원을 끊으면 다음 부팅에서 ext2가 읽기 전용으로 열릴 수 있습니다.
디스크 이미지 재생성이나 `make clean64` 전에 보관할 이미지를 `build64/`와 `img64/` 밖에 백업하세요.

### 지원 대상

| 대상 | 빌드 | 산출물과 실행 방법 |
|---|---|---|
| [x86_64 / QEMU](docs/platforms/x86_64.md#빌드와-실행) | `make x86_64` | `img64/mowkow64-nano-busybox.img`를 `make run64`(IDE) 또는 `make run64-ahci`(q35)로 실행 |
| [AArch64 / QEMU virt](docs/platforms/aarch64-qemu.md#실행) | `make aarch64-qemu` | `make run-a64-qemu`로 그래픽 창 실행. `out/aarch64-qemu/`의 작업 디스크 재사용 |
| [Raspberry Pi 5 / AArch64](docs/platforms/raspberry-pi-5.md#sd-카드-준비와-부팅) | `make aarch64-sd` | Raspberry Pi Imager의 **Use custom**에서 `img64/pi5-nano-busybox.img`를 선택해 microSD 카드에 기록하고 검증 |
| 32비트 참조 구현 | `make` | `img/haribote.img` FAT12 플로피를 `make run`으로 실행 |

64비트 대상은 ext2를 루트(`/`)로 사용합니다. 프로그램은 `/bin`, 계정 설정은
`/etc`, 예제 파일은 FAT32 볼륨인 `/boot`에 있습니다. `/tmp`는 재부팅하면 비워집니다.

Pi 5용 전체 이미지 빌드에는 `sfdisk`, dosfstools와 mtools가 필요합니다.
**Imager로 기록하면 선택한 카드의 데이터가 모두 지워집니다.** 필요한 파일은 먼저 백업하세요.
[Pi 5 실기 기록](docs/platforms/raspberry-pi-5.md#q7-실기-기록)에 부팅과 로그인 결과가 있습니다.

AArch64를 QEMU에서 실행하려면 `make run-a64-qemu`를 사용하세요. QEMU 창에서
`Shift+Space`로 한영을 전환하고, `새창`으로 터미널을 열어 마우스로 전환할 수 있습니다.
기본 작업 디스크는 `out/aarch64-qemu/work-nano-busybox.img`입니다.
정상 종료한 뒤 같은 명령으로 다시 부팅하면 홈에 저장한 파일을 읽을 수 있습니다.
그래픽 창 없이 [전체 회귀 검사](docs/platforms/aarch64-qemu.md#자동-검사)를 하려면
`make test-a64-qemu`를 실행하세요. mtools, e2fsprogs와 GNU coreutils가 필요합니다.
검사는 복사본에서 한글 입력과 저장, 두 창의 프로세스 격리, 종료와 재부팅을 확인합니다.

## 명령어

### 계정과 로그인

창을 열면 `/bin/init`이 `/bin/login`을 시작하고 로그인한 사용자의 `/bin/sh`가 열립니다.
계정을 사용할 때는 **먼저 `비밀번호 root`로 root 비밀번호를 설정**하세요.
한 계정이라도 비밀번호가 생기면 다음 로그인부터 사용자 이름과 비밀번호를 묻습니다.
root에서 `비밀번호 user`로 일반 계정의 비밀번호도 설정한 뒤 `종료`하고
`user`로 로그인하면 홈은 `/home/user`입니다. `로그인`, `사용자전환`, `비밀번호`
명령은 root만 실행할 수 있습니다.

### 기본 명령어

| 한글 | 영어 | 기능 |
|---|---|---|
| 도움말, 이동, 위치, 출력 | help, cd, pwd, echo | 셸 도움말, 디렉터리 이동, 현재 경로와 문자열 출력 |
| 목록, 읽기, 세기, 삭제 | ls, cat, wc, rm | 파일 목록과 내용 보기, 줄·단어·바이트 수 세기, 파일 삭제 |
| 새폴더, 폴더삭제, 대기 | mkdir, rmdir, sleep | 디렉터리 생성·삭제, 지정한 시간 동안 대기 |
| 작업, 앞으로, 뒤로 | jobs, fg, bg | 작업 목록과 전경·배경 전환 |
| 로그인, 사용자전환, 비밀번호, 사용자정보 | login, su, passwd, id | 계정 관리와 사용자·그룹 확인 |
| 파이썬, 머꼬 | python 또는 py, mowkow | 대화형 실행 또는 파일 실행 |
| 실행 | run | 명령 이름은 `/bin`에서 찾고 경로는 그대로 실행 |
| 메모리, 태스크, 지우기 | mem, tasks, clear | 여유 메모리, 태스크 수, 화면 지우기 |
| 새창, 종료, 시스템종료 | new, exit, shutdown | 새 세션 열기, 셸 종료, 전원 끄기 |

기본 셸은 인용, 파이프(`|`), 리다이렉션(`<`, `>`, `>>`, `2>&1`), 조건 실행(`&&`, `||`),
백그라운드 실행(`&`)과 `sh -c '명령'`을 지원합니다. Ctrl+C로 전경 작업을 중단하고
Ctrl+Z로 일시 정지합니다. `뒤로`로 재개한 작업을 `앞으로`로 다시 가져올 수 있습니다.

`파이썬`과 `머꼬`를 인수 없이 실행하면 각각 `>>>`와 `>>`에서 입력을 받습니다.
같은 대화 세션에서는 변수와 정의를 유지합니다. Ctrl+D로 끝내고 다시 시작하거나
다른 창에서 실행하면 독립된 환경을 사용합니다. 예제 목록은 `목록 /boot`로 확인합니다.

### 창과 종료

F12로 기본 콘솔의 전체 화면과 창 모드를 전환합니다. 창 모드에서 `새창`이나
바탕화면 아이콘으로 콘솔을 총 네 개까지 열 수 있습니다. 숨긴 창도 계속 실행되며
작업 표시줄에서 다시 열 수 있습니다.

기본 창의 로그인 셸에서 `종료`를 입력하면 로그인을 다시 시작합니다. 추가 창에서는
그 창을 닫습니다. root가 `사용자전환 user`로 연 셸에서 나오면 이전 셸로 돌아옵니다.
일반 사용자는 로그아웃한 뒤 계정을 바꿀 수 있습니다. `시스템종료`는 root만 실행할 수
있으며 저장장치 동기화에 실패하면 전원 끄기를 취소합니다.

### BusyBox ash와 나노

기본 로그인 셸은 [BusyBox ash](64bit/unix64/busybox/README.md)입니다.
`복사`, `검색` 등 도구를 사용할 수 있고 `셸 파일`로 셸 스크립트를 실행합니다.

`나노 계산.py` 또는 `nano 계산.py`로 파일을 열고 Ctrl+S로 저장한 뒤 Ctrl+X로 나옵니다.
저장 크기 상한은 줄바꿈을 포함해 64 KiB입니다. 덮어쓰기 도중 오류가 나면 일부만
기록될 수 있으므로 닫기 전에 다른 파일로 저장하세요.

`UNIX64_BUSYBOX=0`은 기존 내장 셸과 도구를 사용하고 `UNIX64_NANO=0`은 나노를 뺍니다.
두 앱을 모두 빼려면 `make run64 UNIX64_NANO=0 UNIX64_BUSYBOX=0`을 실행하세요.
같은 옵션을 `x86_64`, `run64-ahci`, `aarch64-sd`에도 적용할 수 있습니다.
옵션 조합마다 디스크가 달라 기존 계정과 파일은 공유되지 않습니다.
