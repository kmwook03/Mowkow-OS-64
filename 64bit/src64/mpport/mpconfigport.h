#ifndef MOWKOW64_MPCONFIGPORT_H
#define MOWKOW64_MPCONFIGPORT_H

#include <stdint.h>

/* 머꼬 needs assignment expressions, slices, enumerate, f-strings and
 * character indexing for Hangul literals such as 0육ㄱ.
 */
#define MICROPY_CONFIG_ROM_LEVEL (MICROPY_CONFIG_ROM_LEVEL_CORE_FEATURES)
#define MICROPY_PY_BUILTINS_STR_UNICODE (1)
#define MICROPY_PY_FSTRINGS (1)
#define MICROPY_PY_FUNCTION_ATTRS (1)

#define MICROPY_ENABLE_COMPILER (1)
#define MICROPY_ENABLE_GC (1)
#define MICROPY_PY_GC (1)
#define MICROPY_HELPER_REPL (1)
#define MICROPY_STACK_CHECK (1)
#define MICROPY_STACK_CHECK_MARGIN (8192)
#define MICROPY_KBD_EXCEPTION (1)
#define MICROPY_HAL_HAS_VT100 (0)
#define MICROPY_READER_POSIX (0)
#define MICROPY_READER_VFS (0)
#define MICROPY_USE_INTERNAL_ERRNO (1)
#define MICROPY_PY_SYS_MODULES (0)
#define MICROPY_PY_SYS_EXIT (1)
#define MICROPY_PY_SYS_PATH (1)
#define MICROPY_PY_SYS_ARGV (1)
#define MICROPY_PY_SYS_STDFILES (1)
#define MICROPY_ENABLE_EXTERNAL_IMPORT (1)
#define MICROPY_PY_IO (1)
#define MICROPY_PY_BUILTINS_INPUT (1)
#define MICROPY_ENABLE_FINALISER (1)
#define MICROPY_ENABLE_SOURCE_LINE (1)
#define MICROPY_ERROR_REPORTING (MICROPY_ERROR_REPORTING_TERSE)

/* A signal handler cannot touch objects in a collection or allocation. */
void python_check_interrupt(void);
#define MICROPY_VM_HOOK_LOOP python_check_interrupt();

/* The SDK has a limited math shim and no alloca or full libm. */
#define MICROPY_NO_ALLOCA (1)
#define MICROPY_FLOAT_IMPL (MICROPY_FLOAT_IMPL_DOUBLE)
#define MICROPY_FLOAT_USE_NATIVE_FLT16 (0)
#define MICROPY_PY_BUILTINS_COMPLEX (0)
#define MICROPY_PY_MATH (0)
#define MICROPY_HW_BOARD_NAME "머꼬 OS"
#if defined(__aarch64__)
/* Keep formatting in hardware double, avoiding binary128 compiler helpers. */
#define MICROPY_FLOAT_FORMAT_IMPL (MICROPY_FLOAT_FORMAT_IMPL_APPROX)
#define MICROPY_HW_MCU_NAME "Cortex-A76"
#else
#define MICROPY_HW_MCU_NAME "x86_64"
#endif

typedef long mp_off_t;
#define MP_STATE_PORT MP_STATE_VM

#endif
