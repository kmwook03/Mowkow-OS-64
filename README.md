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
| x86_64 / QEMU | `make x86_64` | `img64/mowkow64.img` (FAT32 64MiB) | [IDE·AHCI 실행](docs/platforms/x86_64.md#빌드와-실행) |
| Raspberry Pi 5 / AArch64 | `make aarch64` | `build64/aarch64-boot/` (부트 파티션에 복사할 파일 묶음) | [SD 카드 부팅](docs/platforms/raspberry-pi-5.md#sd-카드-준비와-부팅) |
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

플랫폼별 부팅이 끝난 뒤 사용하는 공통 콘솔 명령입니다.

### 애플리케이션 실행

애플리케이션 이름만 입력하면 실행됩니다.

```bash
# 예) 나노 편집기 열기
> 나노

# 예) 나노 편집기로 텍스트 파일 열기
> 나노 README.TXT

# 예) 파일 내용 보기
> cat readme.txt
```

`나노`는 GNU nano 9.3 코어를 사용합니다. `Ctrl+O`로 저장, `Ctrl+X`로 종료,
`Ctrl+W`로 검색, `Ctrl+\`로 바꾸기, `Alt+U`/`Alt+E`로 실행 취소/재실행합니다.
한/영 전환은 기존 키를 사용하며 열기와 저장은 64KiB까지 지원합니다.

### UNIX 셸에서 nano 실행

[mlibc 빌드 안내](64bit/unix64/mlibc/README.md)에 따라 만든 sysroot를 지정하면
별도 이미지 `img64/mowkow64-nano.img`에 `/bin/nano`와 `/bin/나노`를 설치합니다.
기본 이미지와 저장 내용은 공유하지 않습니다. 부팅 후 `>`에서 `sh`를 실행하고
`~ $`에서 `나노 글`을 입력하세요. `Ctrl+S`로 저장하고 `Ctrl+X`로 돌아옵니다.
저장 중 쓰기나 동기화에 실패하면 수정 표시가 남습니다. 디스크에는 파일 일부만
남을 수 있으므로 편집기를 닫기 전에 다른 파일로 저장하세요.

```sh
make run64 UNIX64_NANO=1 UNIX64_LIBC_SYSROOT=/tmp/mowkow-mlibc-x86/sysroot
```

### CLI-GUI 전환

```bash
# 한글 명령어
> 창

# 영어 명령어
> window
```

화면 출력 모드를 변경합니다.
GUI 모드에서는 마우스로 제목 표시줄을 끌어 창을 옮기거나, 창을 클릭해 활성 창을 바꿀 수 있습니다.
전체 화면 토글은 터미널 0에서만 동작합니다.
모든 터미널을 닫은 뒤 새로 열면 0번부터 다시 할당되며, `창`/`window` 전환도 사용할 수 있습니다.

```bash
# 콘솔 하나 더 띄우기 (최대 4개)
> 새창
> new
```

숨긴 콘솔은 자기 태스크에서 계속 실행됩니다. 닫기 버튼은 종료를 요청하며,
실행 중인 앱이나 인터프리터가 끝나 프롬프트로 돌아오면 태스크와 창을 정리합니다.
바탕화면 아이콘으로도 새 콘솔을 띄울 수 있고, 작업 표시줄에서 숨긴 콘솔을 되살릴 수 있습니다.

`exit` 또는 `종료`를 입력하면 현재 콘솔 창을 닫습니다.
CLI(전체 화면) 모드에서는 두 명령의 창 닫기 기능이 비활성화됩니다.

### 시스템 종료

콘솔 프롬프트에서 `시스템종료` 또는 `shutdown`을 입력합니다.
파일시스템과 저장장치를 동기화한 뒤 QEMU 또는 Pi 5의 전원을 끕니다.
동기화에 실패하면 종료를 취소하므로 전원을 분리하지 말고 오류를 확인하세요.
자동 전원 끄기를 지원하지 않으면 안전하게 정지한 뒤 전원을 분리해도 된다고 표시합니다.

나노 등에서 편집 중인 내용은 먼저 저장하세요. 앱 내부의 미저장 내용은 자동으로 저장하지 않습니다.
`종료`/`exit`는 현재 콘솔 창을 닫는 명령으로 유지됩니다.

### 파이썬

```bash
# REPL 시작 (Ctrl-D로 나감)
> py

# 파일 실행
> py TEST.PY
```

### 머꼬

```bash
# REPL 시작 (빈 줄, Ctrl-C, Ctrl-D 중 아무거나로 나감)
> 머꼬

# 파일 실행
> 머꼬 hello.mk
```

```
> 머꼬
>  (정의 (제곱 수) (* 수 수))
>  (제곱 12)
144
>  0육ㄱ
10
>
간편한 한글 프로그래밍 언어 '머꼬'를 사용해 주셔서 고맙습니다.
```

x86_64에서 `sh`로 들어가면 `python`·`파이썬`, `mowkow`·`머꼬`를 사용할 수 있습니다.
셸에서는 현재 디렉터리에서 파일을 찾습니다. 예제는 `머꼬 /boot/hello.mk`로 실행합니다.
변수와 정의는 같은 REPL에서 유지되며 다시 시작하면 초기화됩니다.

### 기타 명령어

```bash
> help
> 목록 / ls # 파일 목록
> 메모리 / mem # 남은 메모리
> 지우기 / clear # 화면 지우기
> 태스크 / tasks # 태스크 전환 횟수
> ticks # 타이머 틱
> 읽기 / type # 파일 내용 보기
> 실행 / run # 실행 파일 실행 (예: run HELLO)
```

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
| 콘솔별 ELF 앱 동시 실행 (최대 4개) | ✅ |

## 사용할 때

- 기존 콘솔은 FAT32 루트를 사용합니다. x86_64 UNIX 셸에서는 ext2가 루트이고 FAT32는 `/boot`입니다.
- 나노로 저장한 파일은 실행 중인 디스크 이미지나 SD 카드에 남습니다.
  매체·이미지를 새로 만들거나 덮어쓰면 저장 파일이 사라질 수 있습니다.
- ELF 앱은 콘솔마다 하나씩 최대 4개를 실행하며, 이미지·힙·스택과 페이지 테이블을 각각 소유합니다.
  서로 다른 창에서 MicroPython과 머꼬를 독립적으로 실행할 수 있습니다.
- 프로세스 격리의 Pi 5 실기기 검증은 남아 있으며, 신뢰된 내장 앱을 대상으로 합니다.

플랫폼별 매체·이미지 주의 사항은 실행 문서에, 메모리·앱·캐시 등의 제약은
[공통 한계](docs/architecture.md#공통-한계)에 정리했습니다.
