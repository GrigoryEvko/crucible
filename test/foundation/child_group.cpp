// The folder of a child group of child_group.h.

#include "child_group.h"

#include <foundation/Quarantine.h>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[makes-child-group]: the test makes a folder of the file system of the kernel, whose removal no door of the base has")
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <string>

namespace test_child_group {

namespace {

std::string path_of(fixy::TextView text) {
    std::string path{};
    for (char const character : text)
        path.push_back(character);
    return path;
}

}  // namespace

bool make_group(fixy::TextView folder) noexcept { return ::mkdir(path_of(folder).c_str(), 0755) == 0; }

bool freeze_group(fixy::TextView file) noexcept {
    int const number = ::open(path_of(file).c_str(), O_WRONLY | O_CLOEXEC);
    if (number < 0) return false;
    bool const is_written = ::write(number, "1", 1) == 1;
    return ::close(number) == 0 && is_written;
}

bool remove_group(fixy::TextView folder) noexcept { return ::rmdir(path_of(folder).c_str()) == 0; }

}  // namespace test_child_group
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
