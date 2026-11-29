// Round 35, more POSIX and library calls the engine uses: clock_gettime (<time.h>), readlink
// (<unistd.h>), inotify (<sys/inotify.h>), <netinet/tcp.h>, std::rand and std::srand
// (<cstdlib>; the sequence itself is the implementation's, so only its range is printed) and
// std::mismatch ([mismatch]).
#include <sys/inotify.h>
#include <sys/stat.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <algorithm>
int main() {
  struct timespec a, b;
  int ra = clock_gettime(CLOCK_MONOTONIC, &a);
  int rb = clock_gettime(CLOCK_REALTIME, &b);
  printf("clock %d %d %d %d\n", ra, rb, a.tv_nsec >= 0 && a.tv_nsec < 1000000000, b.tv_sec > 1600000000);
  char buf[256];
  long n = readlink("/proc/self/exe", buf, sizeof buf - 1);
  printf("readlink %d\n", n > 0);
  printf("readlink missing %d\n", (int)readlink("/nonexistent/okaycc35", buf, sizeof buf));
  int fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
  std::string dir = "/tmp/okaycc_inotify35_" + std::to_string(getpid());
  mkdir(dir.c_str(), 0755);
  int wd = inotify_add_watch(fd, dir.c_str(), IN_CREATE | IN_DELETE | IN_CLOSE_WRITE);
  std::string f = dir + "/x.txt";
  int out = open(f.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
  write(out, "hi", 2);
  close(out);
  alignas(inotify_event) char ev[4096];
  long got = read(fd, ev, sizeof ev);
  int creates = 0, writes = 0;
  for (long i = 0; i < got;) {
    const inotify_event *e = reinterpret_cast<const inotify_event *>(ev + i);
    if (e->mask & IN_CREATE) ++creates;
    if (e->mask & IN_CLOSE_WRITE) ++writes;
    i += (long)sizeof(inotify_event) + e->len;
  }
  printf("inotify %d %d %d %d %d\n", fd >= 0, wd >= 0, creates, writes, (int)sizeof(inotify_event));
  printf("rm %d\n", inotify_rm_watch(fd, wd));
  close(fd);
  unlink(f.c_str());
  rmdir(dir.c_str());
  printf("tcp %d %d\n", TCP_NODELAY, IPPROTO_TCP);
  std::srand(7);
  int inRange = 1;
  for (int i = 0; i < 100; ++i) {
    int r = std::rand();
    if (r < 0 || r > RAND_MAX) inRange = 0;
  }
  printf("rand %d\n", inRange);
  std::vector<int> x = {1, 2, 3, 4}, y = {1, 2, 9, 4};
  auto mm = std::mismatch(x.begin(), x.end(), y.begin());
  printf("mismatch %d %d %d\n", (int)(mm.first - x.begin()), *mm.first, *mm.second);
  std::string s1 = "abcdef", s2 = "abcxef";
  auto m2 = std::mismatch(s1.begin(), s1.end(), s2.begin(), s2.end());
  printf("mismatch %d\n", (int)(m2.first - s1.begin()));
  return 0;
}
