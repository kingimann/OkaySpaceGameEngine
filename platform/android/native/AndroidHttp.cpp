// okay::http's platform client on Android (NativeHttp.hpp PlatformClient): HTTPS through the phone's own stack,
// java.net.URL.openConnection() -> HttpURLConnection (HttpsURLConnection for https), called through JNI. The platform's
// certificate and host-name checks apply as they are: nothing here installs a TrustManager, a HostnameVerifier or an
// SSLSocketFactory. An app cannot load the platform's BoringSSL itself, so our own client's TLS (dlopen of libssl) has no TLS
// here; this is the HTTPS path of every Android build.
//
// The contract is RequestEx's: method, "Name: value" header lines, a body or a body file (fixed-length streaming), the answer
// streamed to a file (Range: bytes=N- plus If-Range on a resume; a 206 appends, a 200 starts the file again), If-None-Match /
// If-Modified-Since with a 304 that leaves the file alone, connect / read time limits plus a whole-call limit, a size cap, a
// progress callback and a cancel check between reads, followRedirects, and the answer's status line and headers as text with
// its ETag and Last-Modified. A download asks for "Accept-Encoding: identity", so byte ranges mean the file's own bytes
// (in-memory answers are unzipped by HttpURLConnection itself). It blocks the calling thread, which ScopedEnv attaches to the
// Java VM for the call (and detaches when it was not attached before). Never on Android's UI thread.
//
// What HttpURLConnection does not offer: a redirect count limit (Android's limit applies), cookies for one call
// (RequestOptions::cookies: none are kept), Brotli. maybeSent: false only for failures that happen before any request
// byte can have left (an unknown host, a refused connection, a TLS or certificate failure, a bad address); anything later
// says the request may have arrived.
//
// Written by us from the JNI specification and Google's reference for java.net.URL, java.net.HttpURLConnection
// (setRequestMethod, setConnectTimeout, setReadTimeout, setInstanceFollowRedirects, setUseCaches, addRequestProperty,
// setDoOutput, setFixedLengthStreamingMode(long), getOutputStream, getResponseCode, getHeaderFieldKey / getHeaderField(int),
// getHeaderField(String), getInputStream, getErrorStream, getURL, disconnect), java.io.InputStream.read(byte[]) and
// java.io.OutputStream.write(byte[], int, int), and RFC 9110 (ranges, validators) and RFC 7232 (conditional requests).
// No other project's code. Android only.
#include "AndroidJni.hpp"
#include "okay/Platform/NativeHttp.hpp"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace okay::android::jni {
namespace {

namespace oh = okay::http;
using Clock = std::chrono::steady_clock;

constexpr jsize kChunk = 64 * 1024;

std::string Lower(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
    return s;
}

bool StartsWithNoCase(const std::string& s, const char* prefix) {
    const std::string p = prefix;
    return s.size() >= p.size() && Lower(s.substr(0, p.size())) == p;
}

/// The exception classes that mean no request byte can have reached the server.
bool BeforeSend(const std::string& cls) {
    return cls == "java.net.UnknownHostException" || cls == "java.net.ConnectException" || cls == "java.net.NoRouteToHostException" ||
           cls == "java.net.MalformedURLException" || cls == "java.net.PortUnreachableException" ||
           cls == "javax.net.ssl.SSLHandshakeException" || cls == "javax.net.ssl.SSLPeerUnverifiedException" ||
           cls == "java.security.cert.CertificateException" || cls == "java.security.cert.CertPathValidatorException";
}

/// Our error words (the own client's and WinHTTP's: "dns", "connect", "tls", "timeout", "io") for a Java exception class.
const char* Kind(const std::string& cls) {
    if (cls == "java.net.UnknownHostException") return "dns";
    if (cls == "java.net.ConnectException" || cls == "java.net.NoRouteToHostException" || cls == "java.net.PortUnreachableException") return "connect";
    if (cls.rfind("javax.net.ssl.", 0) == 0 || cls.rfind("java.security.cert.", 0) == 0) return "tls";
    if (cls == "java.net.SocketTimeoutException") return "timeout";
    if (cls == "java.net.MalformedURLException") return "bad-url";
    if (cls == "java.net.ProtocolException") return "bad-request";
    return "io";
}

uint64_t ParseU64(const std::string& t, bool& ok) {
    uint64_t v = 0;
    ok = !t.empty() && t.size() < 20;
    for (char c : t) { if (c < '0' || c > '9') { ok = false; break; } v = v * 10 + (uint64_t)(c - '0'); }
    return v;
}

/// The complete size in "bytes A-B/N" (Content-Range); 0 when it is not given or is "*".
uint64_t RangeTotal(const std::string& cr) {
    const size_t slash = cr.rfind('/');
    if (slash == std::string::npos) return 0;
    std::string n = cr.substr(slash + 1);
    while (!n.empty() && (n.back() == ' ' || n.back() == '\r')) n.pop_back();
    bool ok = false;
    const uint64_t v = ParseU64(n, ok);
    return ok ? v : 0;
}

/// One request on one HttpURLConnection. Every local reference lives in the caller's local frame.
class Call {
public:
    Call(JNIEnv* e, const oh::RequestOptions& ro) : e_(e), ro_(ro), t0_(Clock::now()) {}

