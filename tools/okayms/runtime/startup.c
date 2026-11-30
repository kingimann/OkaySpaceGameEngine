__declspec(dllimport) void ExitProcess(unsigned int code);
__declspec(dllimport) char *GetCommandLineA(void);
__declspec(dllimport) void *GetProcessHeap(void);
__declspec(dllimport) void *HeapAlloc(void *heap, unsigned int flags, unsigned long long size);
/* main is called as main(argc, argv, envp) (Round 44). On x64 a main declared with fewer parameters ignores the
   others (they are in registers), so int main(void), int main(int, char**) and the three-parameter form all work. */
int main(int argc, char **argv, char **envp);

/* The start-up tables (Round 35; ISO/IEC 14882 [basic.start.dynamic], [basic.start.term], [basic.stc.thread]; PE/COFF
   "Grouped Sections" and "TLS Callback Functions"). okay-ms puts the address of each object's start-up function (its
   globals' constructors) in .CRT$XCU and of its end function (their destructors) in .CRT$XTU, and those of its
   thread_local objects in .CRT$XDU and .okaytd$U; the compiler gives these markers their sections by name (.CRT$XCA,
   .CRT$XCZ, ...), and the linker puts every object's entries between a table's two markers. The object with main runs
   its own start-up and end functions from main. Our own design; the walkers skip null entries. */
typedef void (*okay_pfv)(void);
static okay_pfv __okay_xc_a = 0;
static okay_pfv __okay_xc_z = 0;
static okay_pfv __okay_xt_a = 0;
static okay_pfv __okay_xt_z = 0;
static okay_pfv __okay_xd_a = 0;
static okay_pfv __okay_xd_z = 0;
static okay_pfv __okay_td_a = 0;
static okay_pfv __okay_td_z = 0;

static void run_forward(okay_pfv *from, okay_pfv *to) {
    okay_pfv *p;
    p = from + 1;
    while (p < to) {
        if (*p) (*p)();
        p = p + 1;
    }
}

static void run_backward(okay_pfv *from, okay_pfv *to) {
    okay_pfv *p;
    p = to;
    while (p > from + 1) {
        p = p - 1;
        if (*p) (*p)();
    }
}

/* The image's TLS callback when the object with main has none of its own (the linker prefers __okay_tls_callback):
   the thread_local objects of a new thread are made (reason 1: main's thread, 2: any other), and destroyed when it ends
   (3). */
void __okay_tls_callback_rt(void *module, unsigned int reason, void *reserved) {
    if (reason == 1 || reason == 2) run_forward(&__okay_xd_a, &__okay_xd_z);
    else if (reason == 3) run_backward(&__okay_td_a, &__okay_td_z);
}

/* The end of the program (Round 43; ISO/IEC 9899 7.22.4.2 atexit, 7.22.4.4 exit, 7.22.4.5 _Exit; ISO/IEC 14882
   [support.start.term], [basic.start.term]): the functions given to atexit, last first, then the destructors of the
   static objects, then every open C file stream is flushed (runtime/mem.c's __okay_stream_flush_all, set by stdio.c),
   then the process ends with the status. A return from main does the same as exit. Own simplification: the functions
   registered with atexit all run before every static object's destructor (the standard interleaves them by the time
   each was registered or constructed; atexit is usually called after the static objects are made). At most 64
   functions. */
/* What the end of the program and fflush(NULL) (printf.c) call to flush every open C file stream: set by runtime/stdio.c
   when it opens its first stream, so a program that never opens a file does not link stdio.c. Here because every
   program with a main links this file. */
void (*__okay_stream_flush_all)(void) = 0;
static okay_pfv okay_atexit_fns[64];
static int okay_atexit_count = 0;

int atexit(void (*fn)(void)) {
    if (okay_atexit_count >= 64 || fn == 0) return -1;
    okay_atexit_fns[okay_atexit_count] = fn;
    okay_atexit_count = okay_atexit_count + 1;
    return 0;
}

void exit(int status) {
    while (okay_atexit_count > 0) {
        okay_atexit_count = okay_atexit_count - 1;
        okay_atexit_fns[okay_atexit_count]();
    }
    run_backward(&__okay_xt_a, &__okay_xt_z);
    if (__okay_stream_flush_all) __okay_stream_flush_all();
    ExitProcess((unsigned int)status);
}

