/* Exceptions for okay-ms: a stack of records, written from ISO/IEC 14882 [except]. This is not
 * the MSVC C++ exception model (no .pdata handler, no ThrowInfo, no __CxxFrameHandler), so it
 * cannot interoperate with code that throws that way. A record is 16 pointers:
 *   0 next, 1 kind (0 object, 1 array, 2 try frame, 3 handler, 5 a by-value argument handed over to the callee),
 *   2 object or exception,
 *   3 destructor or the exception's destructor, 4 count or the type names, 5 element size, or for a handler the
 *   exception_ptr box that owns its exception (Round 42; 0 when the handler owns it),
 *   6..15 the registers of a try frame (see __okay_setjmp in compile.cpp). */
__declspec(dllimport) void ExitProcess(unsigned int code);
__declspec(dllimport) void *GetStdHandle(unsigned int which);
__declspec(dllimport) int WriteFile(void *file, char *data, unsigned int n, unsigned int *written, void *overlapped);
void *malloc(unsigned int n);
void free(void *p);

int __okay_setjmp(void *buf);
void __okay_longjmp(void *buf);

/* Each thread has its own list and its own exception in flight ([except.throw] 4, [basic.stc.thread]; Round 41: they
 * were one list for the process, and two threads that made by-value arguments or temporaries with destructors at the
 * same time linked records of each other's stacks: tests/test_random_extras.cpp crashed in a std::thread). */
thread_local void *__okay_eh_top;
thread_local void *__okay_exc_obj;
thread_local char *__okay_exc_types;
thread_local void *__okay_exc_dtor;
/* The box of an exception thrown again by std::rethrow_exception (Round 42), or 0: the handler that catches it does not
 * own the object, the box does. */
thread_local void *__okay_exc_box;

/* An exception kept by std::exception_ptr (Round 42, [propagation]): the object, its destructor and its type names.
 * Round 43: a box counts its owners ([propagation] 7: the object stays alive while an exception_ptr refers to it):
 * every exception_ptr that holds it, every handler that is handling it, and the exception in flight when
 * std::rethrow_exception threw it (that share is the one rethrow_exception's parameter held). The last owner to let go destroys the object and frees it and the box. Before, a
 * box was never freed and the object lived to the end of the program. */
struct okay_exc_box {
    void *obj;
    void *dtor;
    char *types;
    long long refs;
};
static void destroy_object(void *obj, void *dtor);
static void box_release(void *b) {
    struct okay_exc_box *box;
    box = (struct okay_exc_box *)b;
    box->refs = box->refs - 1;
    if (box->refs > 0) return;
    destroy_object(box->obj, box->dtor);
    free(box->obj);
    free(b);
}
/* exception_ptr's copy (delta 1) and destructor or reassignment (delta -1), from <exception>. A null box is nothing. */
void __okay_eh_box_ref(void *b, int delta) {
    struct okay_exc_box *box;
    if (b == (void *)0) return;
    box = (struct okay_exc_box *)b;
    if (delta > 0) box->refs = box->refs + 1;
    else box_release(b);
}

void __okay_eh_push(void *rec) {
    void **r;
    r = (void **)rec;
    r[0] = __okay_eh_top;
    __okay_eh_top = rec;
}

void __okay_eh_pop(void) {
    void **r;
    r = (void **)__okay_eh_top;
    __okay_eh_top = r[0];
}

/* A by-value argument (Round 37): the record's kind and destructor are set; the object's address is the
 * copy constructor's result, recorded here once the copy is built. Returns the address. */
void *__okay_eh_push_at(void *rec, void *obj) {
    void **r;
    r = (void **)rec;
    r[2] = obj;
    __okay_eh_push(rec);
    return obj;
}

/* The end of the statement of a by-value argument: its record is taken off the list (it is usually the
 * top one). The object is destroyed only if the call never took it (kind still 0). */
/* Takes a record off the list wherever it is (usually the top one). Returns 0 when it is not on the list. */
static int unlink_record(void **r) {
    void **at;
    if (__okay_eh_top == (void *)r) {
        __okay_eh_top = r[0];
        return 1;
    }
    at = (void **)__okay_eh_top;
    while (at != (void **)0 && at[0] != (void *)r) at = (void **)at[0];
    if (at == (void **)0) return 0;
    at[0] = r[0];
    return 1;
}

/* The end of the statement of a by-value argument or a statement temporary (Round 38): the object is destroyed only
 * if no call took it over (kind still 0). */
void __okay_eh_end_arg(void *rec) {
    void **r;
    r = (void **)rec;
    if (!unlink_record(r)) return;
    if ((int)r[1] == 0) destroy_object(r[2], r[3]);
}

/* A statement temporary that outlives the statement (the object a return statement gives back): only the record
 * ends. */
void __okay_eh_unlink(void *rec) { unlink_record((void **)rec); }

static void terminate_now(void) {
    char *msg;
    unsigned int written;
    msg = "terminate called after throwing an exception\r\n";
    WriteFile(GetStdHandle(4294967284), msg, 46, &written, (void *)0);
    ExitProcess(3);
}

typedef void (*dtor_fn)(void *);

static void destroy_object(void *obj, void *dtor) {
    dtor_fn d;
    if (dtor != (void *)0) {
        d = (dtor_fn)dtor;
        d(obj);
    }
}

/* Walks the records from the top: objects are destroyed, a handler record frees its exception, and
 * the first try frame is entered (its handlers then test the type). Nothing left: terminate. */
