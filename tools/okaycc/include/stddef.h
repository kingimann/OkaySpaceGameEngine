/* <stddef.h> for okay-cc (ISO C 7.19, [support.types]): size_t, ptrdiff_t, max_align_t and
 * nullptr_t at file scope, NULL and offsetof, from <cstddef>. Our own header. */
#pragma once
#include <cstddef>
typedef unsigned long size_t;
typedef long ptrdiff_t;
using std::max_align_t;
using std::nullptr_t;
