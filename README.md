# Mowkow OS 64

x86_64와 Raspberry Pi 5에서 실행하는 교육용 한글 운영체제입니다.
두벌식 한글 입력, FAT32/VFAT, 다중 콘솔 GUI, ELF64 앱, 나노 편집기와
사용자 프로세스로 실행하는 MicroPython·한글 LISP 머꼬를 제공합니다.

『OS 구조와 원리』기반 커널에 한글 입력기와 부산대학교 우균 교수님이
개발한 머꼬 인터프리터를 결합한 [Mowkow OS](https://github.com/yonghun8343/Mowkow-OS) 32bit 구현을 바탕으로, 표준 크로스 툴체인과 실제 블록 I/O를 사용하는 64bit 커널로 확장했습니다.

## 문서

실행할 플랫폼의 문서에서 준비물부터 부팅·문제 해결까지 순서대로 확인할 수 있습니다.

| 문서 | 내용 |
|-|-|
| [x86_64](docs/platforms/x86_64.md) | GNU 툴체인, QEMU IDE/AHCI 실행, BIOS 부팅, 메모리·장치·ABI |
| [Raspberry Pi 5](docs/platforms/raspberry-pi-5.md) | AArch64 빌드, SD 카드 부트 파일, EL1/MMU, SDHCI·RP1·USB·ABI |
| [공통 시스템 구조](docs/architecture.md) | 모듈 책임, 콘솔·GUI·FAT32·프로세스·MicroPython, 빌드·검증, 소스 트리 |

### 이 README에서 확인할 수 있는 내용 

* [실행 화면](#실행-화면) 
* [명령어](#명령어) 
* [진행 상황](#진행-상황)

### 지원 대상

| 대상 | 빌드 명령 | 산출물 | 실행 문서 |
|-|-|-|-|
| x86_64 / QEMU | `make x86_64` | `img64/mowkow64.img` (FAT32 64MiB + ext2 32MiB) | [IDE·AHCI 실행](docs/platforms/x86_64.md#빌드와-실행) |
| Raspberry Pi 5 / AArch64 | `make aarch64` | `build64/aarch64-boot/` 및 `build64/aarch64/root.ext2` | [SD 카드 부팅](docs/platforms/raspberry-pi-5.md#sd-카드-준비와-부팅) |
| 32bit 참조 구현 | `make` | `img/haribote.img` (FAT12 플로피) | `make run`, `make iso` |

`32bit/`는 교재 도구를 사용하는 독립된 참조 트리이고, 현재 개발 대상은
`64bit/`의 공용 코드와 두 플랫폼 백엔드입니다. 기본 `make`는 32bit를 빌드합니다.
전체 목표는 `make help`로 확인합니다.

### 공통 개발 검사

저장소 루트에서 실행합니다. 두 크로스 툴체인이 필요합니다.

```bash
make check64       # 스타일 + 호스트 테스트 + 양 아키텍처 증분 빌드
```

세부 검사와 범위는 [빌드와 검증](docs/architecture.md#빌드와-검증)을 참고하세요.
QEMU 회귀와 Pi 5 실기 검증은 별도입니다.

## 실행 화면

아래 사진은 UNIX 로그인 도입 전의 화면입니다. 현재 사용법은 [명령어](#명령어)를 참고하세요.

### 파이썬 REPL, 머꼬 REPL

![REPL](screenshots/py_mk_repl_test.png)

### CLI - GUI 전환

<p align="center">
    <img src="screenshots/cli_test.png" align="center" width="48%">
    <img src="screenshots/gui_test.png" align="center" width="48%">
</p>

### 나노 에디터를 활용한 파이썬 코딩 및 실행

<p align="center">
    <img src="screenshots/nano_py_test.png" align="center" width="48%">
    <img src="screenshots/py_script_test.png" align="center" width="48%">
</p>

### 나노 에디터를 활용한 머꼬 코딩 및 실행

<p align="center">
    <img src="screenshots/nano_mk_test.png" align="center" width="48%">
    <img src="screenshots/mk_script_test.png" align="center" width="48%">
</p>

## 명령어

64비트에서는 창마다 `/bin/init`이 로그인을 시작합니다. 새 이미지에는
비밀번호가 없어 바로 root 셸이 열립니다. `비밀번호 root`로 먼저 root 비밀번호를
설정하세요. 이후 새 창을 열거나 다시 로그인할 때 사용자 이름과 비밀번호를 묻습니다.
일반 계정은 root에서 `비밀번호 user`로 비밀번호를 정한 뒤 사용할 수 있습니다.

### 처음 실행하기

`make run64` 또는 `make run64-ahci`로 부팅하고 `~ $`에서 입력하세요.
한글이 기본이며 Shift+Space로 한영을 전환합니다. `~`는 현재 사용자의 홈입니다.
`위치`는 실제 경로를 표시합니다. 예제 파일은 `/boot`에 있습니다.

```sh
위치
목록 /boot
출력 한글 > ~/글
읽기 ~/글 | 세기
파이썬 -c 'print(21*2)'
머꼬 /boot/hello.mk
```

| 한글 | 영어 | 기능 |
|-|-|-|
| 도움말, 이동, 위치, 출력 | help, cd, pwd, echo | 셸 도움말, 경로와 출력 |
| 목록, 읽기, 세기, 삭제 | ls, cat, wc, rm | 파일 확인과 삭제 |
| 새폴더, 폴더삭제, 대기 | mkdir, rmdir, sleep | 폴더 관리와 대기 |
| 작업, 앞으로, 뒤로 | jobs, fg, bg | 작업 제어 |
| 로그인, 사용자전환, 비밀번호, 사용자정보 | login, su, passwd, id | 계정과 권한 |
| 파이썬, 머꼬 | python 또는 py, mowkow | 대화형 실행 또는 파일 실행 |
| 실행 | run | 이름은 `/bin`에서 찾고 경로는 그대로 실행 |
| 메모리, 태스크, 지우기 | mem, tasks, clear | 여유 메모리, 태스크 수, 화면 지우기 |
| 새창, 종료, 시스템종료 | new, exit, shutdown | 새 세션, 셸 종료, 전원 끄기 |

파이썬과 머꼬는 같은 대화 세션에서 변수와 정의를 유지합니다. Ctrl+D로 끝내고
다시 시작하면 초기화됩니다. 다른 창에서 실행한 세션과는 상태를 공유하지 않습니다.

### 창과 종료

F12로 기본 콘솔의 전체 화면과 창 모드를 전환합니다. 창 모드에서 `새창`이나
바탕화면 아이콘으로 콘솔을 총 네 개까지 열 수 있습니다. 숨긴 창도 계속 실행되며
작업 표시줄에서 다시 열 수 있습니다.

기본 창의 로그인 셸에서 `종료`를 입력하면 로그인을 다시 시작합니다. 추가 창에서는
그 창을 닫습니다. `사용자전환 user`로 연 셸을 끝내면 이전 셸로 돌아옵니다.
편집 중인 내용은 먼저 저장하세요. root만 `시스템종료`를 실행할 수 있습니다.
디스크 동기화에 실패하면 전원 끄기를 취소합니다.

### BusyBox ash와 나노

기본 이미지에는 간단한 대화형 셸이 들어 있습니다. 스크립트와 추가 도구는
[BusyBox 설치 안내](64bit/unix64/busybox/README.md)를 참고하세요.
[mlibc 빌드](64bit/unix64/mlibc/README.md) 후 두 옵션을 독립적으로 켤 수 있습니다.

```sh
export UNIX64_LIBC_SYSROOT=/tmp/mowkow-mlibc-x86/sysroot
export UNIX64_ARCHIVES=/tmp/mowkow-archives
make run64 UNIX64_NANO=1 UNIX64_BUSYBOX=1
```

이 구성은 `img64/mowkow64-nano-busybox.img`로 부팅합니다. 기본 이미지와
저장 내용은 공유하지 않습니다. 로그인 셸이 ash이며 `셸 파일`로 스크립트를
실행합니다. `나노 글`로 파일을 열고 Ctrl+S로 저장한 뒤 Ctrl+X로 나옵니다.
파일 크기는 64KiB까지 지원합니다. 쓰기나 동기화 실패 시 수정 표시가 남습니다.
디스크에는 파일 일부만 남을 수 있어 편집기를 닫기 전에 다른 파일로 저장하세요.

## 진행 상황

| 항목 | 상태 |
|-|-|
| x86_64 롱 모드 / Pi 5 AArch64 EL1 부팅 | ✅ |
| FAT32 읽기/쓰기 | ✅ |
| 한글 콘솔 (두벌식, UTF-8) | ✅ |
| 시트/창 컴포지터, 창 전환 | ✅ |
| 다중 콘솔 (콘솔당 태스크, 작업 표시줄) | ✅ |
| ELF64 유저 프로세스, 사용자 모드 진입, 시스템 콜 | ✅ |
| 사용자 프로세스로 실행하는 MicroPython | ✅ |
| 나노 편집기 | ✅ |
| 머꼬 인터프리터 (MicroPython 위에서) | ✅ |
| 프로세스별 주소 공간 (R/RW/RX, 스택 guard) | ✅ |
| 여러 창에서 UNIX 프로세스 동시 실행 | ✅ |

## 사용할 때

- 두 64비트 플랫폼 모두 ext2가 루트이고 FAT32는 `/boot`입니다.
- 나노로 저장한 파일은 실행 중인 디스크 이미지나 SD 카드에 남습니다.
  매체·이미지를 새로 만들거나 덮어쓰면 저장 파일이 사라질 수 있습니다.
- 각 프로세스는 이미지·힙·스택과 페이지 테이블을 각각 소유합니다.
  서로 다른 창에서 MicroPython과 머꼬를 독립적으로 실행할 수 있습니다.
- 프로세스 격리의 Pi 5 실기기 검증은 남아 있으며, 신뢰된 내장 앱을 대상으로 합니다.

플랫폼별 매체·이미지 주의 사항은 실행 문서에, 메모리·앱·캐시 등의 제약은
[공통 한계](docs/architecture.md#공통-한계)에 정리했습니다.
