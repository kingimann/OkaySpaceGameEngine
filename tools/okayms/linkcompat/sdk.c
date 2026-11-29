/* OkayLink compatibility test: Windows SDK imports from kernel32 and user32 (no window is opened). */
#include <windows.h>
#include <stdio.h>

int main(void) {
    const char text[] = "okay link";
    DWORD pid = GetCurrentProcessId();
    int wide = MultiByteToWideChar(CP_ACP, 0, text, -1, NULL, 0);
    BOOL window = IsWindow(NULL);
    SetLastError(1234);
    printf("%s %d %d %d %lu\n", text, pid != 0, wide, window, (unsigned long)GetLastError());
    return wide;
}