/* abort (Round 44; ISO/IEC 9899 7.22.4.1: abnormal termination, the atexit functions do not run, whether streams are
   flushed is the implementation's choice): the process ends at once with exit code 3, the code Microsoft's
   documentation of abort gives. No message is written and no signal handler is called (own simplification). */
void abort(void) { ExitProcess(3); }

/* _Exit and Microsoft's _exit: the process ends at once (no atexit functions, destructors or flushing). */
void _Exit(int status) { ExitProcess((unsigned int)status); }
void _exit(int status) { ExitProcess((unsigned int)status); }

/* argc and argv from the command line (Round 44), by the rules of Microsoft's page "Parsing C command-line
   arguments": arguments are split at spaces and tabs outside double quotes; argv[0], the program name, ends at the
   first space or tab, or, when it starts with a double quote, at the next double quote, and backslashes in it are
   plain characters; elsewhere a double quote starts or ends a quoted part and is not kept, two double quotes inside a
   quoted part give one double quote, 2n backslashes before a double quote give n backslashes (and the quote does its
   work), 2n+1 backslashes before a double quote give n backslashes and a plain double quote, and backslashes before
   any other character are plain. Before, main was called with no arguments, so argc and argv were whatever the
   registers held (tests/test_jobs.cpp's `if (argc > 1) reps = atoi(argv[1])` read a wild pointer). The strings are
   copied into a block from the process heap, one after the other with their zeros, and argv points into it; neither
   block is freed (they live as long as the program). */
static char *okay_no_env[1] = {0};
static int okay_split_args(const char *line, char *out) {
    int argc = 0;
    const char *p = line;
    char *o = out;
    int quoted = 0;
    if (*p == '"') {
        p = p + 1;
        while (*p && *p != '"') { *o = *p; o = o + 1; p = p + 1; }
        if (*p == '"') p = p + 1;
    } else {
        while (*p && *p != ' ' && *p != '\t') { *o = *p; o = o + 1; p = p + 1; }
    }
    *o = 0;
    o = o + 1;
    argc = 1;
    for (;;) {
        while (*p == ' ' || *p == '\t') p = p + 1;
        if (*p == 0) break;
        argc = argc + 1;
        quoted = 0;
        while (*p) {
            if (!quoted && (*p == ' ' || *p == '\t')) break;
            if (*p == '\\') {
                int n = 0;
                while (*p == '\\') { n = n + 1; p = p + 1; }
                if (*p == '"') {
                    int k;
                    for (k = 0; k < n / 2; k = k + 1) { *o = '\\'; o = o + 1; }
                    if (n % 2 == 1) { *o = '"'; o = o + 1; p = p + 1; }
                } else {
                    int k;
                    for (k = 0; k < n; k = k + 1) { *o = '\\'; o = o + 1; }
                }
                continue;
            }
            if (*p == '"') {
                if (quoted && p[1] == '"') { *o = '"'; o = o + 1; p = p + 2; continue; }
                quoted = !quoted;
                p = p + 1;
                continue;
            }
            *o = *p;
            o = o + 1;
            p = p + 1;
        }
        *o = 0;
        o = o + 1;
    }
    return argc;
}

void mainCRTStartup(void) {
    int code;
    int argc;
    int i;
    unsigned long long len = 0;
    const char *line = GetCommandLineA();
    char *text;
    char **argv;
    if (line == 0) line = "";
    while (line[len]) len = len + 1;
    /* The arguments with their zeros take at most the line's length plus one byte. */
    text = (char *)HeapAlloc(GetProcessHeap(), 0, len + 2);
    if (text == 0) ExitProcess(255);
    argc = okay_split_args(line, text);
    argv = (char **)HeapAlloc(GetProcessHeap(), 0, (unsigned long long)(argc + 1) * 8);
    if (argv == 0) ExitProcess(255);
    for (i = 0; i < argc; i = i + 1) {
        argv[i] = text;
        while (*text) text = text + 1;
        text = text + 1;
    }
    argv[argc] = 0;
    run_forward(&__okay_xc_a, &__okay_xc_z);
    code = main(argc, argv, okay_no_env);
    exit(code);
}
