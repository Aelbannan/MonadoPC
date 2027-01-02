// See update_checker.hpp. Only needs the standard library and the system, so that
// MONADO_UPDATE_CHECKER_TEST can build it alone, with the tests at the end of the file.
//
// The request is made by WinHTTP on Windows and by the curl program elsewhere: macOS always has it,
// and nearly every Linux. That needs no TLS library, and a child process can be stopped at any time.

#include "update_checker.hpp"

#include <monado_version.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#elif !defined(__ANDROID__)
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#if !defined(POSIX_SPAWN_CLOEXEC_DEFAULT)
#include <sys/syscall.h>
#endif
extern char** environ;
#endif

namespace monado {
namespace update {
namespace {

using Clock = std::chrono::steady_clock;

constexpr const char* kLatestRelease =
    "https://api.github.com/repos/Aelbannan/ReplicaMonado/releases/latest";
constexpr const char* kUserAgent = "ReplicaMonado/" MONADO_VERSION_STRING; // GitHub wants one

constexpr int kTimeoutSeconds = 5;
constexpr size_t kMaxResponseSize = 1024 * 1024;

// ---------------------------------------------------------------------------
// JSON: checks all of a text, but keeps only strings of the outermost object
// ---------------------------------------------------------------------------

class JsonReader {
public:
    explicit JsonReader(const std::string& text)
        : m_pos(text.data()), m_end(text.data() + text.size()) {}

    // Calls onString(key, value) for each member that is a string. False if the text is not one
    // valid object.
    template <typename OnString>
    bool readObject(const OnString& onString) {
        skipSpaces();
        if (!readMembers(0, onString)) {
            return false;
        }
        skipSpaces();
        return m_pos == m_end;
    }

private:
    static constexpr int kMaxDepth = 32;

    void skipSpaces() {
        while (m_pos != m_end &&
               (*m_pos == ' ' || *m_pos == '\t' || *m_pos == '\r' || *m_pos == '\n')) {
            m_pos++;
        }
    }

    bool take(char c) {
        if (m_pos == m_end || *m_pos != c) {
            return false;
        }
        m_pos++;
        return true;
    }

    bool takeWord(const char* word) {
        const size_t length = std::strlen(word);
        if (static_cast<size_t>(m_end - m_pos) < length || std::memcmp(m_pos, word, length) != 0) {
            return false;
        }
        m_pos += length;
        return true;
    }

    template <typename OnString>
    bool readMembers(int depth, const OnString& onString) {
        if (depth > kMaxDepth || !take('{')) {
            return false;
        }
        skipSpaces();
        if (take('}')) {
            return true;
        }
        do {
            std::string key;
            skipSpaces();
            if (!readString(key)) {
                return false;
            }
            skipSpaces();
            if (!take(':')) {
                return false;
            }
            skipSpaces();
            if (m_pos != m_end && *m_pos == '"') {
                std::string value;
                if (!readString(value)) {
                    return false;
                }
                onString(key, value);
            } else if (!skipValue(depth + 1)) {
                return false;
            }
            skipSpaces();
        } while (take(','));
        return take('}');
    }

    bool skipValue(int depth) {
        if (depth > kMaxDepth || m_pos == m_end) {
            return false;
        }
        switch (*m_pos) {
        case '{':
            return readMembers(depth, [](const std::string&, const std::string&) {});
        case '[':
            return skipArray(depth);
        case '"': {
            std::string ignored;
            return readString(ignored);
        }
        case 't':
            return takeWord("true");
        case 'f':
            return takeWord("false");
        case 'n':
            return takeWord("null");
        default:
            return skipNumber();
        }
    }

    bool skipArray(int depth) {
        take('[');
        skipSpaces();
        if (take(']')) {
            return true;
        }
        do {
            skipSpaces();
            if (!skipValue(depth + 1)) {
                return false;
            }
            skipSpaces();
        } while (take(','));
        return take(']');
    }

    bool skipDigits() {
        const char* const start = m_pos;
        while (m_pos != m_end && *m_pos >= '0' && *m_pos <= '9') {
            m_pos++;
        }
        return m_pos != start;
    }

    bool skipNumber() {
        take('-');
        if (!take('0') && !skipDigits()) {
            return false;
        }
        if (take('.') && !skipDigits()) {
            return false;
        }
        if (take('e') || take('E')) {
            if (!take('+')) {
                take('-');
            }
            return skipDigits();
        }
        return true;
    }

