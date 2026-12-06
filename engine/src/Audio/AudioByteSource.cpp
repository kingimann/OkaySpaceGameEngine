// The byte sources the incremental audio decoders read from (AudioByteSource.hpp): a block of memory or a file read on
// demand. Standard library only, so the comparison tests of the OkayScript decoder ports
// (tests/okayscript_compare/interop/flac_compare.cpp, wav_stream_compare.cpp) can include it. Moved unchanged from
// AudioStream.cpp. Our own code.
#include "okay/Audio/AudioByteSource.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace okay {

namespace {

class PointerSource : public AudioByteSource {
public:
    PointerSource(const unsigned char* d, std::size_t n) : d_(d), n_(d ? n : 0) {}
    std::uint64_t Size() const override { return n_; }
    std::size_t Read(std::uint64_t off, void* dst, std::size_t n) override {
        if (off >= n_ || !dst) return 0;
        n = static_cast<std::size_t>(std::min<std::uint64_t>(n, n_ - off));
        std::memcpy(dst, d_ + off, n);
        return n;
    }
private:
    const unsigned char* d_;
    std::size_t n_;
};

class MemorySource : public PointerSource {
public:
    explicit MemorySource(std::shared_ptr<const std::vector<unsigned char>> b)
        : PointerSource(b ? b->data() : nullptr, b ? b->size() : 0), keep_(std::move(b)) {}
private:
    std::shared_ptr<const std::vector<unsigned char>> keep_;
};

class FileSource : public AudioByteSource {
public:
    ~FileSource() override { if (f_) std::fclose(f_); }
    bool Open(const std::string& path, std::string* error) {
        f_ = std::fopen(path.c_str(), "rb");
        if (!f_) { if (error) *error = "cannot open " + path; return false; }
        if (std::fseek(f_, 0, SEEK_END) != 0) { if (error) *error = "cannot read " + path; return false; }
        const long len = std::ftell(f_);
        if (len < 0 || len >= 0x7fffffffL) { if (error) *error = "file is empty or over 2 GB: " + path; return false; }
        size_ = static_cast<std::uint64_t>(len);
        return true;
    }
    std::uint64_t Size() const override { return size_; }
    std::size_t Read(std::uint64_t off, void* dst, std::size_t n) override {
        if (!f_ || off >= size_ || !dst) return 0;
        n = static_cast<std::size_t>(std::min<std::uint64_t>(n, size_ - off));
        if (std::fseek(f_, static_cast<long>(off), SEEK_SET) != 0) return 0;
        return std::fread(dst, 1, n, f_);
    }
private:
    std::FILE* f_ = nullptr;
    std::uint64_t size_ = 0;
};

} // namespace

std::shared_ptr<AudioByteSource> AudioByteSource::FromPointer(const unsigned char* data, std::size_t size) {
    return std::make_shared<PointerSource>(data, size);
}
std::shared_ptr<AudioByteSource> AudioByteSource::FromMemory(std::shared_ptr<const std::vector<unsigned char>> bytes) {
    return std::make_shared<MemorySource>(std::move(bytes));
}
std::shared_ptr<AudioByteSource> AudioByteSource::FromFile(const std::string& path, std::string* error) {
    auto f = std::make_shared<FileSource>();
    if (!f->Open(path, error)) return nullptr;
    return f;
}

} // namespace okay
