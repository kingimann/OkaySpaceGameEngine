/* Member of the static library; nothing calls it, so it must not be linked in. */
int lib_unused(int x) { return x + 1000; }