    bool readHex4(uint32_t& out) {
        if (m_end - m_pos < 4) {
            return false;
        }
        out = 0;
        for (int i = 0; i < 4; i++) {
            const char c = *m_pos++;
            out <<= 4;
            if (c >= '0' && c <= '9') {
                out |= static_cast<uint32_t>(c - '0');
            } else if (c >= 'a' && c <= 'f') {
                out |= static_cast<uint32_t>(c - 'a' + 10);
            } else if (c >= 'A' && c <= 'F') {
                out |= static_cast<uint32_t>(c - 'A' + 10);
            } else {
                return false;
            }
        }
        return true;
    }

    static void appendUtf8(std::string& out, uint32_t code) {
        if (code < 0x80) {
            out += static_cast<char>(code);
        } else if (code < 0x800) {
            out += static_cast<char>(0xC0 | code >> 6);
            out += static_cast<char>(0x80 | (code & 0x3F));
        } else if (code < 0x10000) {
            out += static_cast<char>(0xE0 | code >> 12);
            out += static_cast<char>(0x80 | (code >> 6 & 0x3F));
            out += static_cast<char>(0x80 | (code & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | code >> 18);
            out += static_cast<char>(0x80 | (code >> 12 & 0x3F));
            out += static_cast<char>(0x80 | (code >> 6 & 0x3F));
            out += static_cast<char>(0x80 | (code & 0x3F));
        }
    }

    bool readEscape(std::string& out) {
        if (m_pos == m_end) {
            return false;
        }
        const char c = *m_pos++;
        switch (c) {
        case '"':
        case '\\':
        case '/':
            out += c;
            return true;
        case 'b':
            out += '\b';
            return true;
        case 'f':
            out += '\f';
            return true;
        case 'n':
            out += '\n';
            return true;
        case 'r':
            out += '\r';
            return true;
        case 't':
            out += '\t';
            return true;
        case 'u':
            break;
        default:
            return false;
        }

        uint32_t code;
        if (!readHex4(code)) {
            return false;
        }
        if (code >= 0xD800 && code < 0xDC00) { // the first half of a pair
            uint32_t low;
            if (!take('\\') || !take('u') || !readHex4(low) || low < 0xDC00 || low > 0xDFFF) {
                return false;
            }
            code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
        } else if (code >= 0xDC00 && code <= 0xDFFF) {
            return false;
        }
        appendUtf8(out, code);
        return true;
    }

    bool readString(std::string& out) {
        if (!take('"')) {
            return false;
        }
        while (m_pos != m_end) {
            const char c = *m_pos++;
            if (c == '"') {
                return true;
            }
            if (static_cast<unsigned char>(c) < 0x20) {
                return false;
            }
            if (c != '\\') {
                out += c;
            } else if (!readEscape(out)) {
                return false;
            }
        }
        return false;
    }

    const char* m_pos;
    const char* m_end;
};

// ---------------------------------------------------------------------------
// Versions
// ---------------------------------------------------------------------------

bool isDigits(const std::string& text) {
    return !text.empty() &&
           std::all_of(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; });
}

std::vector<std::string> split(const std::string& text, char separator) {
    std::vector<std::string> parts;
    size_t start = 0;
    for (;;) {
        const size_t end = text.find(separator, start);
        parts.push_back(text.substr(start, end - start));
        if (end == std::string::npos) {
            return parts;
        }
        start = end + 1;
    }
}

// The identifiers between the dots of a prerelease or of build metadata
bool areIdentifiers(const std::string& text) {
    const std::vector<std::string> parts = split(text, '.');
    return std::all_of(parts.begin(), parts.end(), [](const std::string& part) {
        return !part.empty() && std::all_of(part.begin(), part.end(), [](char c) {
            return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                   c == '-';
        });
    });
}

template <typename T>
int compare(const T& a, const T& b) {
    return a < b ? -1 : b < a ? 1 : 0;
}

int compareIdentifiers(const std::string& a, const std::string& b) {
    const bool aIsNumber = isDigits(a);
    const bool bIsNumber = isDigits(b);
    if (aIsNumber != bIsNumber) {
        return aIsNumber ? -1 : 1;
    }
    if (!aIsNumber) {
        return compare(a, b);
    }
    // Of any length, so not as integers
    const std::string x = a.substr(std::min(a.find_first_not_of('0'), a.size()));
    const std::string y = b.substr(std::min(b.find_first_not_of('0'), b.size()));
    return x.size() != y.size() ? compare(x.size(), y.size()) : compare(x, y);
}

// ---------------------------------------------------------------------------
// The request
// ---------------------------------------------------------------------------

struct Response {
    int httpStatus = 0;
    std::string body;
    std::string error; // not empty if there is no answer
};

#if defined(_WIN32)

struct WinHttpHandle {
    HINTERNET handle = nullptr;
    explicit WinHttpHandle(HINTERNET h) : handle(h) {}
    ~WinHttpHandle() {
        if (handle != nullptr) {
            WinHttpCloseHandle(handle);
        }
    }
    WinHttpHandle(const WinHttpHandle&) = delete;
    WinHttpHandle& operator=(const WinHttpHandle&) = delete;
};

std::string describeError() {
    const DWORD error = GetLastError();
    switch (error) {
    case ERROR_WINHTTP_TIMEOUT:
        return "no answer in time";
    case ERROR_WINHTTP_NAME_NOT_RESOLVED:
    case ERROR_WINHTTP_CANNOT_CONNECT:
        return "cannot reach GitHub";
    default:
        return "network error " + std::to_string(error);
    }
}

Response fetch(const std::string& url, bool, const std::atomic<bool>& cancelled) {
    const Clock::time_point deadline = Clock::now() + std::chrono::seconds(kTimeoutSeconds);
    Response response;

    // The addresses and the version are ASCII
    const std::wstring wideUrl(url.begin(), url.end());
    const std::string userAgent = kUserAgent;
    const std::wstring wideUserAgent(userAgent.begin(), userAgent.end());

    URL_COMPONENTS parts = {};
    parts.dwStructSize = sizeof(parts);
    parts.dwHostNameLength = static_cast<DWORD>(-1);
    parts.dwUrlPathLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(wideUrl.c_str(), 0, 0, &parts)) {
        response.error = "bad address";
        return response;
    }
    const std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
    const std::wstring path(parts.lpszUrlPath, parts.dwUrlPathLength);

