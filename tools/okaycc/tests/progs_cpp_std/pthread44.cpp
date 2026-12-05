// <pthread.h> (POSIX): pthread_sigmask, pthread_self and pthread_equal across a std::thread. Round 44 (the
// header did not exist; engine/include/okay/Platform/OwnHttpNet.hpp includes it).
#include <pthread.h>
#include <signal.h>
#include <cstdio>
#include <thread>
int main() {
    sigset_t s, old;
    sigemptyset(&s);
    sigaddset(&s, SIGPIPE);
    int r = pthread_sigmask(SIG_BLOCK, &s, &old);
    pthread_t me = pthread_self();
    pthread_t other = 0;
    std::thread t([&] { other = pthread_self(); });
    t.join();
    std::printf("%d %d %d\n", r, pthread_equal(me, pthread_self()), pthread_equal(me, other));
    pthread_sigmask(SIG_SETMASK, &old, nullptr);
    return 0;
}
