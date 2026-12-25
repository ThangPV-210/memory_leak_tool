#include <process.h>

#include <algorithm>
#include <clocale>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <locale>
#include <mutex>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include "scenario.h"

namespace {

std::mutex output_mutex;

void use_stdio() {
    std::printf("%f\n", 2.5);
    // CTest runs the exes of this source at the same time, in one directory.
    const std::string file_name = "static_crt_rich_" + std::to_string(_getpid()) + ".txt";
    std::FILE* file = nullptr;
    if (fopen_s(&file, file_name.c_str(), "w") == 0) {
        std::fputs("text", file);
        std::fclose(file);
    }
    std::ofstream(file_name) << "more text";
    // The overload that throws would end in a dialog of the debug CRT.
    std::error_code remove_error;
    std::filesystem::remove(file_name, remove_error);
}

void use_locales() {
    std::setlocale(LC_ALL, "");
    std::cout << 1.5 << ' ' << std::hex << 255 << '\n';
    std::wcout << L"wide " << 7 << '\n';
    std::ostringstream text;
    text.imbue(std::locale("en-US"));
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    localtime_s(&local, &now);
    text << 1234567 << ' ' << std::put_money(1234.0L) << std::put_time(&local, "%c");
    std::istringstream input("12 3.5");
    int whole = 0;
    double real = 0;
    input >> whole >> real;
    std::cout << text.str() << whole << real << '\n';
    std::locale::global(std::locale("en-US"));
}

void use_threads() {
    std::vector<std::thread> threads;
    for (int index = 0; index < 4; ++index) {
        threads.emplace_back([index] {
            const std::lock_guard<std::mutex> lock(output_mutex);
            char message[64];
            strerror_s(message, index);
            std::cout << message << '\n';
        });
    }
    std::for_each(threads.begin(), threads.end(), [](std::thread& thread) { thread.join(); });
}

}  // namespace

// Leaks nothing of its own, but leaves the CRT with many blocks.
int main() {
    use_stdio();
    use_locales();
    use_threads();
    std::cout << std::regex_replace("a1b2", std::regex("[0-9]"), "x") << '\n';
    try {
        throw std::runtime_error("message");
    } catch (const std::exception& error) {
        std::cout << error.what() << '\n';
    }
    _putenv_s("MLT_STATIC_CRT_RICH", "1");
    std::atexit([] {});
    return mlt::test::finish();
}