    const WinHttpHandle session(WinHttpOpen(wideUserAgent.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (session.handle == nullptr) {
        response.error = cancelled ? "no answer in time" : describeError();
        return response;
    }
    // For each step on its own; the loop below looks at the time of all of them
    constexpr int timeout = kTimeoutSeconds * 1000 / 2;
    WinHttpSetTimeouts(session.handle, timeout, timeout, timeout, timeout);

    const WinHttpHandle connection(WinHttpConnect(session.handle, host.c_str(), parts.nPort, 0));
    const WinHttpHandle request(
        connection.handle == nullptr
            ? nullptr
            : WinHttpOpenRequest(connection.handle, L"GET", path.c_str(), nullptr,
                                 WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                 parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0));
    if (request.handle == nullptr ||
        !WinHttpSendRequest(request.handle, L"Accept: application/vnd.github+json",
                            static_cast<DWORD>(-1), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.handle, nullptr)) {
        response.error = cancelled ? "no answer in time" : describeError();
        return response;
    }

    DWORD status = 0;
    DWORD statusSize = sizeof(status);
    if (!WinHttpQueryHeaders(request.handle,
                             WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize,
                             WINHTTP_NO_HEADER_INDEX)) {
        response.error = cancelled ? "no answer in time" : describeError();
        return response;
    }
    response.httpStatus = static_cast<int>(status);

    for (;;) {
        char buffer[4096];
        DWORD got = 0;
        if (!WinHttpReadData(request.handle, buffer, sizeof(buffer), &got)) {
            response.error = cancelled ? "no answer in time" : describeError();
            return response;
        }
        if (got == 0) {
            return response;
        }
        response.body.append(buffer, got);
        if (cancelled || Clock::now() >= deadline) {
            response.error = "no answer in time";
            return response;
        }
        if (response.body.size() > kMaxResponseSize) {
            response.error = "the answer is too long";
            return response;
        }
    }
}

#elif defined(__ANDROID__)

Response fetch(const std::string&, bool, const std::atomic<bool>&) {
    Response response;
    response.error = "not supported on Android";
    return response;
}

#else

std::string describeCurlError(int exitCode) {
    switch (exitCode) {
    case 5:
    case 6:
    case 7:
        return "cannot reach GitHub";
    case 28:
        return "no answer in time";
    case 63:
        return "the answer is too long";
    case 127:
        return "curl is not installed";
    default:
        return "curl error " + std::to_string(exitCode);
    }
}

// 0, or an error number
int spawnCurl(const std::string& url, bool isTest, int output, pid_t& pid) {
    const std::string timeout = std::to_string(kTimeoutSeconds);
    const std::string maxSize = std::to_string(kMaxResponseSize);
    const char* const protocols = isTest ? "=http,https" : "=https";
    const char* const arguments[] = {
        "curl", "-q", // first: without the user's .curlrc
        "--silent", "--location", "--proto", protocols, "--proto-redir", protocols,
        "--max-time", timeout.c_str(), "--max-filesize", maxSize.c_str(),
        "--user-agent", kUserAgent, "--header", "Accept: application/vnd.github+json",
        "--write-out", "\n%{http_code}", // after the answer
        "--", url.c_str(), nullptr};

    // Not what this thread may have inherited from the game
    sigset_t noSignals;
    sigemptyset(&noSignals);
#ifdef POSIX_SPAWN_CLOEXEC_DEFAULT
    posix_spawn_file_actions_t actions;
    posix_spawnattr_t attributes;
    int error = posix_spawn_file_actions_init(&actions);
    if (error != 0) {
        return error;
    }
    error = posix_spawnattr_init(&attributes);
    if (error != 0) {
        posix_spawn_file_actions_destroy(&actions);
        return error;
    }

    posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&actions, output, STDOUT_FILENO);
    posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);

