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
