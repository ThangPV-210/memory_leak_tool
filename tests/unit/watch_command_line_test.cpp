#include "command_line.h"

#include <windows.h>

#include <shellapi.h>

#include <gtest/gtest.h>

using mlt::watch::find_program;
using mlt::watch::make_command_line;
using mlt::watch::parse_arguments;
using mlt::watch::Settings;

TEST(WatchCommandLine, HasTheDocumentedDefaults) {
    Settings settings;
    EXPECT_EQ(parse_arguments({L"app.exe", L"--interval", L"5"}, settings), L"");
    EXPECT_EQ(settings.interval_ms, 30'000u);
    EXPECT_EQ(settings.limits.samples, 3u);
    EXPECT_EQ(settings.limits.min_blocks, 10u);
    EXPECT_EQ(settings.limits.min_bytes, 1024u);
    EXPECT_FALSE(settings.fails_on_growth);
    // Options after the program belong to it.
    EXPECT_EQ(settings.command, (std::vector<std::wstring>{L"app.exe", L"--interval", L"5"}));
}

TEST(WatchCommandLine, ReadsEveryOption) {
    Settings settings;
    EXPECT_EQ(parse_arguments(
                  {L"--interval", L"2", L"--samples", L"4", L"--min-blocks", L"5", L"--min-bytes",
                   L"6", L"--out", L"a b.txt", L"--fail-on-growth", L"--", L"-app.exe"},
                  settings),
              L"");
    EXPECT_EQ(settings.interval_ms, 2000u);
    EXPECT_EQ(settings.limits.samples, 4u);
    EXPECT_EQ(settings.limits.min_blocks, 5u);
    EXPECT_EQ(settings.limits.min_bytes, 6u);
    EXPECT_EQ(settings.out_path, L"a b.txt");
    EXPECT_TRUE(settings.fails_on_growth);
    EXPECT_EQ(settings.command, (std::vector<std::wstring>{L"-app.exe"}));
    EXPECT_EQ(parse_arguments({L"--interval-ms", L"200", L"app.exe"}, settings), L"");
    EXPECT_EQ(settings.interval_ms, 200u);
}

TEST(WatchCommandLine, NamesWhatIsWrong) {
    Settings settings;
    EXPECT_EQ(parse_arguments({}, settings), L"no program to run");
    EXPECT_EQ(parse_arguments({L"--intervall", L"5", L"app"}, settings),
              L"unknown option '--intervall'");
    EXPECT_EQ(parse_arguments({L"--out"}, settings), L"no value for --out");
    EXPECT_EQ(parse_arguments({L"--samples", L"100", L"app"}, settings), L"");
    EXPECT_EQ(parse_arguments({L"--samples", L"101", L"app"}, settings),
              L"invalid value '101' for --samples");
    for (const wchar_t* const value : {L"0", L"-1", L"1s", L"", L"99999999999999999999999"}) {
        EXPECT_NE(parse_arguments({L"--interval", value, L"app"}, settings), L"") << value;
    }
}

TEST(WatchCommandLine, FindsAProgramTypedWithSlashesOrWithoutExe) {
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    const std::wstring own_path = path;
    std::wstring typed = own_path.substr(0, own_path.size() - 4);
    for (wchar_t& ch : typed) {
        ch = ch == L'\\' ? L'/' : ch;
    }
    EXPECT_EQ(find_program(typed + L".exe"), own_path);
    EXPECT_EQ(find_program(typed), own_path);
    // A directory is no program.
    const std::wstring typed_directory = typed.substr(0, typed.rfind(L'/'));
    EXPECT_EQ(find_program(typed_directory), typed_directory);
    EXPECT_EQ(find_program(L"app"), L"app");
    EXPECT_EQ(find_program(L"no/such/app"), L"no/such/app");
}

TEST(WatchCommandLine, QuotesArgumentsSoTheyComeBackUnchanged) {
    const std::vector<std::wstring> arguments = {
        L"C:\\my app\\app.exe", L"plain",  L"",    L"with space\\",
        L"quote\"inside",       L"\\\\\"", L"a\tb"};
    int count = 0;
    wchar_t** const split = CommandLineToArgvW(make_command_line(arguments).c_str(), &count);
    ASSERT_NE(split, nullptr);
    EXPECT_EQ(std::vector<std::wstring>(split, split + count), arguments);
    LocalFree(split);
}
