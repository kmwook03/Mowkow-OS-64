# AArch64 QEMU virt 부팅 검사

`make test-a64-qemu-boot`는 디스크 없이 커널을 부팅해 EL1 진입, 장치 트리
판독, RAM 크기 검사와 MMU 전환을 확인합니다. 지금은 상위 주소에서 대기하는
단계까지 실행합니다. GUI, 로그인, 디스크 입출력과 게스트 종료는 아직 지원하지 않습니다.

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
QMP로 EL1h의 PC와 이미지의 WFI 명령을 대조한 뒤 호스트가 QEMU를 종료합니다.

## 실행 기록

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
