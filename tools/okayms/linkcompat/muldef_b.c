/* A second definition of pick and value: GNU ld keeps the first (muldef_a.c's), also for the uses here. */
int value = 5;
__attribute__((noinline)) int pick(void) { return 2; }
__attribute__((noinline)) int use_b(void) { return pick() + value; }
