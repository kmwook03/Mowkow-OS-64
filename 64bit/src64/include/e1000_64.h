#ifndef MOWKOW64_E1000_64_H
#define MOWKOW64_E1000_64_H

#include <net64.h>

/* Intel 82540EM or 82574L, which QEMU's pc and q35 machines have by default. Task
 * context, once, after memory; NULL when there is none that works.
 */
const struct NET_DEVICE64 *e1000_64_probe(void);

#endif
