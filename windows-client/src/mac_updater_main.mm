// Native, unprivileged update helper. No shell, Installer, Keychain access or
// quarantine changes. The parent stays running until every preflight succeeds.
#import <AppKit/AppKit.h>
#include <CommonCrypto/CommonDigest.h>
#import <Security/Security.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#include <functional>
#include <libproc.h>
#include <mach-o/loader.h>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <sys/file.h>
#include <sys/proc.h>
#include <sys/proc_info.h>
#include <sys/stat.h>
#include <sys/stdio.h>
#include <thread>
#include <unistd.h>
#include <vector>
#include <zlib.h>

namespace {
using Clock = std::chrono::steady_clock;
constexpr uint64_t MaxArchive = 512ull * 1024 * 1024, MaxExpanded = 1024ull * 1024 * 1024;
constexpr SecCSFlags Strict =
    kSecCSCheckAllArchitectures | kSecCSCheckNestedCode | kSecCSStrictValidate | kSecCSNoNetworkAccess;
struct Failure : std::runtime_error {
    using runtime_error::runtime_error;
};
void require(bool ok, const char *message) {
    if (!ok)
        throw Failure(message);
}
template <class T> struct CF {
    T value = nullptr;
    ~CF() {
        if (value)
            CFRelease(value);
    }
    CF() = default;
    CF(const CF &) = delete;
};
struct FD {
    int n = -1;
    explicit FD(int v = -1) : n(v) {
        if (n >= 0)
            fcntl(n, F_SETFD, FD_CLOEXEC);
    }
    ~FD() {
        if (n >= 0)
            close(n);
    }
    FD(const FD &) = delete;
};
NSString *ns(const std::string &value) {
    return [[NSString alloc] initWithBytes:value.data() length:value.size() encoding:NSUTF8StringEncoding];
}
std::string str(NSString *value) { return value ? std::string(value.UTF8String) : std::string(); }
std::string realPath(const std::string &value) {
    char result[PATH_MAX];
    require(realpath(value.c_str(), result), "path_unavailable");
    return result;
}
void writeAll(int fd, const void *bytes, size_t size) {
    auto *p = static_cast<const char *>(bytes);
    while (size) {
        ssize_t n = write(fd, p, size);
        if (n < 0 && errno == EINTR)
            continue;
        require(n > 0, "write_failed");
        p += n;
        size -= n;
    }
}
void marker(const std::string &file, const std::string &text) {
    FD out(open(file.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600));
    require(out.n >= 0, "marker_failed");
    writeAll(out.n, text.data(), text.size());
    require(fsync(out.n) == 0, "marker_failed");
}
std::string digestFile(const std::string &file) {
    FD fd(open(file.c_str(), O_RDONLY | O_NOFOLLOW));
    require(fd.n >= 0, "file_unavailable");
    CC_SHA256_CTX hash;
    CC_SHA256_Init(&hash);
    std::array<char, 65536> bytes{};
    while (true) {
        ssize_t count = read(fd.n, bytes.data(), bytes.size());
        if (count < 0 && errno == EINTR)
            continue;
        require(count >= 0, "read_failed");
        if (!count)
            break;
        CC_SHA256_Update(&hash, bytes.data(), CC_LONG(count));
    }
    std::array<unsigned char, 32> digest{};
    CC_SHA256_Final(digest.data(), &hash);
    char hex[65]{};
    for (size_t i = 0; i < digest.size(); ++i)
        snprintf(hex + i * 2, 3, "%02x", digest[i]);
    return hex;
}
std::array<unsigned long, 3> version(const std::string &value) {
    std::array<unsigned long, 3> result{};
    size_t start = 0;
    for (size_t i = 0; i < 3; ++i) {
        const auto end = value.find('.', start);
        require((i < 2) == (end != std::string::npos), "invalid_version");
        const auto part = value.substr(start, end == std::string::npos ? end : end - start);
        require(!part.empty() && part.size() <= 6 && (part.size() == 1 || part[0] != '0') &&
                    std::all_of(part.begin(), part.end(), [](char c) { return c >= '0' && c <= '9'; }),
                "invalid_version");
        result[i] = std::stoul(part);
        start = end + 1;
    }
    return result;
}

uint16_t u16(const std::vector<uint8_t> &b, size_t at) {
    require(at <= b.size() && b.size() - at >= 2, "invalid_zip");
    return b[at] | (uint16_t(b[at + 1]) << 8);
}
uint32_t u32(const std::vector<uint8_t> &b, size_t at) {
    return uint32_t(u16(b, at)) | (uint32_t(u16(b, at + 2)) << 16);
}
std::string bytesString(const std::vector<uint8_t> &b, size_t at, size_t size) {
    require(at <= b.size() && size <= b.size() - at, "invalid_zip");
    return {reinterpret_cast<const char *>(b.data() + at), size};
}
std::string pathKey(std::string name) {
    // Release bundle paths are ASCII. Reject Unicode archive paths rather than
    // guessing APFS/HFS Unicode normalization and case-folding equivalences.
    require(std::all_of(name.begin(), name.end(), [](unsigned char c) { return c >= 32 && c <= 126; }),
            "unsupported_zip_path_encoding");
    for (char &c : name)
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
    return name;
}
std::string safeName(std::string name) {
    require(!name.empty() && name.size() < 4096 && name[0] != '/' && name.find('\0') == std::string::npos &&
                name.find('\\') == std::string::npos && name.find(':') == std::string::npos && ns(name),
            "unsafe_zip_path");
    if (name.back() == '/')
        name.pop_back();
    require(!name.empty(), "unsafe_zip_path");
    pathKey(name);
    size_t start = 0;
    while (start < name.size()) {
        auto end = name.find('/', start);
        auto part = name.substr(start, end == std::string::npos ? end : end - start);
        require(!part.empty() && part != "." && part != "..", "unsafe_zip_path");
        start = end == std::string::npos ? name.size() : end + 1;
    }
    require(name == "Nimbo.app" || name.rfind("Nimbo.app/", 0) == 0 || name == "__MACOSX" ||
                name.rfind("__MACOSX/", 0) == 0,
            "unexpected_zip_root");
    return name;
}
void extras(const std::vector<uint8_t> &b, size_t at, size_t size) {
    const size_t end = at + size;
    require(end <= b.size(), "invalid_zip_extra");
    while (at < end) {
        require(end - at >= 4, "invalid_zip_extra");
        auto tag = u16(b, at), length = u16(b, at + 2);
        at += 4;
        require(length <= end - at, "invalid_zip_extra");
        require(tag == 0x5855 || tag == 0x5455 || tag == 0x7875 || tag == 0x000a, "unsupported_zip_extra");
        at += length;
    }
}
std::string resolveLink(const std::string &source, const std::string &target) {
    require(!target.empty() && target.size() < 4096 && target[0] != '/' &&
                target.find('\0') == std::string::npos && target.find('\\') == std::string::npos &&
                target.find(':') == std::string::npos && ns(target),
            "unsafe_zip_symlink");
    pathKey(target);
    std::vector<std::string> components;
    auto append = [&](const std::string &value) {
        size_t start = 0;
        while (start <= value.size()) {
            const auto end = value.find('/', start);
            const auto component = value.substr(start, end == std::string::npos ? end : end - start);
            if (component == "..") {
                require(components.size() > 1, "escaping_zip_symlink");
                components.pop_back();
            } else if (!component.empty() && component != ".") {
                components.push_back(component);
            }
            if (end == std::string::npos)
                break;
            start = end + 1;
        }
    };
    append(source.substr(0, source.rfind('/')));
    append(target);
    require(!components.empty() && components.front() == "Nimbo.app", "escaping_zip_symlink");
    std::string result;
    for (const auto &component : components) {
        if (!result.empty())
            result += '/';
        result += component;
    }
    return result;
}
std::string checkedPayload(const std::vector<uint8_t> &data, size_t offset, uint32_t compressed,
                           uint32_t expectedSize, uint16_t method, uint32_t expectedCRC, bool retain) {
    uint64_t produced = 0;
    uLong crc = crc32(0, Z_NULL, 0);
    std::string retained;
    auto consume = [&](const uint8_t *bytes, size_t size) {
        produced += size;
        require(produced <= expectedSize, "zip_actual_expansion_limit");
        crc = crc32(crc, bytes, uInt(size));
        if (retain)
            retained.append(reinterpret_cast<const char *>(bytes), size);
    };
    if (method == 0) {
        require(compressed == expectedSize, "invalid_zip_stored_size");
        consume(data.data() + offset, compressed);
    } else {
        struct Stream {
            z_stream value{};
            bool active = false;
            ~Stream() {
                if (active)
                    inflateEnd(&value);
            }
        } stream;
        require(inflateInit2(&stream.value, -MAX_WBITS) == Z_OK, "zip_inflate_failed");
        stream.active = true;
        stream.value.next_in = const_cast<Bytef *>(data.data() + offset);
        stream.value.avail_in = compressed;
        std::array<uint8_t, 65536> output{};
        int result = Z_OK;
        do {
            const auto before = stream.value.total_in;
            stream.value.next_out = output.data();
            stream.value.avail_out = output.size();
            result = inflate(&stream.value, Z_NO_FLUSH);
            require(result == Z_OK || result == Z_STREAM_END, "invalid_zip_deflate");
            const auto count = output.size() - stream.value.avail_out;
            consume(output.data(), count);
            require(result == Z_STREAM_END || count || stream.value.total_in > before, "invalid_zip_deflate");
        } while (result != Z_STREAM_END);
        require(stream.value.total_in == compressed, "invalid_zip_compressed_size");
    }
    require(produced == expectedSize && crc == expectedCRC, "invalid_zip_payload_crc_or_size");
    return retained;
}
void validateZip(const std::string &archive) {
    FD fd(open(archive.c_str(), O_RDONLY | O_NOFOLLOW));
    require(fd.n >= 0, "archive_unavailable");
    struct stat st{};
    require(fstat(fd.n, &st) == 0 && st.st_size >= 22 && uint64_t(st.st_size) <= MaxArchive,
            "invalid_archive_size");
    std::vector<uint8_t> data(size_t(st.st_size));
    size_t readBytes = 0;
    while (readBytes < data.size()) {
        ssize_t n = read(fd.n, data.data() + readBytes, data.size() - readBytes);
        if (n < 0 && errno == EINTR)
            continue;
        require(n > 0, "archive_read_failed");
        readBytes += n;
    }
    size_t end = data.size() - 22;
    bool found = false;
    const size_t earliest = data.size() > 65557 ? data.size() - 65557 : 0;
    for (;;) {
        if (u32(data, end) == 0x06054b50 && end + 22 + u16(data, end + 20) == data.size()) {
            found = true;
            break;
        }
        if (end == earliest)
            break;
        --end;
    }
    require(found && u16(data, end + 4) == 0 && u16(data, end + 6) == 0, "unsupported_zip");
    const auto count = u16(data, end + 10);
    require(count > 0 && count < 10000 && u16(data, end + 8) == count, "unsupported_zip");
    const uint64_t central = u32(data, end + 16), centralSize = u32(data, end + 12);
    require(central + centralSize == end, "invalid_zip_directory");
    size_t cursor = size_t(central);
    uint64_t expanded = 0;
    std::set<std::string> names, folded;
    std::map<std::string, std::string> links, foldedLinks;
    std::vector<std::pair<size_t, size_t>> ranges;
    for (unsigned i = 0; i < count; ++i) {
        require(cursor + 46 <= end && u32(data, cursor) == 0x02014b50, "invalid_zip_directory");
        auto flags = u16(data, cursor + 8), method = u16(data, cursor + 10);
        require((flags & ~0x0808) == 0 && (method == 0 || method == 8), "unsupported_zip_encoding");
        auto compressed = u32(data, cursor + 20), size = u32(data, cursor + 24);
        auto nameSize = u16(data, cursor + 28), extraSize = u16(data, cursor + 30),
             commentSize = u16(data, cursor + 32);
        require(u16(data, cursor + 34) == 0, "unsupported_zip");
        const auto raw = bytesString(data, cursor + 46, nameSize), name = safeName(raw);
        require(names.insert(name).second, "duplicate_zip_path");
        const auto normalized = pathKey(name);
        require(folded.insert(normalized).second, "colliding_zip_path");
        extras(data, cursor + 46 + nameSize, extraSize);
        const uint32_t mode = u32(data, cursor + 38) >> 16;
        const uint32_t type = mode & S_IFMT;
        const bool link = type == S_IFLNK, dir = raw.back() == '/';
        require((mode & (S_ISUID | S_ISGID | S_ISVTX)) == 0 &&
                    (type == 0 || type == S_IFREG || type == S_IFDIR || link) &&
                    (!dir || type == 0 || type == S_IFDIR) && (!link || !dir),
                "unsupported_zip_file");
        require(!link || name.rfind("Nimbo.app/", 0) == 0, "unsafe_metadata_symlink");
        expanded += size;
        require(expanded <= MaxExpanded && size <= MaxExpanded, "zip_expansion_limit");
        const uint64_t local = u32(data, cursor + 42);
        require(local + 30 <= central && u32(data, size_t(local)) == 0x04034b50, "invalid_zip_local");
        require(u16(data, local + 6) == flags && u16(data, local + 8) == method, "inconsistent_zip_local");
        const auto localName = u16(data, local + 26), localExtra = u16(data, local + 28);
        require(bytesString(data, local + 30, localName) == raw, "inconsistent_zip_path");
        extras(data, local + 30 + localName, localExtra);
        const uint64_t offset = local + 30 + localName + localExtra;
        require(offset + compressed <= central, "invalid_zip_payload");
        const auto checksum = u32(data, cursor + 16);
        size_t localEnd = size_t(offset + compressed);
        if (!(flags & 8)) {
            require(u32(data, local + 18) == compressed && u32(data, local + 22) == size &&
                        u32(data, local + 14) == checksum,
                    "inconsistent_zip_size");
        } else {
            require((u32(data, local + 18) == 0 || u32(data, local + 18) == compressed) &&
                        (u32(data, local + 22) == 0 || u32(data, local + 22) == size) &&
                        (u32(data, local + 14) == 0 || u32(data, local + 14) == checksum),
                    "inconsistent_zip_size");
            require(localEnd + 12 <= central, "invalid_zip_descriptor");
            if (u32(data, localEnd) == 0x08074b50)
                localEnd += 4;
            require(localEnd + 12 <= central && u32(data, localEnd) == checksum &&
                        u32(data, localEnd + 4) == compressed && u32(data, localEnd + 8) == size,
                    "invalid_zip_descriptor");
            localEnd += 12;
        }
        ranges.emplace_back(size_t(local), localEnd);
        require(!dir || size == 0, "invalid_zip_directory_payload");
        require(!link || (size > 0 && size <= 4096), "invalid_zip_symlink");
        const auto target = checkedPayload(data, size_t(offset), compressed, size, method, checksum, link);
        if (link) {
            links[name] = resolveLink(name, target);
            foldedLinks[pathKey(name)] = links[name];
        }
        cursor += 46 + nameSize + extraSize + commentSize;
        require(cursor <= end, "invalid_zip_directory");
    }
    require(cursor == end && names.count("Nimbo.app/Contents/Info.plist"), "invalid_zip_contents");
    std::sort(ranges.begin(), ranges.end());
    require(!ranges.empty() && ranges.front().first == 0 && ranges.back().second == central,
            "unlisted_zip_data");
    for (size_t i = 1; i < ranges.size(); ++i)
        require(ranges[i - 1].second == ranges[i].first, "overlapping_or_unlisted_zip_entries");
    for (const auto &name : names) {
        auto ancestor = name;
        while (ancestor.find('/') != std::string::npos) {
            ancestor = ancestor.substr(0, ancestor.rfind('/'));
            require(!foldedLinks.count(pathKey(ancestor)), "zip_write_through_symlink");
        }
    }
    for (const auto &item : links) {
        std::string current = item.second;
        std::set<std::string> seen{pathKey(item.first)};
        for (unsigned depth = 0;; ++depth) {
            require(depth < 64, "zip_symlink_cycle");
            bool replaced = false;
            size_t at = 0;
            while (true) {
                at = current.find('/', at);
                const auto prefix = at == std::string::npos ? current : current.substr(0, at);
                auto next = foldedLinks.find(pathKey(prefix));
                if (next != foldedLinks.end()) {
                    require(seen.insert(pathKey(prefix)).second, "zip_symlink_cycle");
                    current = next->second + (at == std::string::npos ? "" : current.substr(at));
                    replaced = true;
                    break;
                }
                if (at == std::string::npos)
                    break;
                ++at;
            }
            if (!replaced)
                break;
        }
        require(current == "Nimbo.app" || current.rfind("Nimbo.app/", 0) == 0, "escaping_zip_symlink");
    }
}

void task(NSString *executable, NSArray<NSString *> *arguments, double timeout) {
    NSTask *task = [NSTask new];
    task.executableURL = [NSURL fileURLWithPath:executable];
    task.arguments = arguments;
    task.standardOutput = [NSFileHandle fileHandleWithNullDevice];
    task.standardError = [NSFileHandle fileHandleWithNullDevice];
    NSError *error = nil;
    require([task launchAndReturnError:&error], "extract_start_failed");
    const auto until = Clock::now() + std::chrono::milliseconds(int(timeout * 1000));
    while (task.running && Clock::now() < until)
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    if (task.running) {
        [task terminate];
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if (task.running)
            kill(task.processIdentifier, SIGKILL);
        [task waitUntilExit];
        throw Failure("extract_timeout");
    }
    require(task.terminationStatus == 0, "extract_failed");
}
void staticCode(const std::string &bundle, CF<SecStaticCodeRef> &code) {
    require(SecStaticCodeCreateWithPath((__bridge CFURLRef)[NSURL fileURLWithPath:ns(bundle)],
                                        kSecCSDefaultFlags, &code.value) == errSecSuccess,
            "invalid_code_object");
}
void pinnedRequirement(CF<SecRequirementRef> &requirement) {
    CF<SecCodeRef> self;
    CF<SecStaticCodeRef> code;
    CF<CFDictionaryRef> info;
    require(SecCodeCopySelf(kSecCSDefaultFlags, &self.value) == errSecSuccess &&
                SecCodeCopyStaticCode(self.value, kSecCSDefaultFlags, &code.value) == errSecSuccess &&
                SecCodeCopySigningInformation(code.value, kSecCSSigningInformation, &info.value) ==
                    errSecSuccess,
            "helper_signature_unavailable");
    auto certs = static_cast<CFArrayRef>(CFDictionaryGetValue(info.value, kSecCodeInfoCertificates));
    require(certs && CFArrayGetCount(certs) > 0, "helper_requires_certificate");
    CF<CFDataRef> der;
    der.value = SecCertificateCopyData(
        static_cast<SecCertificateRef>(const_cast<void *>(CFArrayGetValueAtIndex(certs, 0))));
    std::array<unsigned char, 20> digest{};
    CC_SHA1(CFDataGetBytePtr(der.value), CC_LONG(CFDataGetLength(der.value)), digest.data());
    char hex[41]{};
    for (size_t i = 0; i < digest.size(); ++i)
        snprintf(hex + i * 2, 3, "%02x", digest[i]);
    NSString *text =
        [NSString stringWithFormat:@"identifier \"com.nimbo.desktop\" and certificate leaf = H\"%s\"", hex];
    require(SecRequirementCreateWithString((__bridge CFStringRef)text, kSecCSDefaultFlags,
                                           &requirement.value) == errSecSuccess,
            "invalid_signature_requirement");
}
NSDictionary *bundleInfo(const std::string &bundle) {
    NSDictionary *info = [NSDictionary dictionaryWithContentsOfFile:ns(bundle + "/Contents/Info.plist")];
    require(info && [info[@"CFBundleIdentifier"] isEqualToString:@"com.nimbo.desktop"] &&
                [info[@"CFBundleExecutable"] isEqualToString:@"Nimbo"],
            "unexpected_bundle_identity");
    return info;
}
proc_bsdinfo parentInfo(pid_t pid) {
    proc_bsdinfo info{};
    require(pid > 1 && proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &info, sizeof(info)) == sizeof(info) &&
                info.pbi_uid == getuid(),
            "parent_unavailable");
    return info;
}
bool parentAlive(pid_t pid, const proc_bsdinfo &original) {
    proc_bsdinfo info{};
    return proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &info, sizeof(info)) == sizeof(info) &&
           info.pbi_start_tvsec == original.pbi_start_tvsec &&
           info.pbi_start_tvusec == original.pbi_start_tvusec && info.pbi_status != SZOMB;
}
void verifyParent(pid_t pid, const std::string &bundle, SecRequirementRef requirement) {
    char exe[PROC_PIDPATHINFO_MAXSIZE]{};
    require(proc_pidpath(pid, exe, sizeof(exe)) > 0 && realPath(exe) == bundle + "/Contents/MacOS/Nimbo",
            "unexpected_parent");
    NSDictionary *attrs = @{(__bridge NSString *)kSecGuestAttributePid : @(pid)};
    CF<SecCodeRef> guest;
    require(SecCodeCopyGuestWithAttributes(nullptr, (__bridge CFDictionaryRef)attrs, kSecCSDefaultFlags,
                                           &guest.value) == errSecSuccess &&
                SecCodeCheckValidity(guest.value, kSecCSNoNetworkAccess, requirement) == errSecSuccess,
            "untrusted_parent");
}
void verifyArm64(const std::string &bundle) {
    NSURL *root = [NSURL fileURLWithPath:ns(bundle)];
    NSDirectoryEnumerator *files = [[NSFileManager defaultManager] enumeratorAtURL:root
                                                        includingPropertiesForKeys:nil
                                                                           options:0
                                                                      errorHandler:^BOOL(NSURL *, NSError *) {
                                                                        return NO;
                                                                      }];
    unsigned count = 0;
    for (NSURL *url in files) {
        const auto file = str(url.path);
        struct stat st{};
        require(lstat(file.c_str(), &st) == 0, "bundle_read_failed");
        if (S_ISLNK(st.st_mode)) {
            const auto resolved = realPath(file);
            require(resolved.rfind(bundle + "/", 0) == 0, "escaping_bundle_symlink");
            continue;
        }
        if (!S_ISREG(st.st_mode)) {
            require(S_ISDIR(st.st_mode), "unsupported_bundle_file");
            continue;
        }
        FD fd(open(file.c_str(), O_RDONLY | O_NOFOLLOW));
        require(fd.n >= 0, "bundle_read_failed");
        std::array<uint32_t, 2> head{};
        ssize_t n = read(fd.n, head.data(), sizeof(head));
        if (n < 4)
            continue;
        const auto magic = head[0];
        if (magic == MH_MAGIC_64) {
            require(n == sizeof(head) && head[1] == CPU_TYPE_ARM64, "non_arm64_binary");
            ++count;
        } else
            require(magic != MH_MAGIC && magic != MH_CIGAM && magic != MH_CIGAM_64 && magic != 0xcafebabe &&
                        magic != 0xbebafeca && magic != 0xcafebabf && magic != 0xbfbafeca,
                    "non_arm64_binary");
    }
    require(count >= 2, "missing_bundle_binaries");
}
enum class LaunchOutcome { Success, Failure, Pending };
LaunchOutcome launch(const std::string &bundle, const std::string &profile, NSString *view) {
    NSWorkspaceOpenConfiguration *config = [NSWorkspaceOpenConfiguration configuration];
    config.activates = YES;
    config.createsNewApplicationInstance = YES;
    config.arguments = profile.empty() ? @[] : @[ @"--data-dir", ns(profile) ];
    if (view.length)
        config.environment = @{@"NIMBO_UPDATE_VIEW" : view};
    __block bool complete = false;
    __block bool ok = false;
    __block NSRunningApplication *launched = nil;
    [[NSWorkspace sharedWorkspace] openApplicationAtURL:[NSURL fileURLWithPath:ns(bundle)]
                                          configuration:config
                                      completionHandler:^(NSRunningApplication *app, NSError *error) {
                                        dispatch_async(dispatch_get_main_queue(), ^{
                                          launched = app;
                                          ok = app != nil && error == nil;
                                          complete = true;
                                        });
                                      }];
    const auto until = Clock::now() + std::chrono::seconds(15);
    while (!complete && Clock::now() < until)
        [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.05]];
    if (!complete)
        return LaunchOutcome::Pending;
    if (!ok)
        return LaunchOutcome::Failure;
    const auto stable = Clock::now() + std::chrono::seconds(2);
    while (Clock::now() < stable) {
        if (launched.terminated)
            return LaunchOutcome::Failure;
        [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.05]];
    }
    return launched.terminated ? LaunchOutcome::Failure : LaunchOutcome::Success;
}

