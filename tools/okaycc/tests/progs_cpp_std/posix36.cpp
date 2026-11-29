// POSIX through <ctime> and <unistd.h>: clock_gettime and nanosleep declared by <ctime> as on a
// POSIX system (Platform/OwnLinux.cpp), pipe(2) (its wake pipe).
#include <cstdio>
#include <ctime>
#include <fcntl.h>
#include <unistd.h>
int main() {
    timespec a{}, b{};
    clock_gettime(CLOCK_MONOTONIC, &a);
    timespec ts = {0, 2000000L};
    while (nanosleep(&ts, &ts) != 0) {
    }
    clock_gettime(CLOCK_MONOTONIC, &b);
    const long ns = (b.tv_sec - a.tv_sec) * 1000000000L + (b.tv_nsec - a.tv_nsec);
    std::printf("%d\n", (int)(ns >= 2000000L));
    int fd[2] = {-1, -1};
    std::printf("%d\n", pipe(fd));
    fcntl(fd[0], F_SETFL, fcntl(fd[0], F_GETFL) | O_NONBLOCK);
    const char msg[3] = {'o', 'k', '\n'};
    std::printf("%d\n", (int)write(fd[1], msg, 3));
    char got[8] = {0};
    const int n = (int)read(fd[0], got, sizeof got);
    std::printf("%d %c%c\n", n, got[0], got[1]);
    std::printf("%d\n", (int)read(fd[0], got, sizeof got) < 0);
    close(fd[0]);
    close(fd[1]);
    return 0;
}
