// The memory helper in a program that holds no code of the base and opens a library of it with dlopen, as
// Python opens the libraries of the PyTorch vessel (fixy/os/MemoryHelper.h).
//
// A thread that is not the first one opens the library, so no hook of the first thread watches its end, and the
// helper looks at the first thread itself.  The first thread then ends with pthread_exit, and it is the last
// thread of the program.  The helper sees that and ends, and the process ends with exit code 0.  Before that:
//
//   - The helper does not start while each thread of the process comes from the program.  After the library had a
//     thread of its own, the helper starts with no call of a door that turns it on.  The program closes the library
//     while the helper lives, and it opens it again.
//   - The process has no free descriptor for some looks of the helper.  The helper stays.
//   - The program prints a text and never flushes it.  The helper is the last thread, so it writes the text out.
//
// The last case opens a library whose constructor starts the helper and turns it off, under the lock of the
// loader.
//
// ThreadSanitizer adds a thread to each process, and that thread never ends.  So a process whose first thread
// ended stays there with no code of the base too, and a case ends its process with exit() there.
//
// Each case runs in a child, and the parent ends a child that lives too long.  A child gives the number of the
// step that failed as its exit code.

#include <foundation/Quarantine.h>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[library-of-the-helper]: a program with no base opens a library with the base, as a foreign host does")
#include <dlfcn.h>
#include <pthread.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string_view>

namespace {

// The parent looks at its child each 10 ms, for at most 60 seconds.  Each case needs less than one.
constexpr unsigned kLook = 10000;
constexpr int kMostLooks = 6000;

using LibraryFunction = std::uint64_t (*)() noexcept;

// Ends the child with the number of the step when the step failed.
void require_step(bool has_worked, int step) noexcept {
    if (!has_worked) ::_exit(step);
}

// Opens the library, and gives the function of that name.
LibraryFunction open_function(char const* name, void*& library) noexcept {
    library = ::dlopen(MEMORY_HELPER_LIBRARY_PATH, RTLD_NOW | RTLD_LOCAL);
    require_step(library != nullptr, 2);
    void* const symbol = ::dlsym(library, name);
    require_step(symbol != nullptr, 3);
    return __builtin_bit_cast(LibraryFunction, symbol);
}

// Opens the library, starts its helper, and closes the library while the helper lives.
void* open_and_close(void* /*argument*/) noexcept {
    void* first = nullptr;
    require_step(open_function("has_helper_with_no_thread_of_the_base", first)() == 0, 14);
    require_step(::dlclose(first) == 0, 5);
    for (int turn = 0; turn < 3; ++turn) {
        void* library = nullptr;
        require_step(open_function("start_memory_helper_of_library", library)() != 0, 4);
        require_step(::dlclose(library) == 0, 5);
    }
    return nullptr;
}

void* look_with_no_descriptor(void* /*argument*/) noexcept {
    void* library = nullptr;
    LibraryFunction const has_helper = open_function("has_helper_after_its_looks", library);
    ::rlimit before{};
    require_step(::getrlimit(RLIMIT_NOFILE, &before) == 0, 6);
    ::rlimit const none{.rlim_cur = 0, .rlim_max = before.rlim_max};
    require_step(::setrlimit(RLIMIT_NOFILE, &none) == 0, 7);
    require_step(has_helper() != 0, 8);
    require_step(::setrlimit(RLIMIT_NOFILE, &before) == 0, 9);
    return nullptr;
}

// Runs the use of the library on a second thread, and then ends the first thread of the child.
template <void* (*Use)(void*) noexcept>
void end_the_first_thread_after() noexcept {
    ::pthread_t user{};
    require_step(::pthread_create(&user, nullptr, Use, nullptr) == 0, 10);
    require_step(::pthread_join(user, nullptr) == 0, 11);
#if defined(__SANITIZE_THREAD__)
    ::exit(0);
#else
    ::pthread_exit(nullptr);
#endif
}

void open_a_library_with_a_constructor() noexcept {
    void* const library = ::dlopen(MEMORY_HELPER_CONSTRUCTOR_PATH, RTLD_NOW | RTLD_LOCAL);
    require_step(library != nullptr, 12);
    require_step(::dlclose(library) == 0, 13);
    ::exit(0);
}

// Waits for the child, and gives its status.  The helper blocks each signal that a thread can block, so only
// SIGKILL ends a child whose helper stays.
int wait_for_child(::pid_t child) noexcept {
    int status = -1;
    for (int look = 0; look < kMostLooks; ++look) {
        if (::waitpid(child, &status, WNOHANG) != 0) return status;
        ::usleep(kLook);
    }
    ::kill(child, SIGKILL);
    ::waitpid(child, &status, 0);
    return status;
}

// Prints the result of a case, and gives one for a failure.
int report_case(char const* name, bool has_passed, int status) noexcept {
    std::printf("  %s: %s (status %d)\n", name, has_passed ? "PASSED" : "FAILED", status);
    std::fflush(stdout);
    return has_passed ? 0 : 1;
}

// Runs the case in a child, and gives one when the child did not end with exit code 0.
int count_failure(char const* name, void (*body)() noexcept) noexcept {
    ::pid_t const child = ::fork();
    if (child == 0) body();
    int const status = child > 0 ? wait_for_child(child) : -1;
    return report_case(name, status == 0, status);
}

constexpr std::string_view kText{"a text that only the end of the process writes"};

// The helper lives for some periods before the first thread ends, so it had the time for each step of its start.
void* let_the_helper_live(void* /*argument*/) noexcept {
    void* library = nullptr;
    require_step(open_function("has_helper_after_its_looks", library)() != 0, 15);
    return nullptr;
}

// The program prints into a pipe and never flushes.  Its last thread is the helper, which then runs the exit functions of
// the C library.  They write the text through a descriptor of the program.  Gives one when the text is not whole.
int count_lost_text(char const* name) noexcept {
    int ends[2] = {-1, -1};
    if (::pipe(ends) != 0) return report_case(name, false, -1);
    ::pid_t const child = ::fork();
    if (child == 0) {
        require_step(::dup2(ends[1], STDOUT_FILENO) == STDOUT_FILENO, 16);
        ::close(ends[0]);
        ::close(ends[1]);
        std::fputs(kText.data(), stdout);
        end_the_first_thread_after<&let_the_helper_live>();
    }
    ::close(ends[1]);
    int const status = child > 0 ? wait_for_child(child) : -1;
    // The read takes one byte more than the text, so a longer output is not the same.  The program has no compare of the
    // base, and a compare of two views would call the one of the C library.
    char text[kText.size() + 2]{};
    bool is_whole = ::read(ends[0], text, sizeof text - 1) > 0 && text[kText.size()] == '\0';
    for (std::size_t place = 0; place < kText.size(); ++place)
        is_whole = is_whole && text[place] == kText[place];
    ::close(ends[0]);
    return report_case(name, status == 0 && is_whole, status);
}

}  // namespace

int main() {
    int failures = count_failure("first_thread_ends_after_a_library", &end_the_first_thread_after<&open_and_close>);
    failures += count_failure("helper_stays_with_no_descriptor", &end_the_first_thread_after<&look_with_no_descriptor>);
    failures += count_lost_text("helper_that_ends_last_writes_the_text");
    failures += count_failure("library_with_a_constructor", &open_a_library_with_a_constructor);
    return failures == 0 ? 0 : 1;
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
