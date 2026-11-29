/* OkayLink compatibility test: a program linked with a static library (.lib or .a). */
#include <stdio.h>
int lib_square(int x);
int main(void) {
    printf("square %d\n", lib_square(6));
    return lib_square(5);
}
