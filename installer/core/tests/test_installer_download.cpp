// OkayInstaller core: the real download transfer (HttpTransfer, our own HTTP client) against a small HTTP/1.1 server
// on 127.0.0.1 written here on plain sockets (RFC 9110 range requests: 206 with Content-Range, ETag). No outside host.
//   pause half-way and resume with a Range request; a "restart" (a new queue) that continues a part left on disk;
//   retries after 503 answers; a file whose bytes do not match its SHA-256 is refused and nothing is kept; a 404 fails.
// Written for this repository.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "okayinstall/Download.hpp"

using namespace okayinstall;

static int g_fail = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static const std::size_t kSize = 3u << 20;
static char ByteAt(std::size_t i) { return char((i * 31u + (i >> 11) * 7u) & 0xff); }

struct LocalServer {
    int fd = -1, port = 0;
    std::thread th;
    std::atomic<bool> stop{false};
    std::mutex mu;
    std::vector<std::string> ranges;   // the Range header of every request ("" = none)
    int fail503 = 0;                   // answer this many requests with 503 first
    bool corrupt = false;
    int chunkDelayMs = 2;              // a pause after every 64 KB, so a pause can land half-way

    void Start() {
        fd = ::socket(AF_INET, SOCK_STREAM, 0);
        int one = 1;
        ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        ::bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof a);
        socklen_t len = sizeof a;
        ::getsockname(fd, reinterpret_cast<sockaddr*>(&a), &len);
        port = ntohs(a.sin_port);
        ::listen(fd, 16);
        th = std::thread([this] { Loop(); });
    }
    void Stop() {
        stop = true;
        ::shutdown(fd, SHUT_RDWR);
        ::close(fd);
        if (th.joinable()) th.join();
    }
    static bool SendAll(int c, const char* p, std::size_t n) {
        while (n) {
            const ssize_t k = ::send(c, p, n, MSG_NOSIGNAL);
            if (k <= 0) return false;
            p += k;
            n -= std::size_t(k);
        }
        return true;
    }
    void Loop() {
        while (!stop) {
            const int c = ::accept(fd, nullptr, nullptr);
            if (c < 0) return;
            Serve(c);
            ::close(c);
        }
    }
    void Serve(int c) {
        std::string head;
        char buf[2048];
        while (head.find("\r\n\r\n") == std::string::npos) {
            const ssize_t k = ::recv(c, buf, sizeof buf, 0);
            if (k <= 0) return;
            head.append(buf, std::size_t(k));
        }
        std::string range;
        for (std::size_t at = head.find("\r\n"); at != std::string::npos && at + 2 < head.size();) {
            const std::size_t end = head.find("\r\n", at + 2);
            const std::string line = head.substr(at + 2, end - at - 2);
            if (line.size() > 6 && strncasecmp(line.c_str(), "range:", 6) == 0) range = line.substr(6);
            at = end;
        }
        while (!range.empty() && range[0] == ' ') range.erase(0, 1);
        {
            std::lock_guard<std::mutex> lk(mu);
            ranges.push_back(range);
        }
        const std::string path = head.substr(head.find(' ') + 1, head.find(' ', head.find(' ') + 1) - head.find(' ') - 1);
        if (path != "/file.bin") {
            const std::string r = "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            SendAll(c, r.data(), r.size());
            return;
        }
        {
            std::lock_guard<std::mutex> lk(mu);
            if (fail503 > 0) {
                --fail503;
                const std::string r = "HTTP/1.1 503 Busy\r\nContent-Length: 0\r\nRetry-After: 0\r\nConnection: close\r\n\r\n";
                SendAll(c, r.data(), r.size());
                return;
            }
        }
        std::size_t from = 0;
        if (range.rfind("bytes=", 0) == 0) from = std::size_t(std::strtoull(range.c_str() + 6, nullptr, 10));
        std::string r;
        if (from > 0 && from < kSize) {
            r = "HTTP/1.1 206 Partial Content\r\nContent-Range: bytes " + std::to_string(from) + "-" + std::to_string(kSize - 1) + "/" +
                std::to_string(kSize) + "\r\n";
        } else {
            from = 0;
            r = "HTTP/1.1 200 OK\r\n";
        }
        r += "Content-Length: " + std::to_string(kSize - from) + "\r\nETag: \"v1\"\r\nAccept-Ranges: bytes\r\nConnection: close\r\n\r\n";
        if (!SendAll(c, r.data(), r.size())) return;
        std::string chunk;
        for (std::size_t at = from; at < kSize;) {
            const std::size_t n = std::min<std::size_t>(64 * 1024, kSize - at);
            chunk.resize(n);
            for (std::size_t i = 0; i < n; ++i) chunk[i] = corrupt ? 'X' : ByteAt(at + i);
            if (!SendAll(c, chunk.data(), n)) return;
            at += n;
            if (chunkDelayMs) std::this_thread::sleep_for(std::chrono::milliseconds(chunkDelayMs));
        }
    }
};

