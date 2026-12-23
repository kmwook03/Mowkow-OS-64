#ifndef MOWKOW64_SYSCALL64_H
#define MOWKOW64_SYSCALL64_H

#include <stdint.h>

#define SYS_EXIT   1
#define SYS_WRITE  2
#define SYS_READ   3
#define SYS_OPEN   4
#define SYS_CLOSE  5
#define SYS_SEEK   6
#define SYS_ALLOC  7
#define SYS_FREE   8
#define SYS_TICKS  9
#define SYS_TTY    10
#define SYS_FILE   11

#include <file_api64.h>

/* Read/write buffers are preflighted in their access direction before I/O.
 * Kernel snapshots preserve one backend call, EOF and partial counts. Invalid
 * legacy pointers or unavailable snapshot memory return -1. Checked SYS_FILE
 * reports -14/-12 respectively; a failed read publishes no copied prefix.
 * Zero sizes still require a non-NULL pointer in a declared range or at its end.
 */

/* SYS_OPEN accepts only these two bits; 0 opens an existing file for I/O.
   Names are copied into a FD64_NAME_MAX-byte kernel buffer including NUL and
   checked for well-formed UTF-8 before filesystem access. Bad input returns -1. */
#define O_CREAT 1
#define O_TRUNC 2

/*
 * SYS_TTY: 하나의 번호에 연산 코드를 실어 쓴다.
 * rdi = 연산, rsi 이후가 인자. AArch64에서는 x0 = 연산, x1 이후가 인자다.
 * 좌표와 사각형은 화면 안에 있어야 한다. 잘못된 요청은 -1을 반환하며
 * 화면을 수정하지 않는다. 유효한 시작점의 0 크기 지우기는 성공 no-op이다.
 */
#define TTY_MODE    0   /* rsi: 1이면 raw, 0이면 cooked */
#define TTY_READKEY 1   /* 키 이벤트 하나를 기다렸다가 묶어서 돌려준다 */
#define TTY_SIZE    2   /* 칸 단위 크기와 세대 값 */
#define TTY_MOVE    3   /* rsi=행, rdx=열 */
#define TTY_CLEAR   4   /* rsi=행, rdx=열, r10=행 수, r8=열 수 */
#define TTY_ATTR    5   /* rsi=글자색, rdx=배경색 (팔레트 인덱스) */
#define TTY_FLUSH   6   /* 모아 둔 갱신 영역을 화면에 올린다 */
#define TTY_CURSOR  7   /* rsi=표시 희망(0/1), rdx=폭(1/2칸); 오류 -22 */
#define TTY_INPUT_MODE 8 /* 호출자 콘솔의 모드/세대; 오류 -22 */

/* Raw caret uses the last TTY_MOVE, independently of subsequent output.
 * Raw entry defaults to visible/one cell; resize hides it until TTY_MOVE.
 * TTY_CURSOR changes visibility/width without moving it. Exit hides it until
 * cooked input resumes. INPUT_MODE is always nonnegative on success.
 */
#define TTY_INPUT_HANGUL(v) ((unsigned int) ((v) & 1U))
#define TTY_INPUT_GEN(v) ((unsigned int) (((v) >> 1) & 0xffffffffUL))

/*
 * TTY_SIZE의 반환값. 칸 너비는 8픽셀이라 한글 한 글자가 두 칸이다.
 * 세대 값이 지난번과 다르면 크기가 바뀌고 화면이 지워졌다는 뜻이다.
 */
#define TTY_SIZE_COLS(v) ((unsigned int) ((v) & 0xffff))
#define TTY_SIZE_ROWS(v) ((unsigned int) (((v) >> 16) & 0xffff))
#define TTY_SIZE_GEN(v)  ((unsigned int) (((v) >> 32) & 0xffffffffUL))

/*
 * TTY_READKEY가 돌려주는 값의 구성.
 * payload는 CHAR/PREEDIT면 유니코드 코드포인트, KEY면 keyboard64.h의
 * KEY64_* 값이다. PREEDIT의 payload 0은 조합 중이던 글자가 사라졌다는 뜻.
 */
#define TTY_KEY_PAYLOAD(v) ((unsigned int) ((v) & 0xffffffffUL))
#define TTY_KEY_KIND(v)    ((unsigned int) (((v) >> 32) & 0xff))
#define TTY_KEY_MODS(v)    ((unsigned int) (((v) >> 40) & 0xff))

#define TTY_KIND_CHAR    1   /* 완성된 문자 */
#define TTY_KIND_PREEDIT 2   /* 조합 중인 한글 음절 */
#define TTY_KIND_KEY     3   /* 화살표 등 문자가 아닌 키 */
#define TTY_KIND_RESIZE  4   /* 크기가 바뀌고 화면이 지워졌다. 다시 그려라. */

#define TTY_MOD_SHIFT 0x01
#define TTY_MOD_CTRL  0x02
#define TTY_MOD_ALT   0x04

struct INTERRUPT_FRAME64;
struct PROCESS64;
/* Task context, current v1 process only; may sleep during console/FAT I/O. */
int64_t unix_bridge_call64(struct PROCESS64 *process, uint64_t number,
	uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4,
	uint64_t a5);
/* Native entry action: 0 resume, 1 terminate, 2 new exec frame + reset user FP. */
uint64_t syscall_handler64(struct INTERRUPT_FRAME64 *frame);
/* x86 native entry, including the saved user FP image for fork. */
uint64_t syscall_entry64(struct INTERRUPT_FRAME64 *frame, const void *fp);

#endif
