#include <gtest/gtest.h>

#include <cstdint>
#include <string>

#include "core/formatter.h"

using mlt::core::Formatter;
using mlt::core::hex_dump_line_size;

namespace {

template <class Write>
std::string format_with(Write&& write) {
    char buffer[128];
    Formatter out(buffer, sizeof(buffer));
    write(out);
    EXPECT_EQ(buffer[out.length()], '\0');
    return std::string(buffer, out.length());
}

std::string thousands(std::uint64_t value) {
    return format_with([&](Formatter& out) { out.put_thousands(value); });
}

std::string bytes(std::uint64_t value) {
    return format_with([&](Formatter& out) { out.put_bytes(value); });
}

std::string hex_dump(const unsigned char* data, std::size_t length) {
    return format_with([&](Formatter& out) { out.put_hex_dump(data, length); });
}

}  // namespace

TEST(Formatter, ThousandsSeparators) {
    EXPECT_EQ(thousands(0), "0");
    EXPECT_EQ(thousands(999), "999");
    EXPECT_EQ(thousands(1000), "1,000");
    EXPECT_EQ(thousands(1234567), "1,234,567");
    EXPECT_EQ(thousands(UINT64_MAX), "18,446,744,073,709,551,615");
}

TEST(Formatter, TruncatesToCapacity) {
    char buffer[6];
    Formatter out(buffer, sizeof(buffer));
    out.put("hello world");
    out.put('x');
    out.put_decimal(42);
    EXPECT_EQ(out.length(), 5u);
    EXPECT_STREQ(buffer, "hello");

    Formatter empty(nullptr, 0);
    empty.put("abc");
    empty.put('x');
    empty.put_thousands(1000);
    EXPECT_EQ(empty.length(), 0u);
}

TEST(Formatter, BytesPickUnit) {
    EXPECT_EQ(bytes(0), "0 B");
    EXPECT_EQ(bytes(1023), "1023 B");
    EXPECT_EQ(bytes(1536), "1.5 KB");
    EXPECT_EQ(bytes(2516582), "2.4 MB");
    EXPECT_EQ(bytes(std::uint64_t{3} << 30), "3.0 GB");
}

TEST(Formatter, BytesRoundingCarriesToNextUnit) {
    EXPECT_EQ(bytes(2047), "2.0 KB");
    EXPECT_EQ(bytes(1048575), "1.0 MB");
    EXPECT_EQ(bytes((std::uint64_t{1} << 30) - 1), "1.0 GB");
    EXPECT_EQ(bytes(std::uint64_t{1} << 40), "1024.0 GB");
}

TEST(Formatter, HexDumpFullLine) {
    const unsigned char data[16] = {'p',  'a',  'r',  's',  'e',  'd',  0x00, 0xcd,
                                    0xcd, 0xcd, 0xcd, 0xcd, 0xcd, 0xcd, 0xcd, 0xcd};
    const std::string line = hex_dump(data, sizeof(data));
    EXPECT_EQ(line, "70 61 72 73 65 64 00 cd  cd cd cd cd cd cd cd cd  parsed..........");
    EXPECT_EQ(line.size() + 1, hex_dump_line_size);
}

TEST(Formatter, HexDumpShortLineKeepsAsciiColumn) {
    const unsigned char data[3] = {'a', 'b', 'c'};
    const std::string line = hex_dump(data, sizeof(data));
    const std::string expected =
        "61 62 63 " + std::string(15, ' ') + " " + std::string(24, ' ') + " abc";
    EXPECT_EQ(line, expected);
    EXPECT_EQ(line.substr(hex_dump_line_size - 1 - 16), "abc");
}

TEST(Formatter, HexDumpCapsAtSixteenBytes) {
    unsigned char data[20];
    for (std::size_t index = 0; index < sizeof(data); ++index) {
        data[index] = static_cast<unsigned char>('A' + index);
    }
    const std::string line = hex_dump(data, sizeof(data));
    EXPECT_EQ(line.size() + 1, hex_dump_line_size);
    EXPECT_EQ(line.substr(line.size() - 16), "ABCDEFGHIJKLMNOP");
}

TEST(Formatter, AppendsPiecesIntoOneLine) {
    const std::string line = format_with([](Formatter& out) {
        out.put("main.cpp");
        out.put('(');
        out.put_decimal(42);
        out.put("): warning MLT001: ");
        out.put_thousands(1536);
        out.put(" bytes in ");
        out.put_thousands(3);
        out.put(" blocks (");
        out.put_bytes(1536);
        out.put(')');
    });
    EXPECT_EQ(line, "main.cpp(42): warning MLT001: 1,536 bytes in 3 blocks (1.5 KB)");
}
