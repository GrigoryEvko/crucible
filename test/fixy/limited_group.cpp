// The groups of limited_group.h.

#include "limited_group.h"

#include <foundation/Quarantine.h>
#include <foundation/alloc/Purge.h>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[makes-limited-group]: the test limits a cgroup of its own, and no door of the base makes one")
#include <fcntl.h>
#include <sched.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <string>
#include <utility>

namespace test_limited_group {

namespace {

// The process that made the groups, whose child finds them by its number.
pid_t maker = 0;
// True in a process whose view of the cgroups starts at the inner group.
bool has_own_view = false;

std::string path_of(GroupLevel level) {
    if (has_own_view) return level == GroupLevel::inner ? "/sys/fs/cgroup/part" : "/no-such-group";
    std::string const user = std::to_string(::getuid());
    std::string const outer = "/sys/fs/cgroup/user.slice/user-" + user + ".slice/user@" + user
                            + ".service/crucible-limit-of-" + std::to_string(maker);
    return level == GroupLevel::outer ? outer : outer + "/inner";
}

bool write_text(std::string const& path, std::string const& text) {
    int const number = ::open(path.c_str(), O_WRONLY | O_CLOEXEC);
    if (number < 0) return false;
    bool const is_written = std::cmp_equal(::write(number, text.data(), text.size()), text.size());
    return ::close(number) == 0 && is_written;
}

std::string read_text(std::string const& path) {
    std::string text(4096, '\0');
    int const number = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (number < 0) return {};
    ssize_t const taken = ::read(number, text.data(), text.size());
    static_cast<void>(::close(number));
    text.resize(fixy::narrow<std::size_t>(taken).value_or(0));
    return text;
}

// The number behind the name in a file with one number on each line, or zero.
std::uint64_t read_number(std::string const& path, std::string const& name) {
    std::string const text = read_text(path);
    std::size_t const at = text.find(name);
    return at == std::string::npos ? 0 : std::strtoull(text.c_str() + at + name.size(), nullptr, 10);
}

// True when the step holds in a child of the process.
bool holds_in_child(bool (&step)() noexcept) {
    pid_t const child = ::fork();
    if (child == 0) ::_exit(step() ? 0 : 1);
    int status = 0;
    return child > 0 && ::waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

}  // namespace

bool make_groups() noexcept {
    maker = ::getpid();
    std::string const outer = path_of(GroupLevel::outer);
    if (::mkdir(outer.c_str(), 0755) != 0) return false;
    // The kernel lets no process of a login session enter the group, because its own group belongs to root.
    bool const is_made = write_text(outer + "/cgroup.subtree_control", "+memory")
                      && ::mkdir(path_of(GroupLevel::inner).c_str(), 0755) == 0 && holds_in_child(enter_inner_group);
    if (!is_made) remove_groups();
    return is_made;
}

void remove_groups() noexcept {
    // The group that a child with a view of its own made.
    static_cast<void>(::rmdir((path_of(GroupLevel::inner) + "/part").c_str()));
    static_cast<void>(::rmdir(path_of(GroupLevel::inner).c_str()));
    static_cast<void>(::rmdir(path_of(GroupLevel::outer).c_str()));
}

bool enter_inner_group() noexcept {
    return write_text(path_of(GroupLevel::inner) + "/cgroup.procs", std::to_string(::getpid()));
}

bool enter_own_view() noexcept {
    std::string const user = std::to_string(::getuid()), group = std::to_string(::getgid());
    if (!enter_inner_group() || ::unshare(CLONE_NEWUSER | CLONE_NEWNS | CLONE_NEWCGROUP) != 0) return false;
    // A child of a test writes no core file, and then its files in /proc belong to root.  So it can write one for the time
    // of these three writes.
    int const can_dump = ::prctl(PR_GET_DUMPABLE);
    bool const has_names = ::prctl(PR_SET_DUMPABLE, 1) == 0 && write_text("/proc/self/setgroups", "deny")
                        && write_text("/proc/self/uid_map", user + " " + user + " 1")
                        && write_text("/proc/self/gid_map", group + " " + group + " 1")
                        && ::prctl(PR_SET_DUMPABLE, can_dump) == 0;
    // The kernel refuses a mount of one file system over itself, so another one lies between the two.
    bool const has_mounts = has_names && ::mount("none", "/sys/fs/cgroup", "tmpfs", 0, nullptr) == 0
                         && ::mount("none", "/sys/fs/cgroup", "cgroup2", 0, nullptr) == 0;
    if (!has_mounts) return false;
    has_own_view = true;
    // A group gives its children the controller of the memory only when it holds no process itself.
    bool const is_made = ::mkdir(path_of(GroupLevel::inner).c_str(), 0755) == 0 || errno == EEXIST;
    return is_made && enter_inner_group() && write_text("/sys/fs/cgroup/cgroup.subtree_control", "+memory");
}

bool can_child_enter_own_view() noexcept { return holds_in_child(enter_own_view); }

bool limit_group(GroupLevel level, std::uint64_t bytes_more) noexcept {
    std::uint64_t const used = std::strtoull(read_text(path_of(level) + "/memory.current").c_str(), nullptr, 10);
    return used != 0 && write_text(path_of(level) + "/memory.high", std::to_string(used + bytes_more));
}

bool take_swap_from_group(GroupLevel level) noexcept {
    std::string const file = path_of(level) + "/memory.swap.max";
    // A kernel with no swap has no such file.
    return ::access(file.c_str(), F_OK) != 0 || write_text(file, "0");
}

bool open_group(GroupLevel level) noexcept { return write_text(path_of(level) + "/memory.high", "max"); }

std::uint64_t count_hits(GroupLevel level) noexcept {
    return read_number(path_of(level) + "/memory.events.local", "high ");
}

std::uint64_t count_offered_pages(GroupLevel level) noexcept {
    return read_number(path_of(level) + "/memory.stat", "pglazyfree ");
}

void touch_fresh_bytes(std::uint64_t bytes, LastWrite last) noexcept {
    constexpr std::uint64_t kPage = 4096;
    void* const first = ::mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (first == MAP_FAILED) return;
    for (std::uint64_t offset = 0; offset < bytes; offset += kPage) {
        bool const should_look = last == LastWrite::before_shortage && offset % (64 * kPage) == 0;
        if (should_look && !::foundation::alloc::process_shortage.is_over()) break;
        static_cast<unsigned char volatile*>(first)[offset] = 1;
    }
    static_cast<void>(::munmap(first, bytes));
}

}  // namespace test_limited_group
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
