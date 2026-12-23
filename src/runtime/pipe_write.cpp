#include "runtime/pipe_write.h"

#include <winternl.h>

#include <cstddef>

// Exported by ntdll.dll, but winternl.h does not declare it.
extern "C" NTSTATUS NTAPI NtQueryInformationFile(HANDLE file, IO_STATUS_BLOCK* status, void* info,
                                                 ULONG info_size, FILE_INFORMATION_CLASS kind);

namespace mlt::runtime {

namespace {

constexpr std::size_t chunk_size = 512;
constexpr ULONGLONG longest_stall_ms = 1000;
constexpr auto pipe_local_information = static_cast<FILE_INFORMATION_CLASS>(24);

struct PipeLocalInformation {
    ULONG type;
    ULONG configuration;
    ULONG max_instances;
    ULONG current_instances;
    ULONG inbound_quota;
    ULONG read_available;
    ULONG outbound_quota;
    ULONG write_quota_available;
    ULONG state;
    ULONG end;
};

bool set_pipe_mode(HANDLE pipe, DWORD mode) {
    return SetNamedPipeHandleState(pipe, &mode, nullptr, nullptr) != 0;
}

}  // namespace

bool write_to_pipe(HANDLE pipe, std::string_view text) {
    ULONGLONG last_progress = GetTickCount64();
    while (!text.empty()) {
        const auto size = static_cast<DWORD>(text.size() < chunk_size ? text.size() : chunk_size);
        PipeLocalInformation info{};
        IO_STATUS_BLOCK status{};
        if (NtQueryInformationFile(pipe, &status, &info, sizeof(info), pipe_local_information) <
            0) {
            // A socket looks like a pipe but has no such information.
            DWORD written = 0;
            return WriteFile(pipe, text.data(), static_cast<DWORD>(text.size()), &written,
                             nullptr) != 0;
        }
        const bool has_room = info.write_quota_available >= size;
        // A reader waiting on an empty pipe also uses up the quota; only a full pipe refuses this.
        const bool has_reader = !has_room && set_pipe_mode(pipe, PIPE_NOWAIT);
        DWORD written = 0;
        const bool failed =
            (has_room || has_reader) && !WriteFile(pipe, text.data(), size, &written, nullptr);
        if (has_reader) {
            set_pipe_mode(pipe, PIPE_WAIT);
        }
        if (failed) {
            return false;
        }
        if (written != 0) {
            text.remove_prefix(written);
            last_progress = GetTickCount64();
        } else if (GetTickCount64() - last_progress >= longest_stall_ms) {
            return false;
        } else {
            Sleep(1);
        }
    }
    return true;
}

}  // namespace mlt::runtime
