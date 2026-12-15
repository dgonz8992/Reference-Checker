#pragma once
#include <juce_core/juce_core.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <array>

namespace CaptureProtocol
{
constexpr int port = 43822, maxFrames = 256;
constexpr uint32_t magic = 0x52434150, version = 1;
struct Header
{
    uint32_t signature = magic, protocol = version, frames = 0, sequence = 0;
    double sampleRate = 48000;
    int32_t status = 0; // 0: running; non-zero: setup error
    uint32_t reserved = 0;
};
static_assert(sizeof(Header) == 32);
struct Packet { Header header; std::array<float, maxFrames * 2> audio {}; };
inline double now() { return juce::Time::getMillisecondCounterHiRes(); }
inline juce::File tokenFile()
{
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("Application Support/Reference Check/capture.token");
}
inline juce::String token(bool create)
{
    const auto file = tokenFile();
    if (create && !file.existsAsFile())
    {
        file.getParentDirectory().createDirectory();
        std::array<unsigned char, 32> random {};
        ::arc4random_buf(random.data(), random.size());
        const auto value = juce::String::toHexString(random.data(), static_cast<int>(random.size()), 0);
        const int fd = ::open(file.getFullPathName().toRawUTF8(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
        if (fd >= 0) { const auto result = ::write(fd, value.toRawUTF8(), 64); ::close(fd); if (result != 64) file.deleteFile(); }
    }
    struct stat info {};
    if (::lstat(file.getFullPathName().toRawUTF8(), &info) != 0 || !S_ISREG(info.st_mode)
        || info.st_uid != ::getuid() || (info.st_mode & 0077) != 0) return {};
    const auto value = file.loadFileAsString().trim();
    return value.length() == 64 && value.containsOnly("0123456789abcdefABCDEF") ? value : juce::String{};
}
inline void timeouts(juce::StreamingSocket& socket)
{
    const timeval timeout { 0, 100000 };
    const int one = 1;
    ::setsockopt(socket.getRawSocketHandle(), SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
    ::setsockopt(socket.getRawSocketHandle(), SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    ::setsockopt(socket.getRawSocketHandle(), SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
}
inline bool write(juce::StreamingSocket& socket, const void* data, int bytes)
{
    auto* pointer = static_cast<const char*>(data);
    while (bytes > 0)
    {
        if (socket.waitUntilReady(false, 100) != 1) return false;
        const auto sent = socket.write(pointer, bytes);
        if (sent <= 0) return false;
        pointer += sent; bytes -= sent;
    }
    return true;
}
inline bool read(juce::StreamingSocket& socket, void* data, int bytes, juce::Thread& thread, int timeoutMs = 500)
{
    auto* pointer = static_cast<char*>(data);
    const auto deadline = now() + timeoutMs;
    while (bytes > 0 && !thread.threadShouldExit() && now() < deadline)
    {
        if (socket.waitUntilReady(true, 20) != 1) continue;
        const auto received = socket.read(pointer, bytes, false);
        if (received <= 0) return false;
        pointer += received; bytes -= received;
    }
    return bytes == 0;
}
inline bool valid(const Header& header)
{
    return header.signature == magic && header.protocol == version && header.frames <= maxFrames
        && std::isfinite(header.sampleRate) && header.sampleRate >= 8000 && header.sampleRate <= 192000;
}
}
