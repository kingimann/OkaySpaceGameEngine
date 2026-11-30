/* Changing the process environment (Round 44): Microsoft's _putenv_s and _putenv, written from their documentation. A
   file of its own, so only a program that changes the environment imports SetEnvironmentVariableA. getenv (env.c)
   reads the same environment with GetEnvironmentVariableA, so a change is seen by the next getenv. */
__declspec(dllimport) int SetEnvironmentVariableA(const char *name, const char *value);

/* _putenv_s(name, value): sets the variable; an empty value removes it (Microsoft's documentation). Returns 0, or
   EINVAL (22) when the name is null, empty or holds '=', or the value is null, or the system refuses. */
int _putenv_s(const char *name, const char *value) {
    const char *p;
    if (name == 0 || value == 0 || name[0] == 0) return 22;
    for (p = name; *p; p = p + 1)
        if (*p == '=') return 22;
    if (SetEnvironmentVariableA(name, value[0] ? value : 0) == 0 && value[0]) return 22;
    return 0;
}

/* _putenv("name=value"): the same with the name and value in one string ("name=" removes the variable). Returns 0, or
   -1 when the string has no '=' after a name or the system refuses. Own limit: a name of at most 255 bytes. */
int _putenv(const char *text) {
    char name[256];
    int n = 0;
    if (text == 0) return -1;
    while (text[n] && text[n] != '=') {
        if (n >= 255) return -1;
        name[n] = text[n];
        n = n + 1;
    }
    if (text[n] != '=' || n == 0) return -1;
    name[n] = 0;
    return _putenv_s(name, text + n + 1) == 0 ? 0 : -1;
}
