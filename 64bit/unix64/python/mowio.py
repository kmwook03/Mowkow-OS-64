"""사용자 머꼬에서 쓰는 MicroPython 입출력 함수."""

import sys
import time

readline = input


def readfile(path: str) -> str:
    with open(path) as source:
        return source.read()


def argv():
    return sys.argv[1] if len(sys.argv) > 1 else None


def ticks() -> int:
    return time.ticks_ms() // 10


def input_mode() -> int:
    # UNIX 명령은 현재 자판과 관계없이 한글로 진단한다.
    return 1


def sqrt(value: float) -> float:
    if value < 0:
        raise ValueError("음수의 제곱근")
    return value ** 0.5