    posix_spawnattr_setsigmask(&attributes, &noSignals);
    const short flags = POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_CLOEXEC_DEFAULT; // macOS: only the three files above
    posix_spawnattr_setflags(&attributes, flags);

    error = posix_spawnp(&pid, "curl", &actions, &attributes,
                         const_cast<char* const*>(arguments), environ);
    posix_spawnattr_destroy(&attributes);
    posix_spawn_file_actions_destroy(&actions);
    return error;
#else
    // Linux lacks POSIX_SPAWN_CLOEXEC_DEFAULT; fork and close all non-stdio FDs so game FDs never leak into curl.
    const long openMax = sysconf(_SC_OPEN_MAX);
    const int fallbackMaxFd =
        openMax > 3 ? static_cast<int>(std::min<long>(openMax, 1048576L)) : 4096;
    const pid_t child = fork();
    if (child < 0) {
        return errno;
    }
    if (child == 0) {
        sigprocmask(SIG_SETMASK, &noSignals, nullptr);
        const int devNullIn = open("/dev/null", O_RDONLY);
        if (devNullIn >= 0) {
            if (devNullIn != STDIN_FILENO) {
                dup2(devNullIn, STDIN_FILENO);
            }
        }
        if (output != STDOUT_FILENO) {
            dup2(output, STDOUT_FILENO);
        }
        const int devNullOut = open("/dev/null", O_WRONLY);
        if (devNullOut >= 0) {
            if (devNullOut != STDERR_FILENO) {
                dup2(devNullOut, STDERR_FILENO);
            }
        }
        bool closedAll = false;
#ifdef SYS_close_range
        if (syscall(SYS_close_range, 3U, ~0U, 0U) == 0) {
            closedAll = true;
        }
#endif
#if defined(__linux__) && defined(SYS_getdents64)
        if (!closedAll) {
            // Enumerate open FDs directly via raw syscalls (async-signal-safe, no heap allocation).
            struct LinuxDirent64 {
                uint64_t d_ino;
                int64_t d_off;
                unsigned short d_reclen;
                unsigned char d_type;
                char d_name[1];
            };
            static_assert(offsetof(LinuxDirent64, d_name) == 19);
            const int dirFd = open("/proc/self/fd", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
            if (dirFd >= 0) {
                alignas(8) char buf[4096];
                for (;;) {
                    const long nread = syscall(SYS_getdents64, dirFd, buf, sizeof(buf));
                    if (nread < 0) {
                        if (errno == EINTR) {
                            continue;
                        }
                        break;
                    }
                    if (nread == 0) {
                        closedAll = true;
                        break;
                    }
                    for (long pos = 0; pos < nread;) {
                        const auto* entry = reinterpret_cast<const LinuxDirent64*>(buf + pos);
                        if (entry->d_reclen == 0) {
                            break;
                        }
                        const char* p = entry->d_name;
                        if (*p >= '0' && *p <= '9') {
                            int fd = 0;
                            bool valid = true;
                            while (*p != '\0') {
                                if (*p < '0' || *p > '9') {
                                    valid = false;
                                    break;
                                }
                                fd = fd * 10 + (*p - '0');
                                ++p;
                            }
                            if (valid && fd >= 3 && fd != dirFd) {
                                close(fd);
                            }
                        }
                        pos += entry->d_reclen;
                    }
                }
                close(dirFd);
            }
        }
#endif
        if (!closedAll) {
            for (int fd = 3; fd < fallbackMaxFd; ++fd) {
                close(fd);
            }
        }
        execvp("curl", const_cast<char* const*>(arguments));
        _exit(errno == ENOENT ? 127 : 126);
    }
    pid = child;
    return 0;
#endif
}

Response fetch(const std::string& url, bool isTest, const std::atomic<bool>& cancelled) {
    Response response;
    int ends[2];
    if (pipe(ends) != 0) {
        response.error = std::strerror(errno);
        return response;
    }
    fcntl(ends[0], F_SETFD, FD_CLOEXEC);
    fcntl(ends[1], F_SETFD, FD_CLOEXEC);

    pid_t pid = -1;
    const int spawnError = spawnCurl(url, isTest, ends[1], pid);
    close(ends[1]);
    if (spawnError != 0) {
        close(ends[0]);
        response.error = spawnError == ENOENT ? describeCurlError(127) : std::strerror(spawnError);
        return response;
    }

    // curl keeps the time itself; this is for the case that it does not
    const Clock::time_point deadline = Clock::now() + std::chrono::seconds(kTimeoutSeconds + 1);
    std::string output;
    bool complete = false;
    while (!complete && !cancelled && Clock::now() < deadline &&
           output.size() <= kMaxResponseSize + 16) {
        pollfd waiting = {ends[0], POLLIN, 0};
        const int ready = poll(&waiting, 1, 50);
        if (ready == 0 || (ready < 0 && errno == EINTR)) {
            continue;
        }
        char buffer[4096];
        const ssize_t got = ready < 0 ? -1 : read(ends[0], buffer, sizeof(buffer));
        if (got > 0) {
            output.append(buffer, static_cast<size_t>(got));
        } else if (got == 0) {
            complete = true;
        } else if (errno != EINTR) {
            break;
        }
    }
    close(ends[0]);
    if (!complete) {
        kill(pid, SIGKILL);
    }
    int status = 0;
    pid_t waited;
    do {
        waited = waitpid(pid, &status, 0);
    } while (waited < 0 && errno == EINTR);

    if (!complete) {
        response.error = output.size() > kMaxResponseSize + 16 ? "the answer is too long"
                                                               : "no answer in time";
        return response;
    }
    // If the process ignores SIGCHLD there is no exit code, but then the output still tells
    if (waited == pid && !(WIFEXITED(status) && WEXITSTATUS(status) == 0)) {
        response.error = WIFEXITED(status) ? describeCurlError(WEXITSTATUS(status))
                                           : std::string("curl crashed");
        return response;
    }
    const size_t line = output.rfind('\n');
    if (line == std::string::npos) {
        response.error = "no answer";
        return response;
    }
    response.httpStatus = std::atoi(output.c_str() + line + 1);
    output.resize(line);
    response.body = std::move(output);
    return response;
}

#endif

Status evaluate(const Response& response, const std::string& currentVersion) {
    Status status;
    status.state = State::Failed;
    if (!response.error.empty()) {
        status.error = response.error;
        return status;
    }
    if (response.httpStatus == 404) {
        status.state = State::NoRelease;
        return status;
    }
    if (response.httpStatus == 403 || response.httpStatus == 429) {
        status.error = "GitHub allows no more requests for now";
        return status;
    }
    if (response.httpStatus != 200) {
        status.error = "GitHub answered " + std::to_string(response.httpStatus);
        return status;
    }
    const std::optional<Release> release = parseRelease(response.body);
    const std::optional<Version> current = parseVersion(currentVersion);
    if (!release || !current) {
        status.error = "cannot understand GitHub's answer";
        return status;
    }
    if (compareVersions(*current, *parseVersion(release->tag)) >= 0) {
        status.state = State::UpToDate;
        return status;
    }
    status.state = State::Available;
    status.version = release->tag[0] == 'v' ? release->tag.substr(1) : release->tag;
    status.url = release->url;
    return status;
}

struct Shared {
    std::mutex mutex;
    Status status;
    std::atomic<bool> cancelled{false};
};

// Never destroyed: on Windows, shutdown() detaches a blocked WinHTTP worker rather than closing
// synchronous handles cross-thread, so the worker must not touch destroyed statics on process exit.
Shared& shared() {
    static Shared& instance = *new Shared;
    return instance;
}

std::thread& worker() {
    static std::thread& thread = *new std::thread;
    return thread;
}

void setStatus(Status status) {
    std::lock_guard<std::mutex> lock(shared().mutex);
    shared().status = std::move(status);
}

} // namespace

std::optional<Version> parseVersion(const std::string& text) {
    std::string rest = text;
    if (!rest.empty() && rest[0] == 'v') {
        rest.erase(0, 1);
    }
    const size_t build = rest.find('+');
    if (build != std::string::npos) {
        if (!areIdentifiers(rest.substr(build + 1))) {
            return std::nullopt;
        }
        rest.resize(build); // has no meaning for the order
    }
    Version version;
    const size_t dash = rest.find('-');
    if (dash != std::string::npos) {
        version.prerelease = rest.substr(dash + 1);
        if (!areIdentifiers(version.prerelease)) {
            return std::nullopt;
        }
        rest.resize(dash);
    }

    const std::vector<std::string> numbers = split(rest, '.');
    uint32_t* const fields[] = {&version.major, &version.minor, &version.patch};
    if (numbers.size() != 3) {
        return std::nullopt;
    }
    for (size_t i = 0; i < 3; i++) {
        if (!isDigits(numbers[i]) || numbers[i].size() > 9) { // more might not fit
            return std::nullopt;
        }
        *fields[i] = static_cast<uint32_t>(std::strtoul(numbers[i].c_str(), nullptr, 10));
    }
    return version;
}

int compareVersions(const Version& a, const Version& b) {
    if (a.major != b.major) {
        return compare(a.major, b.major);
    }
    if (a.minor != b.minor) {
        return compare(a.minor, b.minor);
    }
    if (a.patch != b.patch) {
        return compare(a.patch, b.patch);
    }
    if (a.prerelease.empty() || b.prerelease.empty()) {
        // The final version comes after its prereleases
        return compare(a.prerelease.empty(), b.prerelease.empty());
    }
    const std::vector<std::string> x = split(a.prerelease, '.');
    const std::vector<std::string> y = split(b.prerelease, '.');
    for (size_t i = 0; i < std::min(x.size(), y.size()); i++) {
        if (const int order = compareIdentifiers(x[i], y[i])) {
            return order;
        }
    }
    return compare(x.size(), y.size());
}

std::optional<Release> parseRelease(const std::string& json) {
    Release release;
    const bool valid =
        JsonReader(json).readObject([&](const std::string& key, const std::string& value) {
            if (key == "tag_name") {
                release.tag = value;
            } else if (key == "html_url") {
                release.url = value;
            }
        });
    // The browser opens this address, so not just any
    const std::string expected = std::string(kReleasesPage) + "/";
    const bool isOurs =
        release.url.compare(0, expected.size(), expected) == 0 &&
        std::all_of(release.url.begin(), release.url.end(), [](char c) { return c > 0x20 && c < 0x7F; });
    if (!valid || !isOurs || !parseVersion(release.tag)) {
        return std::nullopt;
    }
    return release;
}

bool isSupported() {
#ifdef __ANDROID__
    return false;
#else
    return true;
#endif
}

void checkNow() {
    if (!isSupported() || getStatus().state == State::Checking) {
        return;
    }
    if (worker().joinable()) {
        worker().join(); // it has nothing left to do
    }
    const char* const testUrl = std::getenv("MONADO_UPDATE_URL");
    const bool isTest = testUrl != nullptr && testUrl[0] != '\0';
    const std::string url = isTest ? testUrl : kLatestRelease;

    Status status;
    status.state = State::Checking;
    setStatus(status);
    shared().cancelled = false;
    try {
        worker() = std::thread([url, isTest] {
            const Response response = fetch(url, isTest, shared().cancelled);
            setStatus(evaluate(response, MONADO_VERSION_STRING));
        });
    } catch (const std::system_error&) {
        status.state = State::Failed;
        status.error = "cannot start a thread";
        setStatus(status);
    }
}

Status getStatus() {
    std::lock_guard<std::mutex> lock(shared().mutex);
    return shared().status;
}

void shutdown() {
    shared().cancelled.store(true, std::memory_order_release);
    if (worker().joinable()) {
#ifdef _WIN32
        // Synchronous WinHTTP handles must not be closed from another thread; detach and let
        // process exit reclaim the thread (shared() and worker() are intentionally leaked).
        worker().detach();
#else
        worker().join();
#endif
    }
}

} // namespace update
} // namespace monado

