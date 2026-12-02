/* The Engine C interface's header compiled as C (ISO C11), not C++: a C program can include okay/CApi/okay.h and call it.
 * test_capi.cpp calls this. */
#include "okay/CApi/okay.h"

#include <string.h>

int okay_capi_c_check(void) {
    okay_engine_desc d;
    okay_engine* e;
    char* answer;
    double x = 0.0;
    int ok = 1;
    d.title = "c";
    d.width = 64;
    d.height = 48;
    d.headless = 1;
    if (okay_capi_version() != OKAY_CAPI_VERSION) return 0;
    e = okay_engine_create(&d);
    if (!e) return 0;
    /* An empty game scene gets a camera; move it through Automation and read it back. */
    okay_string_free(okay_automation_run(e, "transform.set", "{\"object\":\"Main Camera\",\"position\":[4,5,6]}"));
    answer = okay_automation_run(e, "transform.get", "{\"object\":\"Main Camera\"}");
    if (!answer || okay_json_number(answer, "data.position.y", &x) != OKAY_OK || x != 5.0) ok = 0;
    okay_string_free(answer);
    if (okay_engine_step(e, 0.016f) != 1) ok = 0;
    okay_engine_destroy(e);
    /* The account part in C: a null account is never ready to delete. */
    if (okay_account_delete_ready(0, "a", "b", 1) != 0) ok = 0;
    return ok;
}
