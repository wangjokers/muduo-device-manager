#include "Logger.h"
#include <atomic>
#include <iostream>
#include <regex>
#include <set>
#include <sstream>
#include <thread>
#include <vector>

int main()
{
    // Capture only while workers run; no other writer bypasses Logger's lock.
    std::ostringstream captured;
    auto *original = std::cout.rdbuf(captured.rdbuf());
    std::atomic<int> ready{0};
    std::atomic<bool> go{false};
    std::vector<std::thread> workers;
    for (int t = 0; t < 8; ++t)
        workers.emplace_back([t, &ready, &go] {
            ++ready;
            while (!go.load()) std::this_thread::yield();
            for (int i = 0; i < 2000; ++i) {
                if (t % 2) LOG_ERROR("worker=%d seq=%d", t, i);
                else LOG_INFO("worker=%d seq=%d", t, i);
            }
        });
    while (ready.load() != 8) std::this_thread::yield();
    go = true;
    for (auto &worker : workers) worker.join();
    std::cout.rdbuf(original);
    std::istringstream lines(captured.str());
    std::regex pattern(R"(\[(INFO|ERROR)\][0-9]{4}/[0-9]{2}/[0-9]{2} [0-9]{2}:[0-9]{2}:[0-9]{2} : worker=([0-7]) seq=([0-9]+))");
    std::set<std::pair<int, int>> seen;
    std::string line;
    while (std::getline(lines, line)) {
        std::smatch match;
        if (!std::regex_match(line, match, pattern)) return 1;
        int t = std::stoi(match[2]), i = std::stoi(match[3]);
        if (match[1] != (t % 2 ? "ERROR" : "INFO") || i >= 2000 ||
            !seen.emplace(t, i).second) return 2;
    }
    if (seen.size() != 16000) return 3;
    std::cout << "16000 concurrent records: intact, unique, correct severity\n";
}
