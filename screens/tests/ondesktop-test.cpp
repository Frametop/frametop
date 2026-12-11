// ondesktop.h: a game on the Frametop desktop runs while a file's process does; the others' files go.
//
//   g++ -std=c++17 -Iscreens screens/tests/ondesktop-test.cpp
#include "ondesktop.h"

#include <sys/wait.h>
#include <unistd.h>
#include <cstdio>
#include <fstream>

static int failures = 0;
#define CHECK(cond)                                                                \
    do {                                                                           \
        if (!(cond)) std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond), ++failures; \
    } while (0)

int main() {
    namespace fs = std::filesystem;
    char tmp[] = "/tmp/ondesktop-test.XXXXXX";
    if (!mkdtemp(tmp)) return 1;
    const std::string dir = std::string(tmp) + "/frametop-ondesktop";
    CHECK(!ondesktop::Running(dir));   // no folder
    fs::create_directory(dir);
    CHECK(!ondesktop::Running(dir));
    const pid_t game = fork();
    if (!game) pause(), _exit(0);
    const std::string mark = dir + "/" + std::to_string(game);
    std::ofstream{mark};
    std::ofstream{dir + "/junk"};
    CHECK(ondesktop::Running(dir) && fs::exists(mark) && !fs::exists(dir + "/junk"));
    kill(game, SIGKILL), waitpid(game, nullptr, 0);
    CHECK(!ondesktop::Running(dir) && !fs::exists(mark));
    fs::remove_all(tmp);
    if (failures) return std::printf("ondesktop-test: %d failed\n", failures), 1;
    std::printf("ondesktop-test: ok\n");
    return 0;
}
