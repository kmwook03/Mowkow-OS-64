#ifndef MOWKOW64_UNIX_PYTHON_MPHALPORT_H
#define MOWKOW64_UNIX_PYTHON_MPHALPORT_H

#include "shared/runtime/interrupt_char.h"
#define mp_hal_readline python_readline
struct _vstr_t;
int python_readline(struct _vstr_t *line, const char *prompt);

#endif
