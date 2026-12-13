#include "MiSysImpl.h"
#include <android-base/file.h>
#include <android-base/logging.h>
#include <android-base/unique_fd.h>
#include <algorithm>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>

namespace aidl::vendor::xiaomi::hardware::misys::common {

using ndk::ScopedAStatus;
using android::base::unique_fd;

namespace {

constexpr char kCameraDataRoot[] = "/data/vendor/camera";
constexpr char kCameraPersistRoot[] = "/mnt/vendor/persist/camera";
constexpr char kWatermarkDirectory[] = "/data/vendor/camera/watermarks";
constexpr int64_t kMaxReadBufferSize = 8 * 1024 * 1024;
constexpr int kMaxRepairDepth = 8;

bool hasParentTraversal(std::string_view input) {
    for (const auto& part : std::filesystem::path(input)) {
        if (part == "..") {
            return true;
        }
    }
    return false;
}

std::string filePath(const std::string& path, const std::string& file = "") {
    if (path.empty() || path[0] != '/' || hasParentTraversal(path) || hasParentTraversal(file)) {
        return "";
    }
    std::filesystem::path combined = file.empty() ? std::filesystem::path(path)
                                                  : std::filesystem::path(path) / file;
    return combined.lexically_normal().string();
}

bool isUnderRoot(const std::string& path, std::string_view root) {
    if (path == root) {
        return true;
    }
    return path.size() > root.size() &&
           path.compare(0, root.size(), root) == 0 &&
           path[root.size()] == '/';
}

bool isAllowedPath(const std::string& path, bool writeAccess) {
    if (path.empty()) {
        return false;
    }
    if (isUnderRoot(path, kCameraDataRoot)) {
        return true;
    }
    return !writeAccess && isUnderRoot(path, kCameraPersistRoot);
}

bool isWatermarkPath(const std::string& path) {
    return isUnderRoot(path, kWatermarkDirectory);
}

ScopedAStatus ioError(const std::string& operation, const std::string& path, int error = errno) {
    if (error == 0) error = EIO;
    const std::string message = operation + " " + path + ": " + strerror(error);
    LOG(ERROR) << message;
    return ScopedAStatus::fromServiceSpecificErrorWithMessage(error, message.c_str());
}

bool setWatermarkMode(int fd, bool directory) {
    // Init uses umask 077; the camera HAL needs access through group camera.
    return fchmod(fd, directory ? 0770 : 0660) == 0;
}

bool repairWatermarkPath(const std::string& path) {
    if (!isWatermarkPath(path)) return true;
    unique_fd fd(open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW));
    if (!fd.ok()) return false;
    struct stat st;
    return fstat(fd, &st) == 0 && setWatermarkMode(fd, S_ISDIR(st.st_mode));
}

void repairWatermarkDirectory(int parentFd, const char* name, int depth = 0) {
    if (depth > kMaxRepairDepth) return;
    unique_fd fd(openat(parentFd, name, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    if (!fd.ok()) {
        if (errno != ENOENT) PLOG(ERROR) << "Open watermark directory " << name;
        return;
    }
    if (!setWatermarkMode(fd, true)) {
        PLOG(ERROR) << "Set watermark directory permissions " << name;
        return;
    }
    const int directoryFd = fd.release();
    DIR* rawDir = fdopendir(directoryFd);
    if (rawDir == nullptr) {
        PLOG(ERROR) << "Read watermark directory " << name;
        close(directoryFd);
        return;
    }
    std::unique_ptr<DIR, decltype(&closedir)> dir(rawDir, closedir);
    while (dirent* entry = readdir(dir.get())) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        struct stat st;
        if (fstatat(dirfd(dir.get()), entry->d_name, &st, AT_SYMLINK_NOFOLLOW) != 0) {
            PLOG(ERROR) << "Stat watermark file " << entry->d_name;
            continue;
        }
        if (S_ISDIR(st.st_mode)) {
            repairWatermarkDirectory(dirfd(dir.get()), entry->d_name, depth + 1);
        } else if (S_ISREG(st.st_mode)) {
            unique_fd file(openat(dirfd(dir.get()), entry->d_name,
                                  O_RDONLY | O_CLOEXEC | O_NOFOLLOW));
            if (!file.ok() || !setWatermarkMode(file, false)) {
                PLOG(ERROR) << "Set watermark file permissions " << entry->d_name;
            }
        }
    }
}

bool copyBytes(int src, int dst, int64_t size) {
    char buffer[8192];
    for (int64_t offset = 0; offset < size;) {
        const size_t count = std::min<int64_t>(sizeof(buffer), size - offset);
        if (!android::base::ReadFullyAtOffset(src, buffer, count, offset) ||
            !android::base::WriteFully(dst, buffer, count)) {
            if (errno == 0) errno = EIO;
            return false;
        }
        offset += count;
    }
    return true;
}

template <typename Writer>
ScopedAStatus writeFile(const std::string& path, Writer writer) {
    const bool watermark = isWatermarkPath(path);
    std::string temporaryPath = path + ".tmp.XXXXXX";
    unique_fd fd(watermark ? mkostemp(temporaryPath.data(), O_CLOEXEC)
                           : open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW,
                                  0664));
    if (!fd.ok()) return ioError("Open output", path);
    if ((watermark && !setWatermarkMode(fd, false)) || !writer(fd)) {
        const int error = errno;
        if (watermark) unlink(temporaryPath.c_str());
        return ioError("Write output", path, error);
    }
    if (watermark && rename(temporaryPath.c_str(), path.c_str()) != 0) {
        const int error = errno;
        unlink(temporaryPath.c_str());
        return ioError("Replace output", path, error);
    }
    return ScopedAStatus::ok();
}

} // namespace

