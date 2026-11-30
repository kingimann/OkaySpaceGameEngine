/* --allow-multiple-definition: this object's pick and value come first, so every use takes them. */
int value = 1;
__attribute__((noinline)) int pick(void) { return 1; }
__attribute__((noinline)) int use_a(void) { return pick() + value; }