// ---------------------------------------------------------------------------
// Tests: the target monado_update_test
// ---------------------------------------------------------------------------
#ifdef MONADO_UPDATE_CHECKER_TEST

#include <cstdio>

namespace {

using namespace monado::update;

int s_failures = 0;

void check(bool passed, const std::string& what) {
    if (!passed) {
        std::printf("FAILED: %s\n", what.c_str());
        s_failures++;
    }
}

int sign(int value) { return (value > 0) - (value < 0); }

void testVersions() {
    // Each comes before the next
    const char* const ordered[] = {
        "0.1.0-alpha", "0.1.0", "0.1.1", "v0.2.0", "0.10.0", "v1.0.0-1", "1.0.0-2", "1.0.0-10",
        "1.0.0-alpha", "1.0.0-alpha.1", "1.0.0-alpha.beta", "1.0.0-beta.2", "1.0.0-beta.11",
        "v1.0.0-rc1", "v1.0.0-rc2", "v1.0.0", "1.0.1-rc1", "1.0.1", "2.0.0", "10.0.0",
        "999999999.0.0"};
    const int count = static_cast<int>(sizeof(ordered) / sizeof(ordered[0]));
    for (int i = 0; i < count; i++) {
        for (int j = 0; j < count; j++) {
            const auto a = parseVersion(ordered[i]);
            const auto b = parseVersion(ordered[j]);
            check(a && b && sign(compareVersions(*a, *b)) == sign(i - j),
                  std::string(ordered[i]) + " <=> " + ordered[j]);
        }
    }

    const auto same = [](const char* a, const char* b) {
        check(compareVersions(*parseVersion(a), *parseVersion(b)) == 0,
              std::string(a) + " == " + b);
    };
    same("v1.2.3", "1.2.3");
    same("1.2.3+build.5", "1.2.3+other-1");
    same("1.0.0-99999999999999999999", "1.0.0-99999999999999999999");
    check(parseVersion("v1.0.0-rc1")->prerelease == "rc1", "prerelease of v1.0.0-rc1");
    check(parseVersion("1.0.0-a-b")->prerelease == "a-b", "prerelease with a dash");

    for (const char* bad : {"", "v", "1", "1.2", "1.2.3.4", "1..3", "1.2.", "a.b.c", "vv1.2.3",
                            "1.2.3-", "1.2.3-a..b", "1.2.3+", "1.2.3-rc 1", "-1.2.3", "1.2.x",
                            " 1.2.3", "1.2.3\n", "4294967296.0.0", "latest", "1.2.3-\xC3\xA9"}) {
        check(!parseVersion(bad), std::string("not a version: '") + bad + "'");
    }
}

const std::string kUrl = "https://github.com/Aelbannan/ReplicaMonado/releases/tag/v0.2.0";

std::string makeRelease(const std::string& tag, const std::string& url) {
    return R"({"url": "https://api.github.com/x", "author": {"html_url": "https://github.com/a",
        "tag_name": "v9.9.9", "id": -1.5e+3}, "html_url": ")" + url + R"(", "tag_name": ")" + tag +
           R"(", "draft": false, "body": "A \"quote\" \\ \u00e9 \ud83d\ude00\n{[", "x": null,
        "assets": [{"html_url": "https://example.com", "size": 0}, [], {}, [1, 2.5, "a"]]})";
}

