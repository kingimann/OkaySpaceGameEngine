/* OkayLink test (GNU only): weak definitions. value() is weak here and strong in weak_b.c (the strong one wins);
   kept() is only weak (it is used). */
#include <stdio.h>
int __attribute__((weak)) value(void) { return 1; }
int __attribute__((weak)) kept(void) { return 4; }
int other(void);
int main(void) {
    printf("value %d kept %d other %d\n", value(), kept(), other());
    return value() + 40;
}
