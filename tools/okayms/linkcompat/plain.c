/* OkayLink compatibility test: plain C (the C runtime's start-up, printf, malloc, qsort). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int compare(const void* a, const void* b) { return *(const int*)a - *(const int*)b; }

int main(void) {
    int values[] = {42, 7, 19, 3, 25};
    char* text = (char*)malloc(32);
    int i;
    qsort(values, 5, sizeof values[0], compare);
    strcpy(text, "sorted:");
    for (i = 0; i < 5; ++i) printf("%s %d", i == 0 ? text : ",", values[i]);
    printf("\n");
    free(text);
    return values[0] + values[4];
}
