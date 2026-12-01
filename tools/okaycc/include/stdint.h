/* <stdint.h> for okay-cc (ISO C 7.20, [cstdint.syn]): the exact-width types at file scope and the
 * limit macros, from <cstdint>. Our own header. */
#pragma once
#include <cstdint>
typedef signed char int8_t;
typedef short int16_t;
typedef int int32_t;
typedef long int64_t;
typedef unsigned char uint8_t;
typedef unsigned short uint16_t;
typedef unsigned int uint32_t;
typedef unsigned long uint64_t;
typedef long intptr_t;
typedef unsigned long uintptr_t;
typedef long intmax_t;
typedef unsigned long uintmax_t;
