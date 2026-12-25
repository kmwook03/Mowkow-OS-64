# 머꼬 실행 환경

한 번 실행할 때마다 사용자 MicroPython 프로세스가 새 환경을 만든다.
같은 REPL에서 입력한 정의는 다음 줄에서도 보인다. 다른 창이나 다시 시작한
REPL에서는 기본 라이브러리만 읽은 상태로 시작한다.

## 세션 시작과 종료

```mermaid
sequenceDiagram
    autonumber
    participant S as UNIX 셸
    participant L as 머꼬 실행기
    participant P as 사용자 MicroPython
    participant K as 커널
    participant M as mowkow.py

    S->>L: fork 후 /bin/머꼬 또는 /bin/mowkow 실행
    L->>P: execve로 /bin/python 실행
    P->>K: 프로세스 전용 GC 힙 4 MiB 할당
    P->>P: 스택 기준점 설정, GC 및 VM 초기화
    P->>K: /lib/mowkow/mowkow.py와 모듈 읽기
    P->>M: main()
    M->>M: base_env()에서 내장 함수 등록, library_kor.scm 평가
    M->>M: mkenv()로 새 환경 생성
    alt 파일 인수가 있음
        M->>M: load_file(env, path)
    else 대화형 실행
        M->>M: eval_print_loop(env)
    end
    M-->>P: 실행 완료 또는 미처리 예외
    P->>K: 종료 상태 전달
    K-->>S: waitpid 결과 반환
    S->>K: 터미널 제어권 복구
```

실행기는 작업 디렉터리를 바꾸지 않는다. 기본 라이브러리는 `mowkow.py`와
같은 곳에 두고 사용자 파일은 현재 경로에서 찾는다. 기존 콘솔의 `머꼬` 명령은
FAT의 [py 실행기](../../64bit/app64/py/py.c)를 거친다. Pi 5는 FAT에
`PYTHON.ELF`와 모듈을 함께 둔다.

## 입력과 평가

```mermaid
sequenceDiagram
    participant M as mowkow.py
    participant R as _parse.py
    participant I as mowio.py
    participant U as UNIX 파일과 터미널
    participant E as _eval.py

    alt 파일 실행
        M->>R: YY_reader.readfile(path)
        R->>I: readfile(path)
        I->>U: open, read, close
        I-->>R: 파일 내용
    else REPL
        M->>R: YY_reader.read()
        R->>I: readline(prompt)
        I->>U: 표준 출력에 프롬프트 쓰기, 표준 입력 읽기
        U-->>I: 확정된 UTF-8 입력 또는 EOF
        I-->>R: 문자열 또는 EOFError
        Note over M,R: 빈 줄이나 EOF에서 종료
    end
    loop 표현식마다
        M->>R: next_token(), read_expr()
        opt REPL에서 열린 괄호가 남음
            R->>I: 이어쓰기 프롬프트로 다음 줄 읽기
        end
        R-->>M: 표현식
        M->>E: do_eval(expr, env)
        E-->>M: 값 또는 언어 오류
        M->>U: 결과 또는 진단 출력
    end
```

터미널은 조합 중인 한글을 화면에만 표시한다. 확정한 글자가 입력에 들어가며
파이프나 파일로 연결한 표준 입력도 같은 코드로 읽는다. Ctrl-C로 SIGINT를
받으면 VM이 다음 중단 검사에서 KeyboardInterrupt를 발생시킨다.

| 역할 | 구현 |
|---|---|
| UNIX 실행기 | [mowkow.c](../../64bit/unix64/bin/mowkow.c) |
| VM과 입출력 | [main.c](../../64bit/unix64/python/main.c), [files.c](../../64bit/unix64/python/files.c), [mowio.py](../../64bit/unix64/python/mowio.py) |
| 환경과 실행 | [mowkow.py](../../64bit/py64/머꼬/mowkow.py), [library_kor.scm](../../64bit/py64/머꼬/library_kor.scm) |
| 파싱과 평가 | [_parse.py](../../64bit/py64/머꼬/_parse.py), [_eval.py](../../64bit/py64/머꼬/_eval.py) |
| 호스트와 실행 결과 비교 | [mowkow_parity.py](../../64bit/tools/mowkow_parity.py) |