void replaceAndLaunch(const std::string &bundle, const std::string &candidate, bool &retainBackup,
                      const std::function<LaunchOutcome()> &open) {
    if (renameatx_np(AT_FDCWD, candidate.c_str(), AT_FDCWD, bundle.c_str(), RENAME_SWAP) != 0) {
        open(); // The authenticated parent has quit, but the old app is still intact.
        throw Failure("atomic_swap_failed_old_relaunch_requested");
    }
    const auto outcome = open();
    if (outcome == LaunchOutcome::Pending) {
        // LaunchServices may still finish its asynchronous request. A second
        // launch or rollback could create two sessions against the same profile.
        retainBackup = true;
        throw Failure("launch_pending_backup_retained");
    }
    if (outcome == LaunchOutcome::Failure) {
        if (renameatx_np(AT_FDCWD, candidate.c_str(), AT_FDCWD, bundle.c_str(), RENAME_SWAP) != 0) {
            retainBackup = true;
            throw Failure("launch_failed_rollback_failed_backup_retained");
        }
        open();
        throw Failure("launch_failed_rolled_back");
    }
}
struct Options {
    std::string bundle, archive, digest, expected, ready, failed, profile, viewFile;
    uint64_t size = 0;
    pid_t parent = 0;
};
Options options(int argc, char **argv) {
    require(argc % 2 == 1, "invalid_arguments");
    std::map<std::string, std::string> args;
    for (int i = 1; i < argc; i += 2)
        require(args.emplace(argv[i], argv[i + 1]).second, "duplicate_argument");
    const std::set<std::string> allowed = {"--bundle",      "--archive",  "--sha256", "--size",
                                           "--version",     "--parent",   "--ready",  "--failed",
                                           "--profile-dir", "--view-file"};
    for (const auto &item : args)
        require(allowed.count(item.first), "unknown_argument");
    for (const char *key :
         {"--bundle", "--archive", "--sha256", "--size", "--version", "--parent", "--ready", "--failed"})
        require(args.count(key) && !args[key].empty(), "missing_argument");
    Options o;
    o.bundle = args["--bundle"];
    o.archive = args["--archive"];
    o.digest = args["--sha256"];
    o.expected = args["--version"];
    o.ready = args["--ready"];
    o.failed = args["--failed"];
    o.profile = args["--profile-dir"];
    o.viewFile = args["--view-file"];
    for (const auto &key : {"--size", "--parent"})
        require(std::all_of(args[key].begin(), args[key].end(), [](char c) { return c >= '0' && c <= '9'; }),
                "invalid_number");
    o.size = std::stoull(args["--size"]);
    const auto pid = std::stoull(args["--parent"]);
    require(pid > 1 && pid <= INT_MAX, "invalid_parent");
    o.parent = pid;
    require(o.digest.size() == 64 &&
                std::all_of(o.digest.begin(), o.digest.end(),
                            [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }) &&
                o.size > 0 && o.size <= MaxArchive,
            "invalid_archive_metadata");
    return o;
}
void handshakePaths(const Options &o) {
    NSString *dir = [ns(o.archive) stringByDeletingLastPathComponent];
    require([ns(o.archive) isAbsolutePath] && [ns(o.bundle) isAbsolutePath] && [ns(o.ready) isAbsolutePath] &&
                [ns(o.failed) isAbsolutePath] && (o.profile.empty() || [ns(o.profile) isAbsolutePath]),
            "absolute_paths_required");
    require([[ns(o.ready) stringByDeletingLastPathComponent] isEqualToString:dir] &&
                [[ns(o.failed) stringByDeletingLastPathComponent] isEqualToString:dir] &&
                [ns(o.ready).lastPathComponent isEqualToString:@"ready"] &&
                [ns(o.failed).lastPathComponent isEqualToString:@"failed"],
            "invalid_handshake_paths");
    require(o.viewFile.empty() || ([ns(o.viewFile) isAbsolutePath] &&
                                   [[ns(o.viewFile) stringByDeletingLastPathComponent] isEqualToString:dir] &&
                                   [ns(o.viewFile).lastPathComponent isEqualToString:@"restart-view.json"]),
            "invalid_view_path");
    struct stat st{};
    require(lstat(str(dir).c_str(), &st) == 0 && S_ISDIR(st.st_mode) && st.st_uid == getuid() &&
                (st.st_mode & 0077) == 0,
            "insecure_work_directory");
}
NSString *restartView(const Options &o) {
    if (o.viewFile.empty())
        return [NSProcessInfo processInfo].environment[@"NIMBO_UPDATE_VIEW"];
    FD input(open(o.viewFile.c_str(), O_RDONLY | O_NOFOLLOW));
    struct stat st{};
    require(input.n >= 0 && fstat(input.n, &st) == 0 && S_ISREG(st.st_mode) && st.st_uid == getuid() &&
                st.st_size > 0 && st.st_size <= 32768,
            "restart_view_unavailable");
    NSMutableData *data = [NSMutableData dataWithLength:size_t(st.st_size)];
    size_t offset = 0;
    while (offset < data.length) {
        ssize_t n = read(input.n, static_cast<char *>(data.mutableBytes) + offset, data.length - offset);
        if (n < 0 && errno == EINTR)
            continue;
        require(n > 0, "restart_view_unavailable");
        offset += n;
    }
    id value = [NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
    require([value isKindOfClass:[NSDictionary class]], "invalid_restart_view");
    return [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
}
void cleanTransfer(const Options &o, bool success) {
    // Remove only files from this handoff. A failed update retains its small
    // diagnostic marker; never recursively delete an arbitrary caller directory.
    const auto transferDir = realPath(str([ns(o.archive) stringByDeletingLastPathComponent]));
    unlink(o.ready.c_str());
    unlink(o.archive.c_str());
    if (!o.viewFile.empty())
        unlink(o.viewFile.c_str());
    if (success)
        unlink(o.failed.c_str());
    char ownExe[PROC_PIDPATHINFO_MAXSIZE]{}, resolved[PATH_MAX]{};
    if (proc_pidpath(getpid(), ownExe, sizeof(ownExe)) > 0 && realpath(ownExe, resolved) &&
        std::string(resolved) == transferDir + "/NimboUpdater")
        unlink(resolved);
    if (success)
        rmdir(transferDir.c_str());
}
void update(const Options &o, bool &authenticated) {
    handshakePaths(o);
    struct stat bundleStat{};
    require(lstat(o.bundle.c_str(), &bundleStat) == 0 && S_ISDIR(bundleStat.st_mode), "invalid_install_path");
    const auto bundle = realPath(o.bundle);
    require([ns(bundle).pathExtension isEqualToString:@"app"], "invalid_install_path");
    const auto parent = parentInfo(o.parent);
    CF<SecRequirementRef> pinned;
    pinnedRequirement(pinned);
    verifyParent(o.parent, bundle, pinned.value);
    authenticated = true;
    CF<SecStaticCodeRef> installed;
    staticCode(bundle, installed);
    require(SecStaticCodeCheckValidity(installed.value, Strict, pinned.value) == errSecSuccess,
            "untrusted_installed_app");
    CF<SecRequirementRef> designated;
    require(SecCodeCopyDesignatedRequirement(installed.value, kSecCSDefaultFlags, &designated.value) ==
                errSecSuccess,
            "missing_designated_requirement");
    const auto current = bundleInfo(bundle);
    require(version(o.expected) > version(str(current[@"CFBundleShortVersionString"])) &&
                version(o.expected) >= std::array<unsigned long, 3>{0, 3, 62},
            "not_a_newer_version");
    const std::string parentDir = str([ns(bundle) stringByDeletingLastPathComponent]);
    const auto lockPath = parentDir + "/.nimbo-update.lock";
    FD lock(open(lockPath.c_str(), O_RDWR | O_CREAT | O_NOFOLLOW, 0600));
    struct stat lockStat{};
    require(lock.n >= 0 && fstat(lock.n, &lockStat) == 0 && S_ISREG(lockStat.st_mode) &&
                lockStat.st_uid == getuid() && lockStat.st_nlink == 1 && (lockStat.st_mode & 0077) == 0 &&
                flock(lock.n, LOCK_EX | LOCK_NB) == 0,
            "update_locked_or_not_writable");
    // Keep this stable lock inode: unlinking it after unlock races with a second updater.
    struct Cleanup {
        std::string stage;
        bool keep = false;
        ~Cleanup() {
            if (!keep && !stage.empty())
                [[NSFileManager defaultManager] removeItemAtPath:ns(stage) error:nil];
        }
    } cleanup;
    std::string pattern = parentDir + "/.nimbo-update.XXXXXX";
    std::vector<char> temp(pattern.begin(), pattern.end());
    temp.push_back(0);
    require(mkdtemp(temp.data()), "staging_not_writable");
    cleanup.stage = temp.data();
    const auto copied = cleanup.stage + "/client.zip";
    {
        FD source(open(o.archive.c_str(), O_RDONLY | O_NOFOLLOW));
        struct stat st{};
        require(source.n >= 0 && fstat(source.n, &st) == 0 && S_ISREG(st.st_mode) &&
                    uint64_t(st.st_size) == o.size,
                "archive_size_mismatch");
        FD out(open(copied.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600));
        require(out.n >= 0, "staging_not_writable");
        std::array<char, 65536> buffer{};
        uint64_t count = 0;
        while (true) {
            ssize_t n = read(source.n, buffer.data(), buffer.size());
            if (n < 0 && errno == EINTR)
                continue;
            require(n >= 0, "archive_read_failed");
            if (!n)
                break;
            count += n;
            require(count <= o.size, "archive_size_mismatch");
            writeAll(out.n, buffer.data(), n);
        }
        require(count == o.size && fsync(out.n) == 0, "archive_size_mismatch");
    }
    require(digestFile(copied) == o.digest, "archive_digest_mismatch");
    validateZip(copied);
    const auto extract = cleanup.stage + "/payload";
    task(@"/usr/bin/ditto", @[ @"-x", @"-k", ns(copied), ns(extract) ], 60);
    unlink(copied.c_str());
    const auto candidate = extract + "/Nimbo.app";
    NSDictionary *info = bundleInfo(candidate);
    require([info[@"CFBundleShortVersionString"] isEqualToString:ns(o.expected)] &&
                [info[@"CFBundleVersion"] isEqualToString:ns(o.expected)],
            "candidate_version_mismatch");
    verifyArm64(candidate);
    CF<SecStaticCodeRef> next;
    staticCode(candidate, next);
    require(SecStaticCodeCheckValidity(next.value, Strict, designated.value) == errSecSuccess &&
                SecStaticCodeCheckValidity(next.value, Strict, pinned.value) == errSecSuccess,
            "candidate_signature_mismatch");
    require(digestFile(bundle + "/Contents/Helpers/NimboKeychain") ==
                digestFile(candidate + "/Contents/Helpers/NimboKeychain"),
            "keychain_helper_changed");
    require(parentAlive(o.parent, parent), "parent_exited_before_ready");
    verifyParent(o.parent, bundle, pinned.value);
    require(SecStaticCodeCheckValidity(installed.value, Strict, pinned.value) == errSecSuccess,
            "installed_app_changed");
    marker(o.ready, "ready\n");
    const auto until = Clock::now() + std::chrono::seconds(30);
    while (parentAlive(o.parent, parent) && Clock::now() < until)
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    require(!parentAlive(o.parent, parent), "parent_exit_timeout");
    NSString *view = nil;
    try {
        view = restartView(o);
    } catch (...) {
        launch(bundle, o.profile, nil);
        throw;
    }
    replaceAndLaunch(bundle, candidate, cleanup.keep, [&] { return launch(bundle, o.profile, view); });
    cleanTransfer(o, true);
}
} // namespace
int main(int argc, char **argv) {
    @autoreleasepool {
        Options o;
        bool authenticated = false;
        try {
            o = options(argc, argv);
            update(o, authenticated);
            return 0;
        } catch (const std::exception &e) {
            const std::string error = e.what();
            if (!o.failed.empty()) {
                try {
                    handshakePaths(o);
                    marker(o.failed, error + "\n");
                    if (authenticated)
                        cleanTransfer(o, false);
                } catch (...) {
                }
            }
            fprintf(stderr, "Nimbo update failed: %s\n", error.c_str());
            return 1;
        }
    }
}