static std::string Sha(const std::string& s, const fs::path& tmp) {
    std::ofstream(tmp, std::ios::binary) << s;
    std::string h;
    HashFile(tmp, h);
    fs::remove(tmp);
    return h;
}

int main() {
    const fs::path dir = fs::temp_directory_path() / ("okayinstall-dl-" + RandomTag());
    fs::create_directories(dir);
    std::string body(kSize, '\0');
    for (std::size_t i = 0; i < kSize; ++i) body[i] = ByteAt(i);
    const std::string sha = Sha(body, dir / "tmp");

    LocalServer srv;
    srv.Start();
    const std::string base = "http://127.0.0.1:" + std::to_string(srv.port);
    DownloadItem it;
    it.url = base + "/file.bin";
    it.sha256 = sha;
    it.size = kSize;
    it.dest = dir / "staging" / "file.bin";

    // 1. Pause half-way: the part stays; resume asks for the rest with a Range request.
    {
        DownloadOptions opt;
        Downloader* self = nullptr;
        opt.progress = [&](std::uint64_t done, std::uint64_t) { if (done >= kSize / 2 && self) self->Pause(); };
        Downloader d(HttpTransfer(), opt);
        self = &d;
        DownloadReport r = d.Run({it});
        std::error_code ec;
        const auto part = fs::file_size(PartPathFor(it.dest), ec);
        CHECK(r.paused && r.states[0] == ItemState::Partial);
        CHECK(!ec && part > 0 && part < kSize);
        CHECK(!fs::exists(it.dest));
        self = nullptr;
        d.Unpause();
        srv.ranges.clear();
        r = d.Run({it});
        CHECK(r.AllDone());
        CHECK(r.resumedFrom[0] == part);
        CHECK(!srv.ranges.empty() && srv.ranges[0] == "bytes=" + std::to_string(part) + "-");
        std::string got;
        CHECK(HashFile(it.dest, got) && got == sha);
        CHECK(!fs::exists(PartPathFor(it.dest)));
        std::printf("pause at %zu bytes, resumed with %s\n", std::size_t(part), srv.ranges.empty() ? "?" : srv.ranges[0].c_str());
    }
    // 2. A part left by an earlier run (a crash, a closed installer): a new queue continues it.
    {
        fs::remove(it.dest);
        std::ofstream(PartPathFor(it.dest), std::ios::binary) << body.substr(0, 1000000);
        Downloader d(HttpTransfer());
        srv.ranges.clear();
        const DownloadReport r = d.Run({it});
        CHECK(r.AllDone() && r.resumedFrom[0] == 1000000);
        CHECK(!srv.ranges.empty() && srv.ranges[0] == "bytes=1000000-");
    }
    // 3. Retries: two 503 answers, then the file.
    {
        fs::remove(it.dest);
        srv.fail503 = 2;
        DownloadOptions opt;
        opt.sleep = [](int) {};
        Downloader d(HttpTransfer(), opt);
        const DownloadReport r = d.Run({it});
        CHECK(r.AllDone());
        std::string got;
        CHECK(HashFile(it.dest, got) && got == sha);
    }
    // 4. Wrong bytes: refused, nothing kept (neither the file nor its part).
    {
        fs::remove(it.dest);
        srv.corrupt = true;
        srv.chunkDelayMs = 0;
        DownloadOptions opt;
        opt.sleep = [](int) {};
        Downloader d(HttpTransfer(), opt);
        const DownloadReport r = d.Run({it});
        CHECK(r.states[0] == ItemState::Failed && r.errors[0].find("SHA-256") != std::string::npos);
        CHECK(!fs::exists(it.dest) && !fs::exists(PartPathFor(it.dest)));
        srv.corrupt = false;
    }
    // 5. Not on the server: fails without retrying for ever.
    {
        DownloadItem missing = it;
        missing.url = base + "/nope.bin";
        missing.dest = dir / "staging" / "nope.bin";
        DownloadOptions opt;
        opt.sleep = [](int) {};
        Downloader d(HttpTransfer(), opt);
        const DownloadReport r = d.Run({missing});
        CHECK(r.states[0] == ItemState::Failed && r.attempts[0] == 1 && r.errors[0].find("404") != std::string::npos);
    }
    srv.Stop();
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("installer_download: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