static void unwind(void) {
    void **r;
    int i;
    int kind;
    for (;;) {
        r = (void **)__okay_eh_top;
        if (r == (void **)0) terminate_now();
        __okay_eh_top = r[0];
        kind = (int)r[1];
        if (kind == 0) {
            destroy_object(r[2], r[3]);
        } else if (kind == 1) {
            i = (int)r[4];
            while (i > 0) {
                i = i - 1;
                destroy_object((void *)((char *)r[2] + i * (int)r[5]), r[3]);
            }
        } else if (kind == 3) {
            if (r[2] != (void *)0 && r[5] == (void *)0) {
                destroy_object(r[2], r[3]);
                free(r[2]);
            } else if (r[2] != (void *)0) {
                box_release(r[5]);  /* the handler's share of a kept exception (Round 43) */
            }
        } else if (kind == 5) {
            /* the callee owns the object now and destroys it */
        } else {
            __okay_longjmp((void *)&r[6]);
        }
    }
}

void __okay_throw(void *obj, int size, char *types, void *dtor) {
    char *copy;
    char *from;
    int i;
    copy = (char *)malloc(size);
    from = (char *)obj;
    for (i = 0; i < size; i = i + 1) copy[i] = from[i];
    __okay_exc_obj = (void *)copy;
    __okay_exc_types = types;
    __okay_exc_dtor = dtor;
    __okay_exc_box = (void *)0;
    unwind();
}

/* A thrown class object with a copy constructor: the compiler gets the storage here, builds the
   copy in it with the constructor, then throws it without copying again. */
void *__okay_eh_alloc(int size) {
    return malloc(size);
}

void __okay_throw_built(void *obj, int size, char *types, void *dtor) {
    __okay_exc_obj = obj;
    __okay_exc_types = types;
    __okay_exc_dtor = dtor;
    __okay_exc_box = (void *)0;
    unwind();
}

/* The names in 'types' are separated by newlines: the thrown class first, then its bases. */
int __okay_eh_match(char *name) {
    char *t;
    char *e;
    char *n;
    int k;
    t = __okay_exc_types;
    while (*t != 0) {
        e = t;
        n = name;
        while (*e != 0 && *e != 10 && *n != 0 && *e == *n) {
            e = e + 1;
            n = n + 1;
        }
        if (*n == 0 && (*e == 0 || *e == 10)) return 1;
        while (*e != 0 && *e != 10) e = e + 1;
        if (*e == 0) return 0;
        t = e + 1;
    }
    return 0;
}

void __okay_eh_begin(void *rec) {
    void **r;
    r = (void **)rec;
    r[1] = (void *)3;
    r[2] = __okay_exc_obj;
    r[3] = __okay_exc_dtor;
    r[4] = (void *)__okay_exc_types;
    r[5] = __okay_exc_box;
    __okay_eh_push(rec);
}

static void **top_handler(void) {
    void **r;
    r = (void **)__okay_eh_top;
    while (r != (void **)0 && (int)r[1] != 3) r = (void **)r[0];
    return r;
}

void *__okay_eh_obj(void) {
    void **r;
    r = top_handler();
    if (r == (void **)0) return (void *)0;
    return r[2];
}

void __okay_eh_end(void) {
    void **r;
    r = (void **)__okay_eh_top;
    __okay_eh_top = r[0];
    if (r[2] != (void *)0 && r[5] == (void *)0) {
        destroy_object(r[2], r[3]);
        free(r[2]);
    } else if (r[2] != (void *)0) {
        box_release(r[5]);  /* the handler's share of a kept exception (Round 43) */
    }
}

void __okay_eh_resume(void) { unwind(); }

void __okay_eh_rethrow(void) {
    void **r;
    r = top_handler();
    if (r == (void **)0) terminate_now();
    __okay_exc_obj = r[2];
    __okay_exc_dtor = r[3];
    __okay_exc_types = (char *)r[4];
    __okay_exc_box = r[5];
    r[2] = (void *)0;
    unwind();
}

/* std::current_exception (runtime/eh_ptr.cpp, Round 42, [propagation] 7): the box of the exception the innermost
 * handler is handling, made the first time it is asked for (the handler then no longer frees the object), or 0 outside
 * a handler. */
void *__okay_eh_capture(void) {
    void **r;
    struct okay_exc_box *box;
    r = top_handler();
    if (r == (void **)0 || r[2] == (void *)0) return (void *)0;
    if (r[5] != (void *)0) {
        ((struct okay_exc_box *)r[5])->refs = ((struct okay_exc_box *)r[5])->refs + 1;
        return r[5];
    }
    box = (struct okay_exc_box *)malloc(sizeof(struct okay_exc_box));
    if (box == (struct okay_exc_box *)0) return (void *)0;
    box->obj = r[2];
    box->dtor = r[3];
    box->types = (char *)r[4];
    box->refs = 2; /* the handler and the new exception_ptr */
    r[5] = (void *)box;
    return (void *)box;
}

/* std::rethrow_exception ([propagation] 10): the kept object is thrown again, itself (not a copy), as the standard
 * allows; the handler that catches it leaves it to the box. A null box terminates (the precondition is broken). */
void __okay_eh_rethrow_box(void *b) {
    struct okay_exc_box *box;
    box = (struct okay_exc_box *)b;
    if (box == (struct okay_exc_box *)0) terminate_now();
    /* Round 43: the caller's share (rethrow_exception's parameter, emptied there) passes to the exception in flight,
     * which hands it to the handler that catches it. */
    __okay_exc_obj = box->obj;
    __okay_exc_dtor = box->dtor;
    __okay_exc_types = box->types;
    __okay_exc_box = b;
    unwind();
}
