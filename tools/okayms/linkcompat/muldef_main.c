/* OkayLink round 3: --allow-multiple-definition. pick and value are defined in muldef_a.c (put in an archive) and again
   in muldef_b.c, linked as  muldef_main.o libmuldef_a.a muldef_b.o . GNU ld loads the archive member at the archive's
   place, before muldef_b.o, so the first definition, the one every use by name gets, is muldef_a.c's. Each file's own
   use of its copy goes through its section (GCC writes it that way), so use_b still sees its own. Expected: 127. */
#include <stdio.h>
int pick(void);
extern int value;
int use_a(void);
int use_b(void);
int main(void) {
    int a = use_a(), b = use_b(), p = pick();
    printf("use_a %d use_b %d pick %d value %d\n", a, b, p, value);
    return p * 100 + a * 10 + b;
}