void testReleases() {
    const auto good = parseRelease(makeRelease("v0.2.0", kUrl));
    check(good && good->tag == "v0.2.0" && good->url == kUrl, "a release");
    // What is after them must not win over the outermost ones
    const auto escaped = parseRelease(
        R"({"tag_name":"v0\u002e2.0","html_url":"https:\/\/github.com\/Aelbannan\/ReplicaMonado\/releases\/tag\/v0.2.0","a":{"tag_name":"v8.0.0"}})");
    check(escaped && escaped->tag == "v0.2.0" && escaped->url == kUrl, "escapes");

    const std::string complete = makeRelease("v0.2.0", kUrl);
    for (size_t size = 0; size < complete.size(); size++) {
        check(!parseRelease(complete.substr(0, size)), "cut off at " + std::to_string(size));
    }
    // Any single wrong byte must at least do no harm
    for (size_t i = 0; i < complete.size(); i++) {
        for (const char c : {'\0', '"', '\\', '{', ']', '\xFF'}) {
            std::string broken = complete;
            broken[i] = c;
            parseRelease(broken);
        }
    }

    const std::string members = R"("tag_name":"v0.2.0","html_url":")" + kUrl + '"';
    check(parseRelease("{" + members + "}").has_value(), "a short release");
    const std::string bad[] = {
        "null", "[]", "{}", "<html></html>", "[{" + members + "}]", "{" + members + "} x",
        "{" + members + ",}", "{" + members + ",\"a\":}", "{" + members + ",\"a\":01}",
        "{" + members + ",\"a\":tru}", "{" + members + ",\"a\":\"\\x\"}",
        "{" + members + ",\"a\":\"\\ud800\"}", "{" + members + ",\"a\":\"\\udc00\"}",
        "{" + members + ",\"a\":\"\n\"}", "{" + members + ",\"a\":" + std::string(100000, '[') + "}",
        "{" + members + ",\"a\":" + std::string(100000, '{') + "}",
        R"({"tag_name":5,"html_url":")" + kUrl + "\"}", R"({"tag_name":"v0.2.0"})",
        R"({"message":"Not Found","status":"404"})"};
    for (const std::string& json : bad) {
        check(!parseRelease(json), "not a release: " + json.substr(0, 160));
    }
    check(!parseRelease(makeRelease("nightly", kUrl)), "a tag that is not a version");
    for (const char* url : {"", "file:///etc/passwd", "http://github.com/Aelbannan/ReplicaMonado/releases/",
                            "https://github.com.example.com/", "https://github.com/other/releases/tag/v1",
                            "https://github.com/Aelbannan/ReplicaMonado/releases/tag/a b"}) {
        check(!parseRelease(makeRelease("v0.2.0", url)), std::string("a foreign page: ") + url);
    }
}

