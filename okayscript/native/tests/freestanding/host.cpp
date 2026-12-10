// The C++ side of the --freestanding object test (design note 123): calls hosted.okay's C functions and gives the two
// it needs. Nothing else is linked into the OkayScript object: it brings no C library calls of its own. Our own code.
#include <cstdio>
#include <cstdlib>

extern "C" long boot_work(int n);
extern "C" long boot_index(int i);
extern "C" void boot_report();

extern "C" void host_report(long code, long value) { std::printf("report %ld %ld\n", code, value); }

extern "C" void host_panic(const unsigned char* message, unsigned long length, long line, long column) {
    std::printf("panic: %.*s at %ld:%ld\n", static_cast<int>(length), reinterpret_cast<const char*>(message), line, column);
    std::fflush(stdout);
    std::exit(0);  // the OkayScript side would stop in its loop if the handler returned
}

int main() {
    std::printf("%ld\n", boot_work(10));
    boot_report();
    std::printf("%ld\n", boot_index(1));
    boot_index(3);
    std::printf("not reached\n");
    return 1;
}
