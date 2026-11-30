/* <sys/sysmacros.h> for okay-cc: major, minor and makedev of a device number (dev_t), written from the
 * Linux man page makedev(3). Our own header. A Linux device number keeps the minor number's low 8 bits
 * in bits 0-7 and its other bits from bit 20 up, and the major number's low 12 bits in bits 8-19 and
 * its other bits from bit 44 up. */
#pragma once
#include <sys/types.h>
#define major(d) ((unsigned int)((((unsigned long)(d) >> 8) & 0xfffUL) | (((unsigned long)(d) >> 32) & ~0xfffUL)))
#define minor(d) ((unsigned int)(((unsigned long)(d) & 0xffUL) | (((unsigned long)(d) >> 12) & ~0xffUL)))
#define makedev(ma, mi)                                                                                     \
    ((dev_t)((((unsigned long)(ma) & 0xfffUL) << 8) | (((unsigned long)(ma) & ~0xfffUL) << 32) |          \
             ((unsigned long)(mi) & 0xffUL) | (((unsigned long)(mi) & ~0xffUL) << 12)))