MiSysImpl::MiSysImpl() {
    repairWatermarkDirectory(AT_FDCWD, kWatermarkDirectory);
}

ScopedAStatus MiSysImpl::IsExists(const std::string& path, const std::string& file, bool* _aidl_return) {
    const std::string fullPath = filePath(path, file);
    if (!isAllowedPath(fullPath, false)) {
        *_aidl_return = false;
        return ioError("Unauthorized path", path, EACCES);
    }
    *_aidl_return = (access(fullPath.c_str(), F_OK) == 0);
    if (*_aidl_return && isWatermarkPath(fullPath)) {
        repairWatermarkPath(fullPath);
    }
    return ScopedAStatus::ok();
}

ScopedAStatus MiSysImpl::MiSysCreateFolder(const std::string& path, const std::string& folder) {
    return MiSysCreateFolderMode(path, folder, 0775);
}

ScopedAStatus MiSysImpl::MiSysCreateFolderMode(const std::string& path, const std::string& folder, int32_t perm) {
    const std::string fullPath = filePath(path, folder);
    if (!isAllowedPath(fullPath, true)) {
        return ioError("Unauthorized path", path, EACCES);
    }
    if (mkdir(fullPath.c_str(), perm) != 0) {
        if (errno != EEXIST) {
            return ioError("Create directory", fullPath);
        }
        struct stat st;
        if (lstat(fullPath.c_str(), &st) != 0) {
            return ioError("Stat directory", fullPath);
        }
        if (!S_ISDIR(st.st_mode)) {
            return ioError("Not a directory", fullPath, ENOTDIR);
        }
    }
    if (!repairWatermarkPath(fullPath)) return ioError("Set permissions", fullPath);
    return ScopedAStatus::ok();
}

ScopedAStatus MiSysImpl::MiSysWriteBuffer(const std::string& path, const std::string& file, const std::vector<uint8_t>& buf, int64_t len) {
    const std::string fullPath = filePath(path, file);
    if (!isAllowedPath(fullPath, true)) {
        return ioError("Unauthorized path", path, EACCES);
    }
    if (len < 0 || static_cast<uint64_t>(len) > buf.size()) {
        return ioError("Invalid buffer length", fullPath, EINVAL);
    }
    return writeFile(fullPath, [&](int fd) { return android::base::WriteFully(fd, buf.data(), len); });
}

ScopedAStatus MiSysImpl::MiSysReadBuffer(const std::string& path, const std::string& file, std::vector<uint8_t>* _aidl_return) {
    _aidl_return->clear();
    const std::string fullPath = filePath(path, file);
    if (!isAllowedPath(fullPath, false)) {
        return ioError("Unauthorized path", path, EACCES);
    }
    unique_fd fd(open(fullPath.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW));
    if (!fd.ok()) {
        return (errno == ENOENT) ? ScopedAStatus::ok() : ioError("Open input", fullPath);
    }
    struct stat st;
    if (fstat(fd, &st) != 0) {
        return ioError("Stat input", fullPath);
    }
    if (!S_ISREG(st.st_mode)) {
        return ioError("Not a regular file", fullPath, EINVAL);
    }
    if (st.st_size < 0 || st.st_size > kMaxReadBufferSize) {
        return ioError("File too large", fullPath, EFBIG);
    }
    if (st.st_size > 0) {
        _aidl_return->resize(st.st_size);
        if (!android::base::ReadFully(fd, _aidl_return->data(), st.st_size)) {
            _aidl_return->clear();
            return ioError("Read input", fullPath);
        }
    }
    return ScopedAStatus::ok();
}

ScopedAStatus MiSysImpl::WriteToFile(const Ashmem& block, const std::string& path, const std::string& file, int64_t size) {
    const std::string fullPath = filePath(path, file);
    if (!isAllowedPath(fullPath, true)) {
        return ioError("Unauthorized path", path, EACCES);
    }
    if (block.fd.get() < 0 || size < 0 || size > block.size) {
        return ioError("Invalid shared memory", fullPath, EINVAL);
    }
    return writeFile(fullPath, [&](int fd) { return copyBytes(block.fd.get(), fd, size); });
}

