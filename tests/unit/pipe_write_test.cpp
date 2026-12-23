#include "runtime/pipe_write.h"

#include <gtest/gtest.h>

#include <string>
#include <thread>

using mlt::runtime::write_to_pipe;

namespace {

struct Pipe {
    HANDLE read_end = nullptr;
    HANDLE write_end = nullptr;
    explicit Pipe(DWORD size) { CreatePipe(&read_end, &write_end, nullptr, size); }
    ~Pipe() {
        CloseHandle(read_end);
        close_write_end();
    }
    void close_write_end() {
        if (write_end != nullptr) {
            CloseHandle(write_end);
            write_end = nullptr;
        }
    }
};

std::string make_text() {
    std::string text;
    for (int index = 0; index < 5000; ++index) {
        text += "line " + std::to_string(index) + '\n';
    }
    return text;
}

std::string read_all(HANDLE pipe, DWORD buffer_size) {
    std::string buffer(buffer_size, '\0');
    std::string text;
    DWORD read = 0;
    while (ReadFile(pipe, buffer.data(), buffer_size, &read, nullptr)) {
        text.append(buffer, 0, read);
    }
    return text;
}

}  // namespace

// A pending read as large as the pipe leaves the writer no quota, though the pipe is empty.
TEST(PipeWrite, GivesAWaitingReaderEverything) {
    const std::string text = make_text();
    for (const DWORD pipe_size : {512u, 4096u}) {
        for (const DWORD buffer_size : {100u, 65536u}) {
            Pipe pipe(pipe_size);
            std::string received;
            std::thread reader([&] { received = read_all(pipe.read_end, buffer_size); });
            Sleep(20);
            EXPECT_TRUE(write_to_pipe(pipe.write_end, text));
            pipe.close_write_end();
            reader.join();
            EXPECT_EQ(received, text) << pipe_size << ' ' << buffer_size;
        }
    }
}

TEST(PipeWrite, GivesUpWhenNobodyReads) {
    Pipe pipe(4096);
    const ULONGLONG start = GetTickCount64();
    EXPECT_FALSE(write_to_pipe(pipe.write_end, make_text()));
    const ULONGLONG elapsed = GetTickCount64() - start;
    EXPECT_GE(elapsed, 900u);
    EXPECT_LT(elapsed, 5000u);
}
