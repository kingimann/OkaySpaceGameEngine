/* system() of okay-ms's runtime (Round 42): the command is run by the command processor, as Microsoft's C runtime does
 * (the program named by the COMSPEC environment variable, else cmd.exe, given "/c" and the command), and its exit code
 * is returned. A file of its own, so only a program that calls system imports CreateProcessA.
 * Written from ISO/IEC 9899 7.22.4.8 (system(NULL) says whether a command processor exists; otherwise the value is the
 * implementation's) and Microsoft's documentation of system, CreateProcessA, STARTUPINFOA, PROCESS_INFORMATION,
 * WaitForSingleObject, GetExitCodeProcess and GetEnvironmentVariableA. No code from any other project.
 * Own simplifications: the command line is limited to 32,000 bytes; system(NULL) is 1 without checking that the
 * command processor is there; -1 when the process cannot be started. */

__declspec(dllimport) int CreateProcessA(char *app, char *cmdline, void *proc_attrs, void *thread_attrs, int inherit,
                                         unsigned int flags, void *env, char *dir, void *startup, void *info);
__declspec(dllimport) unsigned int WaitForSingleObject(void *handle, unsigned int ms);
__declspec(dllimport) int GetExitCodeProcess(void *process, unsigned int *code);
__declspec(dllimport) int CloseHandle(void *handle);
__declspec(dllimport) unsigned int GetEnvironmentVariableA(char *name, char *buffer, unsigned int size);
void *malloc(unsigned long long n);
void free(void *p);

/* STARTUPINFOA is 104 bytes on x64 (its first field, cb, is its size); PROCESS_INFORMATION is the process and thread
 * handles and their two ids (24 bytes). */
struct okay_proc_info {
    void *process;
    void *thread;
    unsigned int process_id;
    unsigned int thread_id;
};

int system(char *command) {
    unsigned char startup[104];
    struct okay_proc_info info;
    char shell[260];
    unsigned int shell_len;
    unsigned long long n;
    unsigned long long k;
    unsigned long long at;
    char *line;
    unsigned int code;
    char *fallback;
    int i;
    if (!command) return 1;
    shell_len = GetEnvironmentVariableA("COMSPEC", shell, 260);
    if (shell_len == 0 || shell_len >= 260) {
        fallback = "cmd.exe";
        for (i = 0; fallback[i]; i = i + 1) shell[i] = fallback[i];
        shell[i] = 0;
        shell_len = (unsigned int)i;
    }
    n = 0;
    while (command[n]) n = n + 1;
    if (n > 32000) return -1;
    line = (char *)malloc(shell_len + n + 8);
    if (!line) return -1;
    at = 0;
    for (k = 0; k < shell_len; k = k + 1) line[at++] = shell[k];
    line[at++] = ' ';
    line[at++] = '/';
    line[at++] = 'c';
    line[at++] = ' ';
    for (k = 0; k < n; k = k + 1) line[at++] = command[k];
    line[at] = 0;
    for (k = 0; k < 104; k = k + 1) startup[k] = 0;
    *(unsigned int *)startup = 104;
    info.process = 0;
    info.thread = 0;
    if (!CreateProcessA(0, line, 0, 0, 1, 0, 0, 0, startup, &info)) {
        free(line);
        return -1;
    }
    free(line);
    WaitForSingleObject(info.process, 0xFFFFFFFFu);
    code = 0;
    GetExitCodeProcess(info.process, &code);
    CloseHandle(info.thread);
    CloseHandle(info.process);
    return (int)code;
}
