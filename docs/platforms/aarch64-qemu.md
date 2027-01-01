# AArch64 QEMU virt 실행과 검사

`make run-a64-qemu`는 AArch64 커널과 UNIX 디스크를 빌드하고 QEMU 그래픽 창을 엽니다.
첫 실행 때 작업 디스크를 만들고 다음 실행부터 같은 디스크를 엽니다.
**편집한 파일을 저장한 뒤 root 셸에서 `시스템종료` 또는 `shutdown`을 입력하세요.**
QEMU 창을 강제로 닫으면 다음 부팅에서 ext2가 읽기 전용으로 열릴 수 있습니다.

`make test-a64-qemu`는 [자동 검사](#자동-검사) 여섯 단계를 차례로 실행합니다.
개별 검사 명령으로 실패한 단계만 다시 실행할 수도 있습니다.

`make test-a64-qemu-boot`는 디스크 없이 커널을 부팅해 EL1 진입, 장치 트리
판독, RAM 크기 검사와 MMU 전환을 확인합니다. 1 GiB 구성에서는 타이머 인터럽트로
태스크를 교대하고 FP/SIMD 문맥 보존을 검사한 뒤 디스크 누락을 보고해야 합니다.

`make test-a64-qemu-storage`는 VirtIO 블록 장치로 UNIX 디스크를 연결합니다.
정상 디스크에서는 네 파일시스템을 마운트하고 한글 글꼴을 읽은 뒤 UNIX 셸을 시작합니다.

`make test-a64-qemu-login`은 같은 GUI 경로에서 셸과 로그인 실패 화면을 검사합니다.
`make test-a64-qemu-input`은 키보드와 마우스로 한글 명령, 창 전환, 파일 편집을
검사합니다. 두 검사 모두 창을 열지 않고 QMP로 ramfb 화면을 캡처합니다.
입력 검사는 파이프와 리다이렉션으로 파이썬과 머꼬를 실행하고, `시스템종료` 후
호스트에서 ext2를 확인합니다. `make test-a64-qemu-process`는 두 창에서
자식 프로세스의 메모리 접근 예외가 부모와 다른 창에 영향을 주는지 확인합니다.
`make test-a64-qemu-shutdown`은 종료 권한, 재부팅 후 한글 파일 내용과 크기,
저장 오류가 발생했을 때의 동작을 검사합니다. 자동 검사는 작업 디스크를 쓰지 않습니다.

## 실행

저장소 루트에서 실행합니다. GNU Make 4.3 이상, Python 3.12 이상,
`aarch64-none-elf-{gcc,ld,objcopy}`, `virt-8.2`를 지원하는
`qemu-system-aarch64`와 저장소의 lwIP 서브모듈이 필요합니다.

```sh
git submodule update --init third_party/lwip
make test-a64-qemu-boot
```

실행 파일 경로는 `A64_QEMU`로 지정할 수 있습니다. 디스크 없는 검사는
`build64/aarch64-qemu/Image`만 빌드합니다. 저장장치 검사에는
[Pi 5 빌드 도구와 서브모듈](raspberry-pi-5.md#준비물), mtools의 `mtype`도 필요합니다.

```sh
git submodule update --init --recursive
make run-a64-qemu
```

그래픽 세션과 GTK 또는 SDL을 지원하는 QEMU가 필요합니다. 셸 입력은 QEMU 창에서
받고, 실행한 호스트 터미널에는 PL011 출력이 표시됩니다. 한글 모드로 시작합니다.
`Shift+Space`로 한영을 전환하고 `F12`로 첫 터미널을 전체 화면으로 바꾸거나
창 모드로 돌아옵니다. `새창`을 실행한 뒤 아래 작업 표시줄에서 터미널을 선택하세요.
입력이 안 되면 직렬 로그의 `virt: keyboard ready`와 `virt: mouse ready`를 확인하세요.
`virt: no keyboard` 또는 `virt: no mouse`가 표시되면 해당 장치의 QEMU 인자와
`virtio-mmio.force-legacy=false` 설정을 확인하세요.

### 작업 디스크

기본 작업 디스크는 `out/aarch64-qemu/work-nano-busybox.img`입니다.
`UNIX64_NANO=0 UNIX64_BUSYBOX=0`으로 실행하면 별도의 `work.img`를 사용합니다.
커널이나 원본 이미지를 다시 빌드해도 기존 작업 디스크의 파일과 프로그램은 그대로입니다.
`make clean-a64`와 `make clean64`도 기본 작업 디스크를 보존합니다.
새 프로그램이 들어 있는 원본으로 시작하려면 새 경로를 지정하세요.

```sh
make run-a64-qemu A64_QEMU_WORK_DISK=out/aarch64-qemu/second.img
```

같은 경로를 다시 지정하면 그 디스크를 재사용합니다. 실행 중에는 디스크를 수정하지
말고 정상 종료 후 백업하세요. 강제 종료했다면 디스크를 별도로 보관하고 복사본에서
두 번째 파티션을 추출해 `e2fsck -fn`으로 검사하세요. `BOOT_TEST64=1`은 FAT32를
변경하는 부팅 검사이므로 작업 경로를 지정해도 임시 복사본에서만 실행합니다.

### 자동 검사

그래픽 세션은 필요 없습니다. 위 빌드 도구에 GNU coreutils의 `timeout`,
mtools의 `mtype`과 `mcopy`, e2fsprogs의 `e2fsck`, `dumpe2fs`, `debugfs`를 추가로 준비합니다.

```sh
make test-a64-qemu
make test-a64-qemu UNIX64_NANO=0 UNIX64_BUSYBOX=0
```

첫 명령은 기본 BusyBox ash와 나노를, 두 번째는 최소 셸을 사용합니다.
`boot → storage → login → input → process → shutdown` 순으로 실행하며
한 단계가 180초를 넘거나 실패하면 중단합니다. 기본 기록은
`build64/aarch64-qemu/regression-nano-busybox.log`, 최소 구성은 같은 디렉터리의
`regression.log`입니다. 같은 구성으로 재실행하면 이전 기록을 교체합니다.

#### 실패 지점 찾기

1. 기록 끝의 `FAIL` 앞 단계 이름과 `last=` 뒤의 마지막 성공 단계를 확인하세요.
   `last=none`이면 첫 단계에서 중단된 것입니다. 종료 상태 124는 제한 시간 초과입니다.
2. 해당 단계의 QEMU 버전과 전체 인자, `-serial file:` 다음의 경로를 확인하세요.
   부팅·저장장치·로그인 단계의 임시 직렬 출력은 통합 로그에 남습니다.
   이후 단계는 같은 빌드 디렉터리에 PL011 로그와 `.qemu.log`를 남깁니다.
3. `process`에서만 자식의 `EL0 FAULT` 두 건이 정상입니다. `ESR`, `FAR`, `ELR`,
   `SPSR`, `SP`와 일반 레지스터를 확인하세요. `EL1 PANIC`은 커널 오류입니다.
   셸 프롬프트가 없으면 마운트·글꼴 진단과 `/bin/init`을 먼저 확인하세요.
4. 아래에서 해당 단계만 같은 옵션으로 다시 실행하세요. 자동 검사에 성공해도
   기존 작업 디스크에서만 실패하면 [새 경로](#작업-디스크)로 비교하세요.

```sh
make test-a64-qemu-boot
make test-a64-qemu-storage
make test-a64-qemu-login
make test-a64-qemu-input
make test-a64-qemu-process
make test-a64-qemu-shutdown
```

`make aarch64-qemu`는 QEMU 실행 없이 커널과 디스크를 만듭니다. Pi 5 부트
파일은 설치하지 않습니다. 기본 디스크는 `img64/aarch64-qemu-nano-busybox.img`이며
옵션에서 제외한 프로그램은 파일 이름에서도 빠집니다. 두 옵션을 모두 끄면
`img64/aarch64-qemu.img`가 됩니다.

97 MiB 디스크의 MBR에는 부트 코드가 없습니다. 첫 파티션은 LBA 2048에서
시작하는 64 MiB FAT32이며 `H04.FNT`와 공용 스크립트가 들어갑니다.
두 번째는 LBA 133120에서 시작하는 32 MiB ext2입니다. Pi 5와 공유하는
`build64/aarch64/root*.ext2` 중 같은 옵션으로 만든 파일을 그대로 복사합니다.

**QEMU를 직접 호출할 때는 원본을 복사해 사용하세요.** ext2는 쓰기 가능으로 마운트할 때
정상 종료 표시를 지웁니다. QMP로 종료한 디스크를 다시 사용하면 읽기 전용으로
마운트됩니다. [저장장치 검사](../../64bit/tools/aarch64_storage64.py)는 임시
복사본에만 쓰며, `BOOT_TEST64=1`이면 FAT32의 `M4TEST.TXT` 쓰기와 호스트
읽기까지 검사합니다.

[검사 도구](../../64bit/tools/aarch64_boot64.py)는 QEMU 버전과 실제 실행 인자를
출력합니다. TCG에서 Cortex-A76 한 코어와 GICv2를 사용하고 ramfb, VirtIO
키보드와 마우스를 연결합니다. 각 부팅에서 PL011 출력을 최대 10초 기다립니다.
QMP로 PC를 읽어 EL1h의 상위 커널 주소를 확인합니다. 셸 실행 후에는 EL0t의
사용자 이미지 주소도 허용합니다. 지원하지 않는 RAM 구성에서는 물리 주소의
WFI 명령을 확인합니다.

## 실행 기록

### Q7 통합 회귀

2026-12-31, `3989225`까지의 변경을 QEMU 8.2.2의 virt-8.2, Cortex-A76 한 코어,
TCG, GICv2와 RAM 1 GiB로 검사했습니다. 기본 구성과 최소 구성에서 각각
`make test-a64-qemu`의 여섯 단계가 통과했습니다.

| 단계 | 확인한 결과 |
| --- | --- |
| boot | 디스크 없는 부팅과 지원하지 않는 RAM 거부, 타이머 선점과 FP/SIMD 보존 |
| storage | 루트 일치, FAT 글꼴, 네 마운트, 디스크 누락·FAT 단독·읽기·쓰기·플러시 오류 |
| login | 정상 프롬프트와 init 누락 안내를 PL011과 QMP 화면에서 대조 |
| input | 두벌식·삭제·Ctrl-C·F12·창 전환, 파이썬과 머꼬의 파일 출력, 기본 구성의 나노 저장 |
| process | 두 창에서 TLS·FP 보존, fork 후 exec 초기화, 자식만 SIGSEGV로 종료, 부모의 waitpid와 정상 복귀 |
| shutdown | 권한 거부, 두 종료 명령과 재부팅, 14바이트 파일 보존, 쓰기·플러시 실패 후 종료 거부 |

입력 검사에서 `출력 21 | python -c 'print(int(input())*2)' > 답`과
`머꼬 /boot/hello.mk | 읽기 > 인사`를 실행했습니다. 명령 에코를 제외한 셸 결과는
각각 `42`와 `(안녕, 머꼬?)`였고, 종료 후 두 파일의 마지막 줄바꿈까지 일치했습니다.
두 자식 프로세스의 의도한 예외는 각각 `ESR=0x0000000092000006`, `FAR=0`이었습니다.
`BOOT_TEST64=1` 저장 검사는 별도 복사본에서 통과했습니다. 저장장치 단계에서 QEMU를
강제로 실패시킨 별도 검사에서는 `[storage] FAIL status=1 last=boot`를 확인했습니다.

빈 빌드 경로에 `make check64 aarch64-sd`를 실행해 호스트 테스트 163개와
x86_64·Pi 5·virt 빌드를 통과했습니다. 기존 virt 작업 디스크의 SHA-256은
검사 전후 동일했습니다.

x86_64 IDE와 AHCI의 QEMU·ext2·종료·로그인 검사도 통과했습니다. 첫 AHCI 검사에서는
`greet.mk`의 질문 중간에 입력 에코가 끼었습니다. 질문 한 줄을 기다리도록 수정한 후
두 전송 방식에서 각각 12개 비교와 앱 검사를 통과했습니다.
[Pi 5의 부팅·로그인 결과와 재검증 항목](raspberry-pi-5.md#q7-실기-기록)은 별도로 기록했습니다.

#### ls 응답 시간

2027-01-01, 위와 같은 virt 환경에서 ext2 캐시와 100 Hz 선점이 적용된
`1eb5ff3`을 기준으로 비교했습니다. 새 커널은 작업이 잠들거나 데스크톱이
화면 갱신을 마치면 실행 가능한 작업에 바로 CPU를 넘깁니다. fork와 exec의
메모리 복사·초기화는 정렬된 구간을 32바이트씩 처리하고, 터미널 스크롤은
창 테두리를 건드리지 않도록 본문을 한 행씩 복사합니다.

`make test-a64-qemu-input`은 [입력 검사 도구](../../64bit/tools/aarch64_input64.py)로
`ls /bin`과 `목록 /bin`의 출력을 대조하고 `ls /bin`을 다섯 번 더 실행합니다.
QMP로 Enter를 보내기 직전부터 PL011에 다음 프롬프트가 나타날 때까지의 첫 실행
시간과 반복 중앙값을 출력합니다. 타이핑 시간은 제외합니다. 호스트 부하에 따라
측정값이 달라지므로 통과 조건은 출력 일치와 반복 중 추가 디스크 읽기 0건입니다.

아래 비교에서는 명령마다 같은 구성의 디스크를 새로 복사해 부팅하고 로그인 직후
`timed_listing()`으로 측정했습니다. 영어와 한글 명령을 한 번씩 실행한 뒤 영어
명령을 다섯 번 반복했습니다. 두 커널의 실행 순서를 바꿔 한 번 더 측정했습니다.
표의 단위는 ms이며 첫 실행 두 번의 범위와 반복 열 번의 중앙값을 반올림했습니다.

| 구성과 명령 | 기존 첫 실행 | 변경 후 첫 실행 | 기존 반복 | 변경 후 반복 |
| --- | ---: | ---: | ---: | ---: |
| BusyBox ash · `ls` | 381–436 | 87–96 | 416 | 97 |
| BusyBox ash · `ls /bin` | 371–438 | 147–151 | 559 | 154 |
| 최소 셸 · `ls` | 126–209 | 63–66 | 166 | 53 |
| 최소 셸 · `ls /bin` | 286–308 | 72–89 | 404 | 100 |

두 커널 모두 반복 실행 중 QMP `query-blockstats`의 읽기 요청 증가량은 0건이었습니다.
첫 실행 시 `ls`와 `ls /bin`의 읽기 요청은 각각 기본 구성에서 1건과 0건,
최소 구성에서 4건과 3건으로 변경 전후가 같았습니다.

빈 경로의 `make check64 aarch64-sd`에서 호스트 테스트 165개와 전체 빌드를
통과했습니다. 두 구성의 `make test-a64-qemu` 여섯 단계와 x86_64 IDE·AHCI의
QEMU·ext2·종료·로그인 회귀도 통과했습니다. Pi 5 실기 응답 시간은 미측정입니다.

### Q6 정상 종료와 파일 보존

2026-12-31, `06edb47`까지의 변경을 QEMU 8.2.2의 virt-8.2에서 확인했습니다.
[종료 검사](../../64bit/tools/aarch64_shutdown64.py)를 기본 BusyBox ash와
나노·BusyBox를 제외한 최소 셸에서 각각 실행했습니다.

첫 부팅에서 `사용자전환 user` 후 `시스템종료 ; 출력 $?`를 실행하자 권한 오류와
상태 1이 표시됐습니다. `종료`로 root 셸에 돌아와 아래 명령을 실행했습니다.

```text
~ $ 출력 한글 자료 > 저장
~ $ 읽기 저장
한글 자료
~ $ 세기 < 저장
1 2 14
~ $ shutdown
시스템 종료: 저장장치를 동기화합니다.
저장 완료. 시스템 전원을 끕니다.
```

같은 복사본을 다시 부팅해 `읽기 저장`과 `세기 < 저장`의 결과를 대조했습니다.
`출력 확인 > 재부팅`과 `읽기 재부팅`으로 새 파일도 쓸 수 있음을 확인한 뒤
`시스템종료`를 실행했습니다.

두 번 모두 QMP의 `SHUTDOWN` 이벤트에 `guest=true`와 `reason=guest-shutdown`이
기록됐고 QEMU 종료 코드는 0이었습니다. 매번 추출한 ext2 파티션이 `e2fsck -fn`을
통과했고 `dumpe2fs`는 `clean`을 보고했습니다. `debugfs`로 읽은 `/home/저장`의
UTF-8 본문은 마지막 줄바꿈까지 14바이트로 일치했습니다.

공통 종료 경로는 파일 매핑의 변경 내용을 기록하고 ext2와 FAT32를 차례로
동기화합니다. 장치 flush까지 성공하면 virt는 PSCI `SYSTEM_OFF`를 HVC로 호출합니다.
파일 매핑 기록에 실패하면 볼륨을 닫기 전에 종료를 취소합니다. 쓰기 가능했던 ext2에
쓰기나 flush 오류가 발생하면 같은 부팅에서 종료를 다시 요청해도 거부합니다.

검사한 디스크를 세 번 복사해 각각 실행 중인 VirtIO 장치에 오류를 주입했습니다.
세 경우 모두 기존 파일의 내용은 보존됐습니다.

| 오류 | 게스트에서 확인한 결과 | 호스트에서 읽은 ext2 상태 |
|---|---|---|
| 파일 읽기 | 오류 제거 후 같은 파일 읽기, 새 파일 쓰기와 정상 종료 성공 | `clean` |
| 파일 끝에 쓰기 | 오류 제거 후에도 새 쓰기와 종료 거부, 기존 파일 읽기 성공 | `not clean with errors` |
| 종료 중 flush | 첫 종료와 재시도 모두 거부, 새 쓰기 거부, 기존 파일 읽기 성공 | `not clean with errors` |

종료가 거부된 두 세션은 셸이 계속 응답하는 것을 확인한 뒤 호스트에서 정리했습니다.
PL011 로그는 `build64/aarch64-qemu/shutdown-nano-busybox-{create,reboot,read,write,flush}.log`에
남습니다. 최소 구성에서는 파일 이름에서 `-nano-busybox`가 빠집니다.

별도 작업 경로로 `make run-a64-qemu` 그래픽 창에도 QMP 키 입력을 보냈습니다.
`출력 한글 > 글`과 `shutdown` 후 다시 부팅해 `읽기 글`로 내용을 확인하고
`시스템종료`로 종료했습니다. 세 번째 부팅에서 QMP `quit`을 보내자 실행 명령이
예상대로 실패했습니다.

### Q5 한글 입력과 파일 편집

2026-12-31, `7d333da`까지의 변경을 QEMU 8.2.2의 virt-8.2에서 확인했습니다.
[입력 검사](../../64bit/tools/aarch64_input64.py)는 로그인 직후 빈 줄을 보내지 않고
첫 키부터 두벌식으로 명령을 입력합니다. 기본 이미지에서는 `make run-a64-qemu`에
QMP를 연결해 그래픽 창에서도 같은 순서를 실행했습니다. 입력은 QMP로 주입했습니다.

1. `위치`를 실행합니다. `출력 학`까지 입력한 뒤 Backspace로 조합 중인 받침을
   지우고 ㄴ과 ‘글’을 입력합니다. 셸이 ‘한글’을 출력해야 합니다.
2. `cat`을 실행하고 Ctrl-C를 누른 뒤 `echo $?`로 종료 상태 130을 확인합니다.
3. F12를 두 번 눌러 전체 화면과 창 모드의 제목 표시줄과 하단 색을 대조합니다.
   `새창`에서 `이동 /tmp`를 실행합니다. 작업 표시줄의 첫째, 둘째, 첫째 창을
   클릭해 각각 `위치`를 실행하면 `/home`, `/tmp`, `/home` 순으로 출력됩니다.
4. 첫 창에서 `나노 새글`을 실행합니다. ‘한글’ 입력 후 왼쪽 방향키, ‘가’,
   오른쪽 방향키, ‘끝’을 차례로 입력합니다. Ctrl-S로 저장하고 Ctrl-X로 나와
   `읽기 새글`로 확인합니다. 호스트에서도 `debugfs`로 `/home/새글`을 읽어
   UTF-8 본문과 마지막 LF까지 13바이트를 대조했습니다. `UNIX64_NANO=0`이면
   이 단계만 생략합니다.

![두 터미널 중 첫 창에서 나노로 새글을 저장한 화면](aarch64-qemu-nano.png)

기본 구성의 `build64/aarch64-qemu/input-nano-busybox.log`에서 발췌했습니다.
두 옵션을 모두 끄면 로그는 같은 디렉터리의 `input.log`에 남습니다.

```text
~ $ 위치
/home
~ $ 출력 한글
한글
~ $ cat
^C
~ $ echo $?
130
```

```text
~ $ 읽기 새글
한가글끝
```

- 장치 순서를 뒤집거나 마우스를 제외해도 `위치`가 실행됐습니다.
  키보드 없이 마우스만 연결해도 로그인 프롬프트에 도달했습니다.
- [장치 모형](../../64bit/tests/aarch64_virtio_input64_host.c)에서 잘못된 기능 정보,
  큐 고갈, 짧은 완료와 리셋 미응답을 확인했습니다. 키보드가 멈춘 뒤에도
  마우스는 동작했습니다. [이벤트 검사](../../64bit/tests/aarch64_input_event64_host.c)는
  반복 키, 이동량 범위와 동기화 손실 후 조합 키 및 드래그 해제를 확인합니다.

### Q4 화면과 첫 UNIX 셸

2026-12-31, `1db6623`, QEMU 8.2.2의 virt-8.2에서 확인했습니다.
[로그인 검사](../../64bit/tools/aarch64_login64.py)는 매번 원본 디스크를 복사합니다.
기본 이미지의 BusyBox ash와 nano·BusyBox를 뺀 이미지의 자체 셸에서 다음과 같은
직렬 출력을 확인했습니다.

```text
virt: virtio-blk ready
virt: ext2 / FAT32 /boot tmpfs /tmp devfs /dev OK
virt: /boot/H04.FNT OK
virt: ramfb ready
머꼬 OS AArch64 콘솔
한글 입력이 기본입니다. Shift+Space로 영어 입력으로 전환합니다.
~ $
```

![기본 이미지에서 자동 로그인한 터미널](aarch64-qemu-login.png)

- [fw_cfg](https://www.qemu.org/docs/master/specs/fw_cfg.html)의
  [etc/ramfb](https://github.com/qemu/qemu/blob/v8.2.2/hw/display/ramfb.c)에
  XRGB8888, 1024×768, 행당 4096바이트를 설정했습니다. 물리 주소 범위는
  `[0x60000000, 0x60300000)`입니다. `-device ramfb`가 없으면 커널이
  `virt: rejected fw_cfg etc/ramfb`를 출력하고 멈춥니다.
- QMP의 `screendump`에서 바탕화면, 제목 표시줄, 창 테두리와 본문 색을 검사합니다.
  제목의 ‘터’, 첫 줄의 ‘머’와 세 번째 줄의 프롬프트를 픽셀 단위로 대조합니다.
  직렬 포트에서는 안내 두 줄 다음에 공백까지 포함한 `~ $ `가 와야 합니다.
- 별도 부팅에서 `-d in_asm -dfilter 0x400000..0x7fffff -D /tmp/virt.trace`로
  사용자 이미지 구간을 추적했습니다. 기본 디스크의 `/bin/init`과 `/bin/login`은
  모두 `0x401000`에서 시작합니다. 각 ELF 진입부의 첫 24바이트를 대조해 두 프로그램과
  이어지는 `/bin/sh`(`0x40c000`)의 실행 순서를 확인했습니다.

다른 복사본에서는 `debugfs`로 `/bin/init`만 지우고 `e2fsck -fn`을 통과한 뒤 부팅합니다.
직렬 출력에는 ‘로그인 시작 실패. 키를 눌러 다시 시도하세요.’가 한 번만 나타났습니다.
1초간 추가 출력이 없었고 화면에는 프롬프트 자리에 실패 안내가 표시됐습니다.
별도 명령 추적에서도 사용자 이미지 구간의 실행 기록이 없었습니다.
`ca46306`에서 두 부팅에 같은 로그 경로를 쓰고, QEMU를 시작하기 전에 이전 출력을
지우도록 했습니다. 두 구성에서 모두 다시 통과했습니다.

![init이 빠진 디스크에서 재시도를 기다리는 터미널](aarch64-qemu-missing-init.png)

기존 외부 mlibc sysroot를 지정했다면 AArch64용 라이브러리를 다시 빌드하세요.
`sys_tcb_set() failed`가 보이면 [mlibc 준비 절차](../../64bit/unix64/mlibc/README.md)에
따라 초기 TCB 정렬 패치와 스레드 포인터 변환이 적용됐는지 확인하세요.
기본 캐시는 소스가 바뀌면 자동으로 갱신됩니다.

### Q3 VirtIO 블록 장치와 UNIX 디스크

2026-12-29, `ff4e0eb`, QEMU 8.2.2의 virt-8.2에서 기본 디스크와
nano·BusyBox를 제외한 디스크 모두 다음 출력을 확인했습니다.

```text
virt: virtio-blk ready
virt: ext2 / FAT32 /boot tmpfs /tmp devfs /dev OK
virt: /boot/H04.FNT OK
virt: /bin/init ELF64 AArch64 OK
```

- 호스트에서 MBR 경계와 글꼴 바이트, ext2 원본과의 일치, ELF64 AArch64
  기계 종류를 확인했습니다. `e2fsck -fn`은 부팅 전 원본과 마운트 후 복사본
  모두에서 통과했습니다. 복사본에서는 ext2의 쓰기 가능 마운트 표시를 확인했습니다.
- 디스크가 없으면 장치 탐색 단계에서, FAT32만 있으면 ext2 루트 마운트
  단계에서 부팅을 거부했습니다. QEMU `blkdebug`로 읽기·쓰기·flush에 각각
  오류를 주입해 PL011에 해당 요청과 상태가 출력되고 부팅이 중단됨을 확인했습니다.
- [호스트 장치 모형](../../64bit/tests/aarch64_virtio64_host.c)에서 기능 협상,
  16비트 인덱스 순환, 잘못된 완료 ID·길이, 요청 시간 초과와 리셋 미응답을
  검사했습니다. 리셋이 확인되기 전에는 DMA 버퍼를 재사용하지 않습니다.

### Q2 메모리와 선점

2026-12-29, `302ae49`, QEMU 8.2.2의 1 GiB 구성에서 기록했습니다.
PC와 태스크별 실행 횟수는 빌드와 실행 시점에 따라 달라집니다.

```text
Mowkow OS / QEMU virt / AArch64 EL1 dtb=0x0000000048000000
virt: RAM [0x0000000040000000, 0x0000000080000000)
virt: DTB OK
virt: MMU off pc=0x00000000400aed4c
virt: MMU on pc=0xffffff80400aed4c
virt: RAM and MMIO high, low aliases absent, EL0 denied
M3: exceptions + scheduler + high-half paging OK
virt: pool [0x0000000040800000, 0x0000000060000000)
CNTP: PPI=0x0000001e CNTFRQ=0x03b9aca0 TVAL=0x00098968
scheduler: ticks=0x0000003d switches=0x00000008 main=0x00000014 worker=0x00020000
scheduler: ticks=0x0000006f switches=0x00000012 main=0x00000040 worker=0x00070000
FP/SIMD: a=0x000d8ed8 b=0x000d950c PASS
EL1h high pc=0xffffff80400824a4
```

- 커널은 RAM과 장치 구간 양 끝에서 EL1 상위 주소를 물리 주소로 변환하고,
  하위 별칭이 사라졌는지와 EL0 접근이 차단됐는지 검사합니다. 메모리 풀은
  RAM 시작점에서 8 MiB부터 512 MiB까지입니다.
- 물리 타이머는 PPI 30을 사용합니다. 위 로그의 카운터 주파수는 62,500,000 Hz,
  재설정 간격은 625,000카운트로 설정 주기는 10 ms입니다.
- 두 표본 사이에 타이머 틱은 61에서 111로, 태스크 전환은 8회에서 18회로 늘었습니다.
  메인 태스크와 작업 태스크의 진행 횟수가 모두 증가해야 통과합니다.
  별도의 두 태스크가 FP/SIMD 레지스터와 연산 결과를 확인하고 종료합니다.
  이후에도 타이머와 스케줄러는 계속 동작합니다.

### Q1 직렬 진입

2026-12-29, `4e94a63`, QEMU 8.2.2에서 확인했습니다. 주소는 이 빌드의 관찰값입니다.

| RAM | 전달된 DTB | 결과 |
| --- | --- | --- |
| 1 GiB | `0x48000000` | 장치 검사와 MMU 전환 후 상위 주소에서 대기 |
| 128 MiB | `0x44000000` | RAM 크기 진단 후 물리 주소에서 대기 |
| 512 MiB | `0x48000000` | 같은 진단 후 물리 주소에서 대기 |
| 2 GiB | `0x48000000` | 같은 진단 후 물리 주소에서 대기 |

1 GiB 부팅에서 같은 명령의 주소가 다음과 같이 바뀌었습니다.

```text
Mowkow OS / QEMU virt / AArch64 EL1 dtb=0x0000000048000000
virt: RAM [0x0000000040000000, 0x0000000080000000)
virt: DTB OK
virt: MMU off pc=0x00000000400807ec
virt: MMU on pc=0xffffff80400807ec
EL1h WFI pc=0xffffff80400801e4
```

다른 세 구성은 `virt: rejected RAM size (require 1 GiB)`를 출력하고
MMU와 할당기를 시작하기 전에 멈췄습니다. 네 경우가 모두 예상과 일치하면
`QEMU virt diskless boot: PASS`가 표시됩니다.