    oh::ExResult Run(const std::string& method, const std::string& url, const std::vector<std::string>& headers,
                     const std::string& body, const std::string& bodyFile, const std::string& outFile) {
        if (!StartsWithNoCase(url, "http://") && !StartsWithNoCase(url, "https://")) return Fail("bad-url", "only http and https");
        std::string payload = body;
        if (!bodyFile.empty()) {
            std::ifstream f(bodyFile, std::ios::binary);
            if (!f) return Fail("io", "cannot read the body file");
            std::stringstream ss; ss << f.rdbuf(); payload = ss.str();
        }
        const int connectMs = ro_.connectMs > 0 ? ro_.connectMs : 8000;
        const int ioMs = ro_.ioMs > 0 ? ro_.ioMs : 30000;
        totalMs_ = ro_.totalMs > 0 ? ro_.totalMs : 15 * 60 * 1000;

        // URL u = new URL(url); HttpURLConnection c = (HttpURLConnection) u.openConnection();
        jclass urlC = Cls("java/net/URL");
        jmethodID urlCtor = Mid(urlC, "<init>", "(Ljava/lang/String;)V");
        jmethodID open = Mid(urlC, "openConnection", "()Ljava/net/URLConnection;");
        hucC_ = Cls("java/net/HttpURLConnection");
        if (!urlCtor || !open || !hucC_) return Fail("no-client", "java.net.URL or HttpURLConnection is missing");
        jobject u = e_->NewObject(urlC, urlCtor, NewStringUtf8(e_, url));
        if (Thrown()) return FailThrown("new URL");
        conn_ = e_->CallObjectMethod(u, open);
        if (Thrown()) return FailThrown("openConnection");
        if (!conn_ || !e_->IsInstanceOf(conn_, hucC_)) return Fail("bad-url", "not an HTTP address");

        jmethodID setMethod = Mid(hucC_, "setRequestMethod", "(Ljava/lang/String;)V");
        jmethodID setConnect = Mid(hucC_, "setConnectTimeout", "(I)V");
        jmethodID setRead = Mid(hucC_, "setReadTimeout", "(I)V");
        jmethodID setFollow = Mid(hucC_, "setInstanceFollowRedirects", "(Z)V");
        jmethodID setCaches = Mid(hucC_, "setUseCaches", "(Z)V");
        jmethodID addProp = Mid(hucC_, "addRequestProperty", "(Ljava/lang/String;Ljava/lang/String;)V");
        if (!setMethod || !setConnect || !setRead || !setFollow || !setCaches || !addProp) return Fail("no-client", "HttpURLConnection lacks a method");
        e_->CallVoidMethod(conn_, setMethod, e_->NewStringUTF(method.c_str()));
        if (Thrown()) return FailThrown("setRequestMethod");
        e_->CallVoidMethod(conn_, setConnect, (jint)connectMs);
        e_->CallVoidMethod(conn_, setRead, (jint)(ioMs < totalMs_ ? ioMs : totalMs_));
        e_->CallVoidMethod(conn_, setFollow, (jboolean)(ro_.followRedirects ? JNI_TRUE : JNI_FALSE));
        e_->CallVoidMethod(conn_, setCaches, (jboolean)JNI_FALSE);
        if (Thrown()) return FailThrown("options");

        // The header lines, then what the options add (as the own client does).
        bool hasEncoding = false;
        auto add = [&](const std::string& name, const std::string& value) {
            e_->CallVoidMethod(conn_, addProp, NewStringUtf8(e_, name), NewStringUtf8(e_, value));
            return !Thrown();
        };
        for (const std::string& raw : headers) {
            const std::string line = oh::CleanHeaderLine(raw);
            const size_t colon = line.find(':');
            if (colon == std::string::npos || colon == 0) continue;
            std::string name = line.substr(0, colon), value = line.substr(colon + 1);
            while (!name.empty() && (name.back() == ' ' || name.back() == '\t')) name.pop_back();
            while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) value.erase(0, 1);
            if (Lower(name) == "accept-encoding") hasEncoding = true;
            if (!add(name, value)) return FailThrown("header " + name);
        }
        const bool toFile = !outFile.empty() && method != "HEAD";
        if (toFile && !hasEncoding && !add("Accept-Encoding", "identity")) return FailThrown("header");
        if (ro_.resumeFrom > 0 && toFile) {
            if (!add("Range", "bytes=" + std::to_string(ro_.resumeFrom) + "-")) return FailThrown("header");
            if (!ro_.ifRange.empty() && !add("If-Range", oh::CleanHeaderLine(ro_.ifRange))) return FailThrown("header");
        }
        if (!ro_.ifNoneMatch.empty() && !add("If-None-Match", oh::CleanHeaderLine(ro_.ifNoneMatch))) return FailThrown("header");
        if (!ro_.ifModifiedSince.empty() && !add("If-Modified-Since", oh::CleanHeaderLine(ro_.ifModifiedSince))) return FailThrown("header");