ScopedAStatus MiSysImpl::ReadFromFile(const Ashmem& block, const std::string& path, const std::string& file) {
    const std::string fullPath = filePath(path, file);
    if (!isAllowedPath(fullPath, false)) {
        return ioError("Unauthorized path", path, EACCES);
    }
    const int dstFd = block.fd.get();
    if (dstFd < 0 || block.size < 0) {
        return ioError("Invalid shared memory", fullPath, EINVAL);
    }
    unique_fd srcFd(open(fullPath.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW));
    if (!srcFd.ok()) {
        return ioError("Open input", fullPath);
    }
    struct stat st;
    if (fstat(srcFd, &st) != 0) {
        return ioError("Stat input", fullPath);
    }
    if (!S_ISREG(st.st_mode)) {
        return ioError("Not a regular file", fullPath, EINVAL);
    }
    if (st.st_size < 0 || st.st_size > block.size) {
        return ioError("Shared memory buffer too small", fullPath, ENOSPC);
    }
    if (lseek(dstFd, 0, SEEK_SET) < 0) {
        return ioError("Seek shared memory", fullPath);
    }
    if (!copyBytes(srcFd, dstFd, st.st_size)) {
        return ioError("Copy to shared memory", fullPath);
    }
    return ScopedAStatus::ok();
}

ScopedAStatus MiSysImpl::EraseFileOrDirectory(const std::string& path, const std::string& file) {
    const std::string fullPath = filePath(path, file);
    if (!isAllowedPath(fullPath, true) || fullPath == kCameraDataRoot) {
        return ioError("Unauthorized path", path, EACCES);
    }
    std::error_code ec;
    std::filesystem::remove_all(fullPath, ec);
    if (ec) {
        return ioError("Erase path", fullPath, ec.value());
    }
    return ScopedAStatus::ok();
}

ScopedAStatus MiSysImpl::GetFileSize(const std::string& path, const std::string& file, int64_t* _aidl_return) {
    const std::string fullPath = filePath(path, file);
    if (!isAllowedPath(fullPath, false)) {
        *_aidl_return = 0;
        return ioError("Unauthorized path", path, EACCES);
    }
    struct stat st;
    *_aidl_return = (lstat(fullPath.c_str(), &st) == 0 && S_ISREG(st.st_mode)) ? st.st_size : 0;
    return ScopedAStatus::ok();
}

ScopedAStatus MiSysImpl::DirListFiles(const std::string& path, std::vector<FileInfo>* _aidl_return) {
    const std::string fullPath = filePath(path);
    if (!isAllowedPath(fullPath, false)) {
        return ioError("Unauthorized path", path, EACCES);
    }
    DIR* rawDir = opendir(fullPath.c_str());
    if (!rawDir) {
        return (errno == ENOENT) ? ScopedAStatus::ok() : ioError("Open directory", fullPath);
    }
    std::unique_ptr<DIR, decltype(&closedir)> dir(rawDir, closedir);
    while (dirent* entry = readdir(dir.get())) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        FileInfo info;
        info.name = entry->d_name;
        struct stat st;
        if (fstatat(dirfd(dir.get()), entry->d_name, &st, AT_SYMLINK_NOFOLLOW) == 0) {
            info.mtime = st.st_mtime;
            info.fileSize = S_ISREG(st.st_mode) ? st.st_size : 0;
        }
        _aidl_return->push_back(std::move(info));
    }
    return ScopedAStatus::ok();
}

ScopedAStatus MiSysImpl::CopyFile(const std::string& inpath, const std::string& outpath) {
    const std::string srcPath = filePath(inpath);
    const std::string dstPath = filePath(outpath);
    if (!isAllowedPath(srcPath, false)) {
        return ioError("Unauthorized input path", inpath, EACCES);
    }
    if (!isAllowedPath(dstPath, true)) {
        return ioError("Unauthorized output path", outpath, EACCES);
    }
    unique_fd src(open(srcPath.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW));
    if (!src.ok()) return ioError("Open input", srcPath);
    struct stat st;
    if (fstat(src, &st) != 0) return ioError("Stat input", srcPath);
    if (!S_ISREG(st.st_mode)) return ioError("Not a regular file", srcPath, EINVAL);

    struct stat dstSt;
    if (lstat(dstPath.c_str(), &dstSt) == 0 &&
        st.st_dev == dstSt.st_dev && st.st_ino == dstSt.st_ino) {
        return ScopedAStatus::ok();
    }
    return writeFile(dstPath, [&](int dst) { return copyBytes(src, dst, st.st_size); });
}

} // namespace aidl::vendor::xiaomi::hardware::misys::common
