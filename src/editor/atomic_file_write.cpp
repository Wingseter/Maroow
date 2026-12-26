#include "atomic_file_write.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <limits>
#include <mutex>
#include <utility>
#include <vector>

#if defined(_WIN32)
#define NOMINMAX
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace marrow::editor::detail {

namespace {

std::mutex g_rename_callback_mutex;
RenameCallback g_rename_callback;

std::error_code production_rename(
    const std::filesystem::path& source,
    const std::filesystem::path& destination) {
#if defined(_WIN32)
    if (MoveFileExW(
            source.c_str(),
            destination.c_str(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0) {
        return {};
    }
    return std::error_code(
        static_cast<int>(GetLastError()),
        std::system_category());
#else
    if (::rename(source.c_str(), destination.c_str()) == 0) {
        return {};
    }
    return std::error_code(errno, std::generic_category());
#endif
}

enum class Swap {
    Done,
    Refused,
    /// Nothing happened: the system or the file system cannot do it.
    Unavailable,
};

#if !defined(_WIN32)
bool exchange_files(const std::filesystem::path& left, const std::filesystem::path& right) {
#if defined(RENAME_SWAP)
    return ::renamex_np(left.c_str(), right.c_str(), RENAME_SWAP) == 0;
#elif defined(RENAME_EXCHANGE)
    return ::renameat2(
               AT_FDCWD, left.c_str(), AT_FDCWD, right.c_str(), RENAME_EXCHANGE) == 0;
#else
    static_cast<void>(left);
    static_cast<void>(right);
    return false;
#endif
}

bool file_holds(const std::filesystem::path& path, std::string_view text) {
    std::ifstream input(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(input), {}) == text;
}
#endif

/// @brief Puts `source` in place of the file `may_replace` accepts, and of no other.
/// `source` is gone afterwards unless the answer is Unavailable.
Swap replace_if(
    const std::filesystem::path& source,
    const std::filesystem::path& destination,
    std::string_view text,
    const std::function<bool(const std::filesystem::path&)>& may_replace) {
#if defined(_WIN32)
    static_cast<void>(source);
    static_cast<void>(destination);
    static_cast<void>(text);
    static_cast<void>(may_replace);
    return Swap::Unavailable;
#else
    struct stat status {};
    if (::lstat(destination.c_str(), &status) != 0) {
        // Unlike a rename, a link does not replace a file that has just appeared.
        const bool linked = ::link(source.c_str(), destination.c_str()) == 0;
        if (!linked && errno != EEXIST) {
            return Swap::Unavailable;
        }
        ::unlink(source.c_str());
        return linked ? Swap::Done : Swap::Refused;
    }
    if (!exchange_files(source, destination)) {
        return Swap::Unavailable;
    }
    if (may_replace(source)) {
        ::unlink(source.c_str());
        return Swap::Done;
    }
    // What comes out now is `text` again, or else one more version by somebody else. That
    // one stays where it is, beside the destination.
    if (exchange_files(source, destination) && file_holds(source, text)) {
        ::unlink(source.c_str());
    }
    return Swap::Refused;
#endif
}

RenameCallback rename_callback() {
    std::lock_guard<std::mutex> lock(g_rename_callback_mutex);
    return g_rename_callback;
}

} // namespace

std::string write_file_atomically(
    const std::filesystem::path& destination,
    std::string_view text,
    std::string_view subject,
    const std::filesystem::path& mode_source,
    const std::function<bool(const std::filesystem::path&)>& may_replace) {
    std::string error;
    const std::string subject_text(subject);

    const std::filesystem::path parent = destination.parent_path().empty()
        ? std::filesystem::path(".")
        : destination.parent_path();
    std::error_code filesystem_error;
    std::filesystem::create_directories(parent, filesystem_error);
    if (filesystem_error) {
        error = "failed to create " + subject_text + " directory: " +
            filesystem_error.message();
        return error;
    }

#if defined(_WIN32)
    static std::atomic<unsigned long> temporary_sequence{0UL};
    HANDLE output = INVALID_HANDLE_VALUE;
    std::filesystem::path temporary_path;
    for (unsigned int attempt = 0U; attempt < 100U; ++attempt) {
        const unsigned long sequence = temporary_sequence.fetch_add(1UL);
        temporary_path = parent /
            (destination.filename().wstring() + L".tmp." +
             std::to_wstring(GetCurrentProcessId()) + L"." +
             std::to_wstring(sequence));
        output = CreateFileW(
            temporary_path.c_str(),
            GENERIC_WRITE,
            0,
            nullptr,
            CREATE_NEW,
            FILE_ATTRIBUTE_TEMPORARY,
            nullptr);
        if (output != INVALID_HANDLE_VALUE) {
            break;
        }
        const DWORD create_error = GetLastError();
        if (create_error != ERROR_FILE_EXISTS &&
            create_error != ERROR_ALREADY_EXISTS) {
            break;
        }
    }
    if (output == INVALID_HANDLE_VALUE) {
        error = "failed to create temporary " + subject_text + " file: " +
            std::error_code(
                static_cast<int>(GetLastError()),
                std::system_category()).message();
        return error;
    }
#else
    std::string temporary_template =
        (parent / (destination.filename().string() + ".tmp.XXXXXX")).string();
    std::vector<char> temporary_buffer(temporary_template.begin(), temporary_template.end());
    temporary_buffer.push_back('\0');

    int descriptor = ::mkstemp(temporary_buffer.data());
    struct stat existing {};
    if (descriptor >= 0) {
        // mkstemp makes the file private. A file system without modes refuses
        // fchmod, and private is then as good as it gets.
        if (::stat((mode_source.empty() ? destination : mode_source).c_str(), &existing) == 0) {
            static_cast<void>(::fchmod(descriptor, static_cast<mode_t>(existing.st_mode & 0777)));
        } else {
            // Only creating the file applies the umask without changing it, which
            // another thread would notice.
            ::close(descriptor);
            ::unlink(temporary_buffer.data());
            descriptor = ::open(
                temporary_buffer.data(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
        }
    }
    if (descriptor < 0) {
        error = "failed to create temporary " + subject_text + " file: " +
            std::error_code(errno, std::generic_category()).message();
        return error;
    }
    const std::filesystem::path temporary_path(temporary_buffer.data());
#endif

    const auto cleanup_temporary = [&temporary_path]() {
        std::error_code ignored;
        std::filesystem::remove(temporary_path, ignored);
    };

#if defined(_WIN32)
    std::size_t write_offset = 0U;
    while (write_offset < text.size()) {
        const std::size_t remaining = text.size() - write_offset;
        const DWORD requested = static_cast<DWORD>(std::min<std::size_t>(
            remaining,
            static_cast<std::size_t>(std::numeric_limits<DWORD>::max())));
        DWORD written = 0U;
        if (WriteFile(
                output,
                text.data() + write_offset,
                requested,
                &written,
                nullptr) == 0 ||
            written == 0U) {
            const std::error_code write_error(
                static_cast<int>(GetLastError()),
                std::system_category());
            CloseHandle(output);
            cleanup_temporary();
            error = "failed to write temporary " + subject_text + " file: " +
                write_error.message();
            return error;
        }
        write_offset += static_cast<std::size_t>(written);
    }
    if (FlushFileBuffers(output) == 0) {
        const std::error_code flush_error(
            static_cast<int>(GetLastError()),
            std::system_category());
        CloseHandle(output);
        cleanup_temporary();
        error = "failed to flush temporary " + subject_text + " file: " +
            flush_error.message();
        return error;
    }
    if (CloseHandle(output) == 0) {
        const std::error_code close_error(
            static_cast<int>(GetLastError()),
            std::system_category());
        cleanup_temporary();
        error = "failed to close temporary " + subject_text + " file: " +
            close_error.message();
        return error;
    }
#else
    std::FILE* output = ::fdopen(descriptor, "wb");
    if (output == nullptr) {
        const std::error_code open_error(errno, std::generic_category());
        ::close(descriptor);
        cleanup_temporary();
        error = "failed to open temporary " + subject_text + " stream: " +
            open_error.message();
        return error;
    }

    const std::size_t written =
        text.empty() ? 0U : std::fwrite(text.data(), 1U, text.size(), output);
    if (written != text.size() || std::ferror(output) != 0) {
        const int write_errno = errno;
        std::fclose(output);
        cleanup_temporary();
        error = "failed to write temporary " + subject_text + " file";
        if (write_errno != 0) {
            error += ": " +
                std::error_code(write_errno, std::generic_category()).message();
        }
        return error;
    }
    if (std::fflush(output) != 0) {
        const std::error_code flush_error(errno, std::generic_category());
        std::fclose(output);
        cleanup_temporary();
        error = "failed to flush temporary " + subject_text + " file: " +
            flush_error.message();
        return error;
    }
    if (std::fclose(output) != 0) {
        const std::error_code close_error(errno, std::generic_category());
        cleanup_temporary();
        error = "failed to close temporary " + subject_text + " file: " +
            close_error.message();
        return error;
    }
#endif

    const RenameCallback callback = rename_callback();
    if (may_replace) {
        const std::string refused =
            "the " + subject_text + " file is no longer the one to replace";
        if (!may_replace(destination)) {
            cleanup_temporary();
            return refused;
        }
        const Swap swap = callback
            ? Swap::Unavailable
            : replace_if(temporary_path, destination, text, may_replace);
        if (swap == Swap::Refused) {
            return refused;
        }
        if (swap == Swap::Done) {
            return error;
        }
    }

    const std::error_code rename_error = callback
        ? callback(temporary_path, destination)
        : production_rename(temporary_path, destination);
    if (rename_error) {
        cleanup_temporary();
        error = "failed to atomically replace " + subject_text + " file: " +
            rename_error.message();
        return error;
    }

    return error;
}

void set_preference_rename_callback_for_testing(RenameCallback callback) {
    std::lock_guard<std::mutex> lock(g_rename_callback_mutex);
    g_rename_callback = std::move(callback);
}

} // namespace marrow::editor::detail
