#ifndef MOWKOW64_UNIX_PYTHON_MPCONFIGPORT_H
#define MOWKOW64_UNIX_PYTHON_MPCONFIGPORT_H

#include "../../src64/mpport/mpconfigport.h"

#undef MICROPY_PY_IO
#undef MICROPY_PY_SYS_PATH
#undef MICROPY_PY_SYS_ARGV
#define MICROPY_PY_IO (1)
#define MICROPY_PY_SYS_PATH (1)
#define MICROPY_PY_SYS_ARGV (1)
#define MICROPY_PY_SYS_STDFILES (1)
#define MICROPY_PY_BUILTINS_INPUT (1)
#define MICROPY_ENABLE_FINALISER (1)
#define MICROPY_ENABLE_SOURCE_LINE (1)
#define MICROPY_ERROR_REPORTING (MICROPY_ERROR_REPORTING_TERSE)

/* A signal handler cannot touch objects in a collection or allocation. */
void python_check_interrupt(void);
#define MICROPY_VM_HOOK_LOOP python_check_interrupt();

#endif
