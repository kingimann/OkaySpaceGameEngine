/* The process environment for okay-ms's C runtime. A file of its own, so only a program that calls getenv imports
   GetEnvironmentVariableA (the runtime is a static library: a member is linked when one of its names is needed). */
__declspec(dllimport) unsigned int GetEnvironmentVariableA(char *name, char *buffer, unsigned int size);

/* getenv (Round 40; ISO/IEC 9899 7.22.4.6): the value of the environment variable `name`, or a null pointer when it is
   not set. Read with GetEnvironmentVariableA (Microsoft's documentation: the length without the terminating zero, the
   size needed when the buffer is too small, 0 when the variable is not set) into one buffer of the runtime's, which the
   next call overwrites (the standard allows it). Own limit: a value longer than 4095 bytes reads as not set. */
static char okay_env_value[4096];

char *getenv(char *name) {
    unsigned int n;
    n = GetEnvironmentVariableA(name, okay_env_value, 4096);
    if (n == 0 || n >= 4096) return 0;
    return okay_env_value;
}