        // The body: fixed-length streaming, written in chunks.
        const bool sendsBody = !payload.empty() || method == "POST" || method == "PUT" || method == "PATCH";
        if (sendsBody) {
            jmethodID setOut = Mid(hucC_, "setDoOutput", "(Z)V");
            jmethodID fixed = Mid(hucC_, "setFixedLengthStreamingMode", "(J)V");
            jmethodID getOut = Mid(hucC_, "getOutputStream", "()Ljava/io/OutputStream;");
            if (!setOut || !fixed || !getOut) return Fail("no-client", "HttpURLConnection cannot send a body");
            e_->CallVoidMethod(conn_, setOut, (jboolean)JNI_TRUE);
            e_->CallVoidMethod(conn_, fixed, (jlong)payload.size());
            if (Thrown()) return FailThrown("body setup");
            jobject os = e_->CallObjectMethod(conn_, getOut);   // connects (and may send the head)
            if (Thrown() || !os) return FailThrown("connect");
            jclass osC = e_->GetObjectClass(os);
            jmethodID write = Mid(osC, "write", "([BII)V");
            jmethodID close = Mid(osC, "close", "()V");
            if (!write || !close) return Fail("no-client", "OutputStream lacks write");
            jbyteArray buf = e_->NewByteArray(kChunk);
            if (!buf) { e_->ExceptionClear(); return Fail("io", "out of memory"); }
            for (size_t off = 0; off < payload.size();) {
                const jsize n = (jsize)(payload.size() - off < (size_t)kChunk ? payload.size() - off : (size_t)kChunk);
                e_->SetByteArrayRegion(buf, 0, n, reinterpret_cast<const jbyte*>(payload.data() + off));
                e_->CallVoidMethod(os, write, buf, (jint)0, (jint)n);
                mayHaveSent_ = true;
                if (Thrown()) return FailThrown("send");
                off += (size_t)n;
                if (Stop()) return Stopped();
            }
            e_->CallVoidMethod(os, close);
            if (Thrown()) return FailThrown("send");
            e_->DeleteLocalRef(buf);
        }

        // The answer's status (this sends the request when nothing did yet, and reads the head).
        jmethodID code = Mid(hucC_, "getResponseCode", "()I");
        if (!code) return Fail("no-client", "no getResponseCode");
        const jint status = e_->CallIntMethod(conn_, code);
        if (Thrown()) return FailThrown("answer");
        mayHaveSent_ = true;
        if (status < 0) return Fail("bad-response", "no HTTP status line");
        r_.status = status;
        r_.answerStatus = status;
        ReadHead();
        if (Stop()) return Stopped();

