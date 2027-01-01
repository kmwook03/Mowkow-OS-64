# AArch64 QEMU virt 부팅 검사

`make test-a64-qemu-boot`는 디스크 없이 커널을 부팅해 EL1 진입, 장치 트리
판독, RAM 크기 검사와 MMU 전환을 확인합니다. 1 GiB 구성에서는 타이머 인터럽트로
태스크를 교대하고 FP/SIMD 문맥 보존을 검사합니다. GUI, 로그인, 디스크 입출력과
게스트 종료는 아직 지원하지 않습니다.

## 실행

저장소 루트에서 실행합니다. GNU Make 4.3 이상, Python 3.12 이상,
`aarch64-none-elf-{gcc,ld,objcopy}`, `virt-8.2`를 지원하는
`qemu-system-aarch64`와 저장소의 lwIP 서브모듈이 필요합니다.

```sh
git submodule update --init third_party/lwip
make test-a64-qemu-boot
```

실행 파일 경로는 `A64_QEMU`로 지정할 수 있습니다. 검사는
`build64/aarch64-qemu/Image`만 빌드합니다. `make aarch64-qemu`는 Pi 5와
공유하는 ext2 이미지도 빌드합니다. 두 명령 모두 Pi 부트 파일을 설치하지 않습니다.

[검사 도구](../../64bit/tools/aarch64_boot64.py)는 QEMU 버전과 실제 실행 인자를
출력합니다. TCG에서 Cortex-A76 한 코어와 GICv2를 사용하고 ramfb, VirtIO
키보드와 마우스를 연결합니다. 각 부팅에서 PL011 출력을 최대 10초 기다립니다.
QMP로 EL1h의 PC를 읽어 정상 부팅에서는 상위 커널 주소를, 지원하지 않는 RAM
구성에서는 물리 주소의 WFI 명령을 확인합니다. 검사 후 호스트가 QEMU를 종료합니다.

## 실행 기록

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