void testEvaluation() {
    const auto evaluateBody = [](int httpStatus, const std::string& body, const char* current) {
        Response response;
        response.httpStatus = httpStatus;
        response.body = body;
        return evaluate(response, current);
    };
    const std::string body = makeRelease("v0.2.0", kUrl);
    const Status available = evaluateBody(200, body, "0.1.0");
    check(available.state == State::Available && available.version == "0.2.0" &&
              available.url == kUrl, "an update");
    check(evaluateBody(200, body, "0.2.0-rc1").state == State::Available, "from a prerelease");
    check(evaluateBody(200, body, "0.2.0").state == State::UpToDate, "the same version");
    check(evaluateBody(200, body, "0.10.0").state == State::UpToDate, "a newer build");
    check(evaluateBody(404, "{}", "0.1.0").state == State::NoRelease, "no release");
    for (const int httpStatus : {0, 403, 429, 500}) {
        const Status failed = evaluateBody(httpStatus, body, "0.1.0");
        check(failed.state == State::Failed && !failed.error.empty(),
              "HTTP " + std::to_string(httpStatus));
    }
    check(evaluateBody(200, "{", "0.1.0").state == State::Failed, "malformed JSON");
    check(parseVersion(MONADO_VERSION_STRING).has_value(), "the version of this build");
}

} // namespace

// Without arguments: the tests, which do not use the network. With "fetch": one real check, of
// MONADO_UPDATE_URL if it is set. With "cancel": the same, given up at once.
int main(int argc, char** argv) {
    const std::string mode = argc > 1 ? argv[1] : "";
    if (mode == "fetch" || mode == "cancel") {
        const auto start = std::chrono::steady_clock::now();
        checkNow();
        checkNow(); // does nothing
        while (mode == "fetch" && getStatus().state == State::Checking) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        shutdown();
        const Status status = getStatus();
        std::printf("state %d, version '%s', url '%s', error '%s', %.2f s\n",
                    static_cast<int>(status.state), status.version.c_str(), status.url.c_str(),
                    status.error.c_str(),
                    std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
        return 0;
    }
    testVersions();
    testReleases();
    testEvaluation();
    std::printf(s_failures == 0 ? "All tests passed\n" : "%d checks failed\n", s_failures);
    return s_failures == 0 ? 0 : 1;
}

#endif // MONADO_UPDATE_CHECKER_TEST