        // The body.
        if (method == "HEAD" || status == 304 || status == 204 || (status >= 100 && status < 200)) {
            r_.notModified = status == 304;
            CloseQuietly();
            r_.reached = true;
            return r_;
        }
        jmethodID getIn = Mid(hucC_, status >= 400 ? "getErrorStream" : "getInputStream", "()Ljava/io/InputStream;");
        jobject in = getIn ? e_->CallObjectMethod(conn_, getIn) : nullptr;
        if (Thrown()) return FailThrown("body");
        const bool fileOk = status == 200 || status == 206;
        const bool writeFile = toFile && (fileOk || !ro_.fileOnSuccessOnly);
        std::ofstream file;
        uint64_t base = 0;
        if (writeFile) {
            const bool append = status == 206 && ro_.resumeFrom > 0;
            file.open(outFile, std::ios::binary | (append ? std::ios::app : std::ios::trunc));
            if (!file) { r_.writeFailed = true; return Fail("write-failed", "cannot open the output file"); }
            base = append ? ro_.resumeFrom : 0;
            r_.resumed = append;
        }
        const uint64_t cap = ro_.maxBytes ? ro_.maxBytes : (toFile ? (8ull << 30) : (64ull << 20));
        uint64_t done = 0;
        if (in) {
            jclass inC = e_->GetObjectClass(in);
            jmethodID read = Mid(inC, "read", "([B)I");
            jmethodID close = Mid(inC, "close", "()V");
            if (!read) return Fail("no-client", "InputStream lacks read");
            jbyteArray buf = e_->NewByteArray(kChunk);
            if (!buf) { e_->ExceptionClear(); return Fail("io", "out of memory"); }
            std::vector<char> chunk((size_t)kChunk);
            for (;;) {
                if (Stop()) return Stopped();
                const jint n = e_->CallIntMethod(in, read, buf);
                if (Thrown()) return FailThrown("body");
                if (n < 0) break;
                if (n == 0) continue;
                e_->GetByteArrayRegion(buf, 0, n, reinterpret_cast<jbyte*>(chunk.data()));
                done += (uint64_t)n;
                if (done > cap) return Fail("too-large", "the answer is larger than " + std::to_string(cap) + " bytes");
                if (writeFile) {
                    file.write(chunk.data(), n);
                    if (!file) { r_.writeFailed = true; return Fail("write-failed", "the output file could not be written"); }
                } else if (!toFile) {
                    r_.body.append(chunk.data(), (size_t)n);
                }   // (a failed download's error page is read and dropped)
                if (ro_.progress && !ro_.progress(base + done, r_.totalSize)) { cancelled_ = true; return Stopped(); }
            }
            if (close) { e_->CallVoidMethod(in, close); Thrown(); }
            e_->DeleteLocalRef(buf);
        }
        if (writeFile) {
            file.flush();
            if (!file) { r_.writeFailed = true; return Fail("write-failed", "the output file could not be written"); }
            file.close();
        }
        r_.reached = true;
        return r_;
    }

private:
    JNIEnv* e_;
    const oh::RequestOptions& ro_;
    Clock::time_point t0_;
    int totalMs_ = 0;
    jclass hucC_ = nullptr;
    jobject conn_ = nullptr;
    oh::ExResult r_;
    std::string thrownText_, thrownClass_;
    bool mayHaveSent_ = false, cancelled_ = false;

    jclass Cls(const char* name) {
        jclass c = e_->FindClass(name);
        if (e_->ExceptionCheck()) { e_->ExceptionClear(); return nullptr; }
        return c;
    }
    jmethodID Mid(jclass c, const char* name, const char* sig) {
        if (!c) return nullptr;
        jmethodID m = e_->GetMethodID(c, name, sig);
        if (e_->ExceptionCheck()) { e_->ExceptionClear(); return nullptr; }
        return m;
    }
    bool Thrown() { return TakeException(e_, &thrownText_, &thrownClass_); }

