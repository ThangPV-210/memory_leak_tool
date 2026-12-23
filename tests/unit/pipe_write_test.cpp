#include <winsock2.h>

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

// GetFileType calls a socket a pipe, so a program with such a stderr gets here too.
TEST(PipeWrite, WritesToASocket) {
    WSADATA data{};
    ASSERT_EQ(WSAStartup(MAKEWORD(2, 2), &data), 0);
    const auto make_socket = [] { return WSASocketW(AF_INET, SOCK_STREAM, 0, nullptr, 0, 0); };
    const SOCKET listener = make_socket();
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    auto* const any_address = reinterpret_cast<sockaddr*>(&address);
    int address_size = sizeof(address);
    ASSERT_EQ(bind(listener, any_address, address_size), 0);
    ASSERT_EQ(getsockname(listener, any_address, &address_size), 0);
    ASSERT_EQ(listen(listener, 1), 0);
    const SOCKET writer = make_socket();
    ASSERT_EQ(connect(writer, any_address, address_size), 0);
    const SOCKET reader = accept(listener, nullptr, nullptr);

    const std::string text = make_text();
    std::string received;
    std::thread receiving([&] {
        char buffer[4096];
        int size = 0;
        while ((size = recv(reader, buffer, sizeof(buffer), 0)) > 0) {
            received.append(buffer, static_cast<std::size_t>(size));
        }
    });
    EXPECT_TRUE(write_to_pipe(reinterpret_cast<HANDLE>(writer), text));
    closesocket(writer);
    receiving.join();
    EXPECT_EQ(received, text);
    closesocket(reader);
    closesocket(listener);
    WSACleanup();
}

TEST(PipeWrite, GivesUpWhenNobodyReads) {
    Pipe pipe(4096);
    const ULONGLONG start = GetTickCount64();
    EXPECT_FALSE(write_to_pipe(pipe.write_end, make_text()));
    const ULONGLONG elapsed = GetTickCount64() - start;
    EXPECT_GE(elapsed, 900u);
    EXPECT_LT(elapsed, 5000u);
}
