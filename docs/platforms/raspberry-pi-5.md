# Raspberry Pi 5 (AArch64)

[프로젝트 소개](../../README.md) · [공통 시스템 구조](../architecture.md) · [x86_64](x86_64.md)

**새 카드에는 `make aarch64-sd`로 만든 전체 이미지를 사용하세요.**
펌웨어는 FAT32의 커널을 물리 주소 `0x80000`에 적재하고, 커널은 ext2에서
로그인을 시작합니다. `build64/aarch64-boot/`만 복사하면 부팅 화면까지는
나올 수 있지만 UNIX 프로그램과 계정 파일이 빠집니다.

셸 명령은 저장소 루트에서 실행합니다. 커널 소스의 짧은 경로는
`64bit/src64/` 기준이며, 빌드·앱·도구 경로는 저장소 루트 기준입니다.

- [준비물](#준비물)
- [빌드](#빌드)
- [SD 카드 준비와 부팅](#sd-카드-준비와-부팅)
- [시스템 종료](#시스템-종료)
- [시스템 구조](#시스템-구조)
- [검증과 문제 해결](#검증과-문제-해결)

## 준비물

* Raspberry Pi 5, microSD 카드, HDMI 디스플레이
* 부팅 전에 연결한 USB 키보드, 마우스
* `aarch64-none-elf-gcc`, `aarch64-none-elf-g++`, `aarch64-none-elf-ld`,
  `aarch64-none-elf-objcopy`, `aarch64-none-elf-nm`
* GNU Make 4.3 이상, Python 3.12 이상, 호스트 C 컴파일러, curl, patch,
  Meson, Ninja, e2fsprogs(`mke2fs`, `debugfs`, `e2fsck`)
* `third_party/micropython`과 `third_party/lwip` 서브모듈

처음 clone한 저장소라면 서브모듈부터 준비합니다.

```bash
git submodule update --init --recursive
```

## 빌드

### 새 카드용 전체 이미지

```bash
make aarch64-sd
```

기본 산출물 `img64/pi5-nano-busybox.img`는 MBR과 두 파티션을 포함한 97 MiB
디스크 이미지입니다. 첫 파티션은 부트 파일을 담은 64 MiB FAT32이고, 두 번째는
32 MiB ext2입니다. 나노와 BusyBox를 모두 끄면 `img64/pi5.img`가 됩니다.
`img64/aarch64-qemu*.img`에는 Pi 펌웨어가 읽을 커널이 없습니다.

### 부트 파일과 루트 파티션을 따로 빌드하기

기존 카드의 커널만 교체하거나 파티션을 직접 구성할 때 아래 명령을 실행합니다.

```bash
make aarch64
```

빌드가 끝나면 다음 세 산출물이 생깁니다.

* `build64/aarch64/kernel_2712.img`: Raspberry Pi 펌웨어가 적재하는 커널 이미지
* `build64/aarch64-boot/`: SD 카드 부트 파티션에 복사할 완성 파일 묶음
* `build64/aarch64/root-nano-busybox.ext2`에 담긴 32 MiB UNIX 루트 파티션

부트 파일에는 `config.txt`, 커널, 한글 글꼴과 예제 스크립트가 포함됩니다.
ext2에는 `/bin/init`, `/bin/login`, `/bin/sh`, 나노, BusyBox ash, 파이썬, 머꼬와 계정 설정이 있습니다.
`make aarch64-stage`는 부트 파일을 다시 모으고 필요하면 루트 이미지도 갱신합니다.
`make clean-a64`는 부트 파일과 루트 이미지를 포함한 AArch64 산출물을 지웁니다.

[mlibc](../../64bit/unix64/mlibc/README.md)와 [BusyBox](../../64bit/unix64/busybox/README.md)는
첫 빌드에서 자동으로 준비합니다. `UNIX64_NANO=0`이면 `root-busybox.ext2`,
`UNIX64_BUSYBOX=0`이면 `root-nano.ext2`, 둘 다 0이면 `root.ext2`를 만듭니다.
SD 카드의 두 번째 파티션에 설치할 때도 선택한 이름을 사용합니다. 부트 파일 경로는 같습니다.

staging은 같은 파일시스템의 임시 디렉터리에 복사하고 파일 목록과 SHA-256을
검증한 뒤 공개합니다. 기존 staging을 갱신할 때는 Linux libc의 `renameat2`
및 파일시스템의 `RENAME_EXCHANGE` 지원이 필요합니다. 지원하지 않거나 교체가
실패하면 기존 디렉터리를 보존하고 오류로 종료합니다. 기존 staging을 먼저
삭제하는 대체 경로는 사용하지 않습니다. 이는 로컬 빌드 산출물의 경로 교체이며,
SD 카드 복사나 전원 차단 시의 저장장치 내구성을 보장하지는 않습니다.
교체 후 이전 임시 디렉터리 정리가 실패하면 새 결과는 유지하고 남은 경로를
stderr에 알립니다.

기본 경로에서 크로스 툴체인을 찾지 못하면 도구 경로를 지정할 수 있습니다.

```bash
make aarch64 \
  A64_CC=/path/to/aarch64-none-elf-gcc \
  A64_LD=/path/to/aarch64-none-elf-ld \
  A64_OBJCOPY=/path/to/aarch64-none-elf-objcopy \
  A64_NM=/path/to/aarch64-none-elf-nm
```

## SD 카드 준비와 부팅

### 전체 이미지로 새 카드 만들기

**전체 이미지를 기록하면 대상 카드의 기존 파티션과 파일이 사라집니다.**
계정과 홈 디렉터리를 보존하려면 아래 개별 설치 절차로 부트 파일만 갱신하세요.

1. `lsblk -o NAME,SIZE,TYPE,FSTYPE,MOUNTPOINTS,MODEL`로 전용 카드의 장치와
   용량을 확인하고 마운트된 파티션을 모두 해제합니다.
2. 디스크 이미지 기록 도구에서 `img64/pi5-nano-busybox.img`를 열어 카드
   **전체 장치**에 기록하고 검증합니다. `kernel_2712.img`와 `root*.ext2`는
   각각 커널과 파티션 파일이므로 전체 장치에 쓰면 안 됩니다.
3. 안전하게 꺼내 아래 4단계부터 진행합니다.

### 파티션별로 설치하기

먼저 호스트에서 루트 이미지와 부트 파일을 확인합니다. 아래 예시는 기본 빌드입니다.
`debugfs`의 각 결과에서 실행 파일의 유형과 권한을 확인합니다.

```bash
ls build64/aarch64-boot/
e2fsck -fn build64/aarch64/root-nano-busybox.ext2
for program in init login sh ash nano 나노 python mowkow; do
    debugfs -R "stat /bin/$program" build64/aarch64/root-nano-busybox.ext2
done
lsblk -o NAME,SIZE,TYPE,FSTYPE,MOUNTPOINTS,MODEL
```

1. 전용 SD 카드를 준비하고 장치 이름과 용량을 확인합니다. 파티션을 새로 만들거나
   이미지를 기록하면 기존 데이터가 지워지므로 필요한 파일은 먼저 백업합니다.
   MBR의 첫 파티션은 FAT32 LBA(`0x0c`), 두 번째는 32 MiB Linux(`0x83`)로 만듭니다.
2. 첫 파티션을 마운트합니다. 새로 만든 빈 파티션이라면 먼저 FAT32로 포맷합니다.
   마운트 경로를 실제 경로로 바꿔 부트 파일을 파티션 루트에 복사합니다.

   ```bash
   cp -R build64/aarch64-boot/. /path/to/mounted-boot-partition/
   sync
   ```

3. 파티션 마운트를 해제합니다. **두 번째 파티션에만** 선택한 `root*.ext2`를
   디스크 이미지 기록 도구로 씁니다. 이 파일에 이미 파일시스템이 들어 있습니다.
   커널만 갱신할 때는 이 단계를 건너뛰면 계정과 홈 디렉터리를 보존할 수 있습니다.
4. 쓰기가 완료되면 SD 카드를 안전하게 꺼내 Pi 5에 넣습니다. HDMI와 USB 키보드,
   마우스를 먼저 연결한 뒤 전원을 켭니다.
5. `M6 keyboard test: press and release one letter key`가 보이면
   영문자 키 하나를 눌렀다 놓습니다. 누르기와 떼기를 각각 최대 30초 기다립니다.
   이 키 입력은 부팅 검사에서 소비합니다. 시간 초과로 키보드가 제외되면
   연결을 확인하고 재부팅합니다.

Pi 5의 부트 펌웨어는 EEPROM에 있으므로 `bootcode.bin`, `start.elf`, UEFI 파일은 필요하지 않습니다. 저장소의 `config.txt`는 `kernel_2712.img`를 `0x80000`에 적재하고, RP1 USB를 위해 PCIe 링크를 유지하도록 설정되어 있습니다.

정상 부팅하면 녹색 ACT LED가 0.5초 간격으로 점멸하고 콘솔에 로그인 화면이나
새 이미지의 `~ $` 프롬프트가 표시됩니다. [계정과 명령어](../../README.md#명령어)에 따라
`위치`, `목록 /boot`, `머꼬 /boot/hello.mk`로 홈과 예제 파일을 확인합니다.

화면이 나오지 않으면 먼저 다음을 확인합니다.

* `config.txt`와 `kernel_2712.img`가 하위 디렉터리가 아닌 FAT32 루트에 있는지
* staging의 `H04.FNT`와 스크립트를 복사했는지
* 두 번째 파티션의 ext2 루트에 AArch64용 `/bin/init`, `/bin/login`, `/bin/sh`가 있는지
* USB 키보드를 전원을 넣기 전에 연결했는지
* ACT LED가 일정한 heartbeat 대신 반복적인 panic 점멸 패턴을 보이는지

## 시스템 종료

root 셸에서 `시스템종료` 또는 `shutdown`을 입력합니다. 나노 등에서 편집 중인
내용은 먼저 저장하세요. 커널은 공유 매핑과 ext2를 정리하고 FAT32 캐시를 비웁니다.
SD CMD13으로 카드가 READY_FOR_DATA 및 TRANSFER 상태인지 확인한 뒤 새 쓰기를 차단합니다.
오류나 시간 초과가 있으면 종료를 취소하며, 전원을 분리해도 된다고 표시하지 않습니다.

그 뒤 IRQ를 끄고 PSCI SYSTEM_OFF(`0x84000008`, `smc #0`)를 호출합니다.
SMC 경로는 [Pi 5의 BCM2712 장치 트리](https://github.com/raspberrypi/linux/blob/rpi-6.12.y/arch/arm64/boot/dts/broadcom/bcm2712.dtsi)에
명시된 펌웨어 인터페이스를 사용합니다. 실제 대기 전력과 전원 상태는
[EEPROM의 POWER_OFF_ON_HALT 설정](https://www.raspberrypi.com/documentation/computers/raspberry-pi.html#POWER_OFF_ON_HALT)에
따릅니다. 펌웨어 호출이 돌아오면 CPU를 안전하게 정지하고 전원을 분리해도 된다고 표시합니다.

호스트 테스트와 cross-build는 SD 카드·PMIC의 실기 동작을 보증하지 않습니다.
보드에서 파일 저장 → 종료 → 전원 재인가 → 파일 재확인 및 전원/LED 상태를 확인해야 합니다.

## 시스템 구조

### 부트 시퀀스

Pi 5는 펌웨어에서 바로 진입합니다.

```
Pi 5 펌웨어 → kernel_2712.img (물리 0x80000)
  └ arch/aarch64/boot64.S: 보조 코어 대기, 필요 시 EL2 → EL1, BSS 초기화
    └ aarch64_main: MMU 설정, TTBR1 high-half로 전환
      └ aarch64_high_main (arch/aarch64/board64.c)
        └ Mailbox framebuffer → 예외/GIC → 메모리·스케줄러·Generic Timer
          └ SDHCI → FAT32·ext2·tmpfs·devfs → 루프백 → 글꼴
            └ PCIe/RP1·xHCI/USB HID → GUI·콘솔 → /bin/init
              └ 입력 폴링·이벤트 처리·닫힌 콘솔 회수·ACT LED heartbeat
```

보드 부팅과 입력 루프는 `board64.c`, GIO/ACT LED와 panic 점멸은
`gioaon64.c`, 자체 시험은 `boot_smoke64.c`가 담당합니다. IRQ/halt와
부팅용 카운터 접근은 `platform64.c`, 모듈 간 선언은
`include/arch/aarch64_boot64.h`에 있습니다. GUI·콘솔과 글꼴 수명은 보드
초기화가 소유하며 시험은 기존 초기화 단계에서 호출합니다.

`xhci64.c`는 controller 선택·MMIO·context·ring·DMA 버퍼를 소유하고,
`usb_xhci64.c`는 USB 요청·descriptor/HID 정책을 담당합니다. descriptor와
report 해독은 기존 `usbhid64.c`가 맡습니다. 공개 선언은
`include/arch/xhci64.h`와 `include/arch/usb_xhci64.h`에서 포함합니다.
비공개 전송 경계는 완료된 바이트를 복사하며 DMA 버퍼 포인터를 넘기지 않습니다.
보드의 단일 poller가 controller 선택부터 전송 완료까지 직렬화합니다.

xHCI가 사용하는 offset은 DWC3의 32-KiB xHCI register 영역 안에서 검사합니다
([Pi Linux의 DWC3 영역 정의](https://github.com/raspberrypi/linux/blob/rpi-6.12.y/drivers/usb/dwc3/core.h)).
capability chain은 최대 64개 header를 순회하며, 포트 일치 후에도 나머지
chain과 Supported Protocol의 PSI 길이를 검사합니다. context 크기와 completion
형식의 기준은 [xHCI 1.22 규격](https://www.intel.com/content/dam/www/public/us/en/documents/technical-specifications/extensible-host-controler-interface-usb-xhci.pdf)의
6.2 및 7.2절입니다. 초기화 때 기록한 32/64바이트 context 크기가 변경되면
전송을 거부하며, ring index·cycle·Link TRB와 제출한 TRB의 정렬·소속을
확인합니다. command/EP0 큐는 소진 시 오류를 반환하고 interrupt/event ring만
cycle을 바꾸며 순환합니다. 잘못된 completion은 입력 데이터를 복사하지 않고
대기 중인 interrupt 버퍼의 소유권을 유지합니다.

USB configuration은 알려진 descriptor의 최소 길이, HID의 subordinate 목록,
interface·endpoint 수와 alternate zero의 endpoint 중복을 검사합니다.
전체 configuration을 받으면 앞서 읽은 9-byte header와도 대조합니다.
HID 구조의 기준은 [HID 1.11의 6.2.1절](https://www.usb.org/sites/default/files/documents/hid1_11.pdf)입니다.
거부한 장치는 해당 root port만 격리하고 연관된 slot을 Disable Slot으로
회수합니다. PORTSC PED와 slot 회수의 기준은 위 xHCI 규격의 5.4.8 및
4.6.4절입니다. 회수 실패 시 DMA 버퍼를 재사용하지 않고 소유권을 유지합니다.
성공한 경우에는 root port 수 이내에서 다음 포트를 탐색합니다. controller당
하나의 장치를 처리하는 기존 버퍼 구조는 유지하며, 두 controller 중 실제
키보드 controller를 보존하고 반대쪽에서 마우스를 초기화합니다. 자동 hotplug나
여러 장치의 동시 구동을 추가한 것은 아닙니다.

mailbox는 channel 8의 16바이트 정렬 요청을 받아 별도 4KiB DMA 버퍼에
복사합니다. 버퍼 크기·tag 경계·응답 bit와 요청의 tag 배치를 검사한 뒤에만
호출자에게 응답을 복사합니다. timeout 뒤에도 firmware가 버퍼를 소유하므로
일치하는 늦은 응답을 회수하기 전에는 다음 요청에 재사용하지 않습니다.
광고된 응답 길이가 용량보다 커도 잘린 응답을 허용하는
[펌웨어 mailbox 규약](https://github.com/raspberrypi/firmware/wiki/Mailbox-property-interface)을
유지하며, 실제 framebuffer 필드의 최소 길이 검사는 framebuffer가 담당합니다.

RP1 BAR1은 이 포트가 지원하는 32비트 non-prefetchable 4MiB 영역인지와
root bridge memory base/limit 안에 전체가 포함되는지를 검사합니다.
[RP1 주소 맵](https://datasheets.raspberrypi.com/rp1/rp1-peripherals.pdf)의
2.3.1절을 기준으로 변환하며, I/O·64비트·예약 타입을 주소로 마스킹하지
않습니다. outbound/inbound window 설정은 readback 실패 시 이전 값으로
복구합니다. RP1 DMA 주소는 첫 1GiB RAM 안의 정렬된 버퍼 범위를 확인한 뒤
PCI alias를 더합니다. xHCI의 정적 전체 DMA state도 초기화 전에 검사하며,
64바이트 report 버퍼를 독립적으로 유지할 수 없는 cache line 크기는 거부합니다.

하드웨어 대기와 settling delay는 `include/arch/poll_deadline64.h`의 공통
counter helper를 사용합니다. fractional tick은 올림하고 주파수·곱셈 overflow와
반 counter 범위를 검사하며, unsigned elapsed 비교로 counter wrap을 처리합니다.
장치 응답은 각 단계 1초, USB 포트 연결은 3초, 부팅 키 누름/해제 시험은 각각
30초입니다. SD ACMD41의 준비 대기는 별도 1초 deadline을 적용하며, 내부 SD 명령도
각 단계 timeout으로 제한합니다. 복구 중 full reset에 도달한 카드는 재탐색해야 합니다.

실패하면 `[poll] 장치 단계 레지스터@주소 value=값 error=오류` 형식으로 출력하고
최근 32개 진단을 `poll64.c`의 IRQ-save ring에 보관합니다. W1C·reset·PCIe rollback
전에 상태를 기록합니다. 주소는 CPU 가상 주소이고 0은 counter/소프트웨어 상태를
뜻합니다. `aarch64_poll_snapshot64()`는 보관 중인 기록을 오래된 순서로 복사하며
덮어쓴 개수도 반환합니다. 화면 초기화 전 mailbox 실패는 메모리 기록과 기존
LED 진단으로 확인할 수 있습니다. ring은 재부팅 시 사라지고, 화면 출력은 기존
debug sink의 가시 영역 한계를 따릅니다. heartbeat 주파수 검증 실패의 panic
점멸 코드는 44입니다. panic 표시·보조 코어 대기·태스크 idle·실시간 이벤트 루프는
의도적으로 계속 실행되며 장치 준비 polling과 구분합니다.

### 메모리와 태스크

Pi 5 커널은 물리 `0x80000`에 적재되고 `ARCH64_KERNEL_VA_BASE`
(`0xffffff8000000000`)를 더한 high-half 주소에서 실행됩니다. 일반 메모리 풀도
high-half 주소로 관리하며, UNIX 앱은 공용 `unix64.ld`의 낮은 가상 주소를 씁니다.

MMU는 4KiB 페이지를 사용합니다. 부팅 중 저주소 bootstrap 매핑에서 TTBR1의
high-half 커널로 전환한 뒤 TTBR0를 사용자 매핑용으로 사용합니다. 콘솔 창은 최대 4개이고,
사용자 주소 공간은 공용 `USER_SPACE_LIMIT64`에 따라 최대 24개입니다.
각 주소 공간이 TTBR0 루트와 이미지·힙·스택 메모리를 소유하고,
공용 TTBR1은 supervisor 전용으로 유지합니다. 사용자 매핑은 범위와 필요한 L3 테이블 수를
먼저 확인하며, 테이블 부족 시 기존 매핑을 보존합니다. cache maintenance는
CTR_EL0에서 D/I line 크기를 각각 읽고 끝 주소·정렬 overflow를 검사합니다.

`arch/aarch64/sched64.c`는 Generic Timer IRQ의 예외 복귀 프레임을 바꾸어
태스크를 전환합니다. 공용 `mtask64.c`의 run queue·sleep/wake 정책을 사용하고,
아키텍처별 저장 프레임에 SP_EL0·일반 레지스터·FP/SIMD·FPCR/FPSR를 보존하며,
태스크별 thread pointer와 TTBR0도 함께 전환합니다. 블로킹 SVC는
스레드별 64 KiB EL1 진입 스택에서 재개합니다. 사용자 페이지는 R/RW/RX로 제한하고
스택 양쪽 guard, 코드 쓰기 금지, 힙·스택 실행 금지를 적용합니다.

### 사용자 모드와 syscall

`arch/aarch64/user64.S`가 EL0 진입·EL1 복귀를 처리합니다. SVC 경계에서 인자를
공용 syscall 프레임으로 변환해 `syscall_handler64`에 전달합니다.
EL0 예외는 시그널 처리기로 전달하거나 해당 프로세스를 종료합니다. EL1 예외는 panic으로 처리합니다.

| syscall ABI | 값 |
|-|-|
| 진입 | `svc #0` |
| 번호 | `x8` |
| 인자 1~6 | `x0`~`x5` |
| 반환값 | `x0` (오류는 음수) |
| ELF machine | `EM_AARCH64` |

번호와 각 연산의 의미는 [공통 syscall 계약](../architecture.md#프로세스와-syscall)을 따릅니다.

### 화면과 입력

Mailbox property channel로 32bpp 프레임버퍼를 얻고, 공용 8bpp 시트의
팔레트 인덱스를 `framebuffer64.c`에서 펌웨어가 반환한 RGB/BGR 순서로 변환합니다.
갱신 행의 D-cache를
정리한 뒤 가시성 barrier를 수행합니다.

GIC와 100Hz Generic Timer를 사용합니다. USB는 PCIe → RP1 → xHCI → HID 경로로
연결하며, 부팅 전에 연결한 키보드·마우스를 대상으로 합니다. 메인 루프는 HID를
폴링하여 키를 포커스 콘솔 큐에 넣고 마우스 보고서를 GUI에 전달합니다.

### 네트워크와 시계

`board64.c`는 `net64_init(NULL)`로 lwIP를 시작합니다. 로컬 스트림 소켓과
IPv4 루프백을 사용할 수 있습니다. Pi 5의 유선 LAN·Wi-Fi와 RTC 드라이버는
구현되지 않아 외부 통신을 사용할 수 없으며 벽시계는 1970년부터 시작합니다.

### 저장 장치와 앱 파일

`arch/aarch64/sdhci64.c`가 SD 카드 I/O를 제공하고, `block64.c`가 MBR의
파티션 offset을 적용합니다. FAT32는 `/boot`, ext2는 `/`에 연결합니다.
펌웨어가 FAT32의 `kernel_2712.img`를 적재합니다. 커널은 ext2의 `/bin/init`을
시작합니다. FAT32만 있으면 UNIX 로그인을 시작할 수 없습니다.
부트 파일 목록은 `64bit/mk/aarch64.mk`, 두 플랫폼의 루트 파일 목록은
`64bit/mk/unix64.mk`에서 관리합니다.

## 검증과 문제 해결

크로스 빌드 통과는 실제 보드 검증을 대신하지 않습니다. SDHCI·PCIe/RP1·xHCI·
Mailbox·MMU·cache·IRQ·타이머 변경은 관련 Pi 5 실기기 검증이 필요합니다.

### 펌웨어 화면에서 파티션을 열지 못할 때

`Failed to open partition`이 반복되고 머꼬 OS 화면이 나타나지 않으면
전원을 끈 뒤 본체 microSD 슬롯에 카드를 다시 꽂고 USB 저장장치를 분리합니다.
[Pi 5 커널](../../64bit/src64/arch/aarch64/board64.c)은 SDHCI에서 루트 디스크를
찾으므로 USB 리더기에 꽂은 카드는 사용할 수 없습니다.

[부트로더 진단 화면](https://www.raspberrypi.com/documentation/computers/raspberry-pi.html#boot-diagnostics)의
`SD (01) order f4` 다음에 `USB-MSD (04) order f`가 보이면
[부팅 순서](https://www.raspberrypi.com/documentation/computers/raspberry-pi.html#BOOT_ORDER)는
SD → USB 저장장치 → 반복입니다. SD 모드 표시는 카드 인식 성공을 보장하지
않습니다. 전원을 넣는 순간부터 화면을 촬영해
**SD를 시도하는 구간**에서 아래 항목을 확인합니다.

| 확인 항목 | 판단과 다음 단계 |
| --- | --- |
| `SD` | 카드가 감지되지 않으면 장착 상태와 다른 정상 카드의 인식 여부를 확인합니다. |
| `part` | 전체 이미지의 첫 두 항목은 유형과 시작 LBA를 16진수로 표기하면 `0x0c:00000800`, `0x83:00020800`입니다. 직접 파티션을 만든 카드의 LBA는 다를 수 있습니다. |
| `Trying partition: 1` | 바로 뒤의 첫 오류를 기록합니다. 두 번째 파티션은 ext2이고 나머지는 비어 있으므로 뒤쪽 파티션 탐색 실패만으로 원인을 알 수 없습니다. |

카드를 PC에서 열어 첫 파티션 최상위의 `config.txt`, `kernel_2712.img`, `H04.FNT`를
확인합니다. 기존 전체 이미지의 볼륨 이름은 `MOWKOW64`입니다. 운영체제가 두 번째
파티션의 포맷을 제안하면 취소합니다. 재기록이 필요하면 새 카드에 전체 이미지를
선택하고 [Imager 검증](https://www.raspberrypi.com/documentation/computers/imager.html)까지 마칩니다.

### 커널 진입 후 진단

- 첫 화면이 나오면 마지막 단계와 `DEGRADED` 메시지를 확인합니다. SDHCI 초기화
  실패는 ACT LED 6회, FAT32 초기화 실패는 7회, `H04.FNT` 적재 실패는 10회입니다.
- `ext2 not mounted, FAT is /`가 보이면 두 번째 파티션 형식, 기록한 이미지와
  `/bin/init`을 확인합니다. 콘솔에 `리눅스 파티션(0x83)이 없습니다`가
  표시되면 MBR 파티션 유형과 범위를 확인합니다. `ext2 루트를 열 수 없습니다`가
  표시되면 두 번째 파티션을 마운트 해제하고 `e2fsck -fn`으로 검사합니다.
  FAT에 ext2 파일을 복사하는 것만으로는 마운트되지 않습니다. 카드 구성을 바꾼 뒤에는
  다시 부팅하세요. 키를 눌러 로그인만 재시도해도 파티션을 다시 읽지는 않습니다.
- 파일 보존 확인에는 root 셸에서 `출력 한글 > ~/확인`을 실행하고 `시스템종료`한 뒤
  재부팅해 `읽기 ~/확인`을 사용합니다. 비정상 종료 후 읽기 전용으로 열렸다면
  호스트에서 마운트를 해제한 두 번째 파티션을 검사합니다.
- [보드 bring-up·panic code·실기 검증 기록](../../64bit/board/pi5/README.md)은
  당시 단계별 동작을 기록한 자료입니다. 현재 빌드·복사 절차는 이 문서를 따릅니다.
- 하드웨어 결과는 날짜, 소스 commit, 보드·주변기기 구성, pass/fail 항목을 함께 기록합니다.

`config.txt`에서 `armstub=`을 지정하지 않으면 펌웨어 내장 stub을 사용합니다.
따라서 `armstub8-2712.bin` 파일이 없어도 되며, 펌웨어의 해당 파일 탐색 로그만으로
부팅 실패를 판정하지 않습니다.

커널 진입 후 첫 화면이 나오기 전 ACT LED가 150ms 간격으로 점멸하고 1.2초 쉬는
패턴을 반복하면 다음 framebuffer 진단 코드를 확인합니다. 펌웨어 자체 LED 코드와는
별개이며, 화면이 나온 뒤의 동일 횟수는 다른 부팅 단계의 실패를 뜻할 수 있습니다.

| 점멸 횟수 | 첫 화면 이전 실패 조건 |
|-|-|
| 2 | mailbox 전송 실패 또는 timeout |
| 3 | 전체 응답 크기·상태 또는 끝 태그 오류 |
| 4 | 태그 ID·버퍼 크기·응답 비트 또는 필요한 응답 길이 오류 |
| 5 | RGB/BGR 이외의 알 수 없는 색상 순서 |
| 6 | framebuffer 주소 정렬 또는 첫 1GiB 매핑 범위 오류 |
| 7 | pitch·가시 영역·버퍼 용량 등 공용 framebuffer 검증 실패 |
| 8 | 32bpp 이외의 색 깊이 |
| 9 | 해상도 0 또는 BOOTINFO64 해상도·pitch 필드 범위 초과 |
| 10 | 가상 framebuffer가 실제 화면보다 작음 |
| 11 | 가상 화면 offset이 0이 아님 |
| 12 | framebuffer 할당 크기 0 |

### 이전 이미지의 화면 복구 기록

2026-10-23: 리팩토링 후 첫 화면 없이 LED 3회 점멸한다는 실기기 보고가 있습니다.
기존 코드는 모든 framebuffer 응답 검증 실패를 3회로 표시했습니다. 응답 길이가
버퍼보다 커질 수 있는 mailbox 규약을 반영하고 위 진단 코드를 추가했습니다.
이 단계에서는 거부된 필드를 확인하지 못해 후속 진단 이미지를 준비했습니다.

2026-10-24: 위 진단 이미지에서 첫 화면 이전 LED 5회 점멸이 보고되었습니다.
이 이미지의 5회 코드는 여러 값 검사를 묶고 있어 RGB/BGR 중 어느 조건인지
확정할 수 없습니다. 유효한 BGR 응답도 조기 화면과 GUI에서 처리하도록 수정하고,
나머지 값 검사도 위 표처럼 분리했습니다. BOOTINFO64의 24바이트 배치를 유지하며
framebuffer_type 상위 비트로 BGR을 전달합니다.

2026-10-24: BGR 처리 수정 이미지를 적용한 뒤 사용자가 Pi 5에서 화면 표시 복구를
확인했습니다. RGB만 허용한 응답 검사가 유효한 BGR 응답을 거부한 회귀로 판단합니다.
원시 mailbox 응답 덤프를 수집한 것은 아니며, 기존 5회 점멸과 BGR 지원 변경 후의
복구 결과에 근거합니다. 응답 길이 검사 수정만 적용한 이미지에서는 5회 점멸이
계속되었으므로, 그 수정만으로 부팅 문제가 해결된 것은 아닙니다.

검증 이미지와 범위:

- 소스: `f55fb96` 기반 미커밋 framebuffer 수정 작업 트리.
- 이미지 SHA-256:
  `fac555e80d8280747a6beb24dbead7fb4a14c21e0922373918c77bf7c89f7721`.
- 보드/구성: Raspberry Pi 5, SD 부팅, staging과 동일한 `config.txt` 및
  `kernel_2712.img`, 외부 `armstub8-2712.bin` 없음. RAM 용량, 펌웨어 버전,
  모니터와 주변기기 상세는 기록되지 않았습니다.
- PASS: 수정 이미지에서 화면 표시 복구(사용자 실기기 확인).
- PASS: `make clean64` 후 `make check64` — 스타일 검사, 호스트 테스트 57개,
  x86_64/AArch64 빌드 및 boot staging. 호스트에서 RGB/BGR 채널 변환,
  owner mask, 잘못된 형식 거부와 조기 화면 색상 변환을 확인했습니다.
- 미검증: 실제 화면 색상 정확도, GUI/입력 전체 동작, SD 쓰기·재부팅 persistence,
  앱·nano·MicroPython·머꼬, 장시간 동작. 이번 수정의 QEMU 실행 검증도 미수행입니다.

이후 2026년 10월의 사용자 보고로 당시 리팩터링 G와 H의 실기 검증을 마쳤습니다.
여기에는 xHCI·USB 분리, 장치 격리, mailbox·PCIe·MMU·캐시와 시간 제한 진단이
포함됩니다. 이 기록은 UNIX 로그인과 ext2 루트 도입 전 이미지에 해당합니다.

### Q7 실기 기록

2026-12-31 사용자 보고에 따르면 Raspberry Pi 5는 부팅에 성공했으나 로그인에
실패했습니다. 사용한 파일은 `build64/aarch64-boot/`의 이미지입니다. 설치 당시
커밋, SD 카드의 파티션 구성, 주변기기와 정확한 오류 문구는 확인되지 않았습니다.
부트 파일만 설치해도 같은 증상이 생길 수 있습니다. 실제 카드의 원인은 미확정입니다.

| 항목 | 기존 로그인 실패 보고 | Imager 사용 후 보고 |
| --- | --- | --- |
| 부팅 | 성공 보고 | 펌웨어 단계에서 실패 |
| 로그인 | 실패 보고 | 미진입 |
| 화면·타이머·USB 키보드와 마우스 | 상세 미확인 | 커널 미진입 |
| 셸·SD 저장·종료·재부팅 후 읽기 | 미확인 | 미진입 |

`7ad3585`에서 파티션 누락과 ext2 마운트 실패를 구분하는 콘솔 안내를,
`d53f172`에서 전체 카드 이미지 빌드를 추가했습니다. `3989225` 기준 호스트에서
FAT의 19개 파일과 부트 파일 원본, 두 번째 파티션과 루트 이미지 전체를 대조했습니다.
`e2fsck -fn`을 통과했고 `/bin/init`, `/bin/login`, `/bin/sh`가 AArch64 실행 파일임을
확인했습니다. 전체 이미지의 복사본으로 [virt 로그인 검사](aarch64-qemu.md#q7-통합-회귀)를
통과했습니다. 이 검사는 virt 커널과 VirtIO를 사용합니다.

같은 날 Pi 5 본체 microSD 슬롯에 Imager로 기록한 카드를 넣고 부팅했을 때
`Failed to open partition`이 1~5번에 걸쳐 표시됐다는 추가 보고가 있었습니다.
`SD (01) order f4`와 `USB-MSD (04) order f`가 모두 보였습니다.
기록한 파일명, SD 감지 상태, SD 시도 당시의 MBR 및 첫 오류는 미확인입니다.

새 커널의 스케줄링과 스크롤 변경을 확인하려면 로그인 직후 `목록 /bin`을 실행한 뒤
같은 명령을 반복하세요. Enter부터 첫 출력과 프롬프트 복귀까지 걸리는 시간을
각각 기록하고 [virt 측정 결과](aarch64-qemu.md#ls-응답-시간)와 Pi 5 측정값을 구분하세요.

다음 실기 검사에서는 날짜와 커밋, 보드·카드·화면·USB 구성을 기록하고 부팅 키 검사,
ACT 점멸, `~ $` 표시와 `위치` 결과를 확인하세요. 마우스로 창을 전환하고,
한글 파일을 저장한 뒤 정상 종료와 재부팅 후 읽기를 확인합니다. 실패하면
콘솔의 첫 오류와 부팅 중 `M4a` 메시지, 파티션 유형과 크기를 함께 기록하세요.

### 쓰기 시험용 빌드

기본 부팅에서는 FAT32 쓰기 시험을 하지 않습니다. 폐기 가능한 SD 카드에서만
아래 별도 빌드 경로의 부트 파일과 루트 이미지를 사용합니다.

```bash
make aarch64 BOOT_TEST64=1 BUILD64_DIR=build64/boot-test
```

이 구성은 `build64/boot-test/aarch64-boot/`와 `build64/boot-test/aarch64/root-nano-busybox.ext2`를
만듭니다. 시험 커널은 부팅 중 파일을 만들거나 갱신합니다. 일반 부팅으로 돌아가려면
기본 빌드의 부트 파일을 다시 설치하세요.