    oh::ExResult Fail(const std::string& kind, const std::string& why) {
        r_.reached = false;
        r_.error = kind + ": " + why;
        r_.maybeSent = mayHaveSent_;
        Disconnect();
        return r_;
    }
    oh::ExResult FailThrown(const std::string& step) {
        const bool before = !mayHaveSent_ && BeforeSend(thrownClass_);
        if (!before) mayHaveSent_ = true;
        return Fail(Kind(thrownClass_), step + ": " + thrownText_);
    }
    /// Cancelled, or the whole call's time is up.
    bool Stop() {
        if (ro_.cancel && ro_.cancel()) { cancelled_ = true; return true; }
        return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0_).count() > totalMs_;
    }
    oh::ExResult Stopped() {
        return cancelled_ ? Fail("cancelled", "the caller stopped the request")
                          : Fail("timeout", "the whole call took longer than " + std::to_string(totalMs_) + " ms");
    }
    void Disconnect() {
        if (!conn_ || !hucC_) return;
        if (jmethodID d = Mid(hucC_, "disconnect", "()V")) { e_->CallVoidMethod(conn_, d); e_->ExceptionClear(); }
        conn_ = nullptr;
    }
    /// A finished answer with no body to read: close its stream so the connection can be used again.
    void CloseQuietly() {
        jmethodID getIn = Mid(hucC_, "getInputStream", "()Ljava/io/InputStream;");
        jobject in = getIn ? e_->CallObjectMethod(conn_, getIn) : nullptr;
        if (e_->ExceptionCheck()) { e_->ExceptionClear(); return; }
        if (!in) return;
        if (jmethodID c = Mid(e_->GetObjectClass(in), "close", "()V")) { e_->CallVoidMethod(in, c); e_->ExceptionClear(); }
    }
    /// The status line and header fields as text, the validators, the sizes and the final address.
    void ReadHead() {
        jmethodID key = Mid(hucC_, "getHeaderFieldKey", "(I)Ljava/lang/String;");
        jmethodID val = Mid(hucC_, "getHeaderField", "(I)Ljava/lang/String;");
        std::string head, contentRange, contentLength;
        if (key && val) {
            for (jint i = 0; i < 512; ++i) {
                jstring k = (jstring)e_->CallObjectMethod(conn_, key, i);
                if (Thrown()) break;
                jstring v = (jstring)e_->CallObjectMethod(conn_, val, i);
                if (Thrown()) break;
                if (!v) { if (k) e_->DeleteLocalRef(k); break; }
                const std::string ks = k ? StringUtf8(e_, k) : std::string(), vs = StringUtf8(e_, v);
                if (k) e_->DeleteLocalRef(k);
                e_->DeleteLocalRef(v);
                if (i == 0 && ks.empty()) { head = vs + "\r\n" + head; continue; }   // the status line
                if (ks.empty()) continue;
                head += ks + ": " + vs + "\r\n";
                const std::string lk = Lower(ks);
                if (lk == "etag") r_.etag = vs;
                else if (lk == "last-modified") r_.lastModified = vs;
                else if (lk == "content-range") contentRange = vs;
                else if (lk == "content-length") contentLength = vs;
            }
        }
        if (head.rfind("HTTP/", 0) != 0) head = "HTTP/1.1 " + std::to_string(r_.status) + "\r\n" + head;
        r_.rawHead = head + "\r\n";
        if (r_.status == 206) r_.totalSize = RangeTotal(contentRange);
        else if (!contentLength.empty()) { bool ok = false; const uint64_t n = ParseU64(contentLength, ok); if (ok) r_.totalSize = n; }
        if (jmethodID gu = Mid(hucC_, "getURL", "()Ljava/net/URL;")) {
            jobject fu = e_->CallObjectMethod(conn_, gu);
            if (!Thrown() && fu) {
                if (jmethodID ts = Mid(e_->GetObjectClass(fu), "toString", "()Ljava/lang/String;")) {
                    jstring s = (jstring)e_->CallObjectMethod(fu, ts);
                    if (!Thrown() && s) r_.finalUrl = StringUtf8(e_, s);
                }
            }
        }
    }
};

} // namespace

oh::ExResult HttpRequestEx(const std::string& method, const std::string& url, const std::vector<std::string>& headers,
                           const std::string& body, const std::string& bodyFile, const std::string& outFile,
                           const oh::RequestOptions& ro) {
    ScopedEnv env;
    JNIEnv* e = env.get();
    oh::ExResult r;
    if (!e) { r.error = "no-client: this thread could not join the Java VM"; return r; }
    if (e->PushLocalFrame(256) != 0) { e->ExceptionClear(); r.error = "no-client: out of JNI local references"; return r; }
    Call call(e, ro);
    r = call.Run(method, url, headers, body, bodyFile, outFile);
    e->PopLocalFrame(nullptr);
    return r;
}

} // namespace okay::android::jni
