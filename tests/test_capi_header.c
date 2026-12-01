/* The Engine C interface's header compiled as C (ISO C11), not C++: a C program can include okay/CApi/okay.h and call it.
 * test_capi.cpp calls this. */
#include "okay/CApi/okay.h"

int okay_capi_c_check(void) {
    okay_engine_desc d;
    okay_engine* e;
    okay_object o;
    float p[3] = {1.0f, 2.0f, 3.0f};
    int ok = 1;
    d.title = "c";
    d.width = 64;
    d.height = 48;
    d.headless = 1;
    if (okay_capi_version() != OKAY_CAPI_VERSION) return 0;
    e = okay_engine_create(&d);
    if (!e) return 0;
    o = okay_object_create(e, "FromC");
    if (o == 0 || okay_object_set_position(e, o, p) != OKAY_OK) ok = 0;
    p[0] = 0.0f;
    if (okay_object_get_position(e, o, p) != OKAY_OK || p[0] != 1.0f) ok = 0;
    if (okay_object_find(e, "FromC") != o) ok = 0;
    okay_engine_destroy(e);
    return ok;
}
