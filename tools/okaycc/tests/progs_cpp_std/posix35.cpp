// <sys/stat.h>, <poll.h>, <dirent.h> and <dlfcn.h> (round 35), written from POSIX; the calls are
// lib/stdio.c's system calls. dlopen fails in a static okay-cc program (and so here too).
// POSIX headers: <sys/stat.h>, <poll.h>, <dirent.h>, <dlfcn.h>.
#include <sys/stat.h>
#include <poll.h>
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <unistd.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <algorithm>
int main() {
  std::string d = "/tmp/okaycc_posix35_" + std::to_string(getpid());
  printf("mkdir %d\n", mkdir(d.c_str(), 0755));
  printf("mkdir again %d\n", mkdir(d.c_str(), 0755));
  struct stat st;
  int sr = stat(d.c_str(), &st);
  printf("stat %d dir %d reg %d\n", sr, S_ISDIR(st.st_mode), S_ISREG(st.st_mode));
  printf("perm %o\n", (unsigned)(st.st_mode & 0777));
  const char *names[] = {"b.txt", "a.txt", "c.bin"};
  for (const char *n : names) {
    std::string p = d + "/" + n;
    int fd = open(p.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    write(fd, n, strlen(n));
    struct stat fs;
    int fr = fstat(fd, &fs);
    printf("fstat %d size %ld reg %d\n", fr, (long)fs.st_size, S_ISREG(fs.st_mode));
    close(fd);
  }
  std::string p0 = d + "/a.txt";
  printf("chmod %d\n", chmod(p0.c_str(), 0600));
  stat(p0.c_str(), &st);
  printf("perm %o mtime>0 %d\n", (unsigned)(st.st_mode & 0777), st.st_mtime > 0);
  printf("missing %d\n", stat((d + "/none").c_str(), &st));
  std::vector<std::string> seen;
  DIR *dh = opendir(d.c_str());
  printf("opendir %d\n", dh != nullptr);
  while (struct dirent *e = readdir(dh)) {
    std::string n = e->d_name;
    if (n == "." || n == "..") continue;
    seen.push_back(n + (e->d_type == DT_REG ? " reg" : " other"));
  }
  closedir(dh);
  std::sort(seen.begin(), seen.end());
  for (auto &s : seen) printf("%s\n", s.c_str());
  printf("opendir none %d\n", opendir("/nonexistent/okaycc") == nullptr);

  struct pollfd pf;
  pf.fd = 1; pf.events = POLLOUT; pf.revents = 0;
  int pr = poll(&pf, 1, 0);
  printf("poll %d\n", pr >= 0);
  printf("sizes %d %d %d\n", (int)sizeof(struct stat), (int)sizeof(struct pollfd), (int)offsetof(struct dirent, d_name));
  for (const char *n : names) unlink((d + "/" + n).c_str());
  printf("rmdir %d\n", rmdir(d.c_str()));
  void *h = dlopen("libokaynone_missing.so", RTLD_NOW | RTLD_LOCAL);
  printf("dlopen %d err %d\n", h == nullptr, dlerror() != nullptr);
  return 0;
}
