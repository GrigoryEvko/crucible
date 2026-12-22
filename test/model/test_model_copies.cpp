// A copy, a fill and a compare of some bytes are accesses of the program.
//
// The compiler adds no call of the sanitizer for a memcpy, a memmove, a memset or a
// memcmp.  The model checker sees the accesses inside the functions of the base
// (src/foundation/os/Memory.cpp), and it gives the checked forms of the C library to
// them (test/model/Doors.cpp).  One program for each function has a race in the last
// byte of its run.  The search finds no race when the function has no instrumentation.
// The same programs with an order between the threads have no failure.  A checked copy that
// does not fit into its object is a failure of the search.

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <foundation/Quarantine.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace model = crucible::test::model;
using model::Cell;
using model::expect_failure;
using enum ::foundation::core::detail::WordOrder;

// The function of an access, and the side of the shared run in it.
enum class Copy : std::uint8_t {
    memcpy_to,
    memcpy_from,
    memmove_to,
    memmove_from,
    memset_to,
    memcmp_first,
    memcmp_second,
    checked_memcpy_to,
    checked_memcpy_from,
    checked_memmove_to,
    checked_memmove_from,
    checked_memset_to,
    // The copy has one byte more than its object.
    checked_memcpy_that_does_not_fit,
};

[[nodiscard]] constexpr bool is_write(Copy copy) noexcept {
    return copy == Copy::memcpy_to || copy == Copy::memmove_to || copy == Copy::memset_to
        || copy == Copy::checked_memcpy_to || copy == Copy::checked_memmove_to || copy == Copy::checked_memset_to;
}

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[model-copies]: the program calls each function that the compiler and the checked headers of the C library call for an access of some bytes")
extern "C" void* __memcpy_chk(void* to, void const* from, std::size_t size, std::size_t capacity) noexcept;
extern "C" void* __memmove_chk(void* to, void const* from, std::size_t size, std::size_t capacity) noexcept;
extern "C" void* __memset_chk(void* to, int value, std::size_t size, std::size_t capacity) noexcept;

constexpr std::size_t kBytes = 24;
constexpr std::size_t kLast = kBytes - 1;

// Makes the access of copy to the run at shared.
void make_access(Copy copy, unsigned char* shared) noexcept {
    unsigned char own[kBytes]{};
    switch (copy) {
        case Copy::memcpy_to:
            __builtin_memcpy(shared, own, kBytes);
            break;
        case Copy::memcpy_from:
            __builtin_memcpy(own, shared, kBytes);
            break;
        case Copy::memmove_to:
            __builtin_memmove(shared, own, kBytes);
            break;
        case Copy::memmove_from:
            __builtin_memmove(own, shared, kBytes);
            break;
        case Copy::memset_to:
            __builtin_memset(shared, 0, kBytes);
            break;
        case Copy::memcmp_first:
            own[0] = static_cast<unsigned char>(__builtin_memcmp(shared, own, kBytes) != 0);
            break;
        case Copy::memcmp_second:
            own[0] = static_cast<unsigned char>(__builtin_memcmp(own, shared, kBytes) != 0);
            break;
        case Copy::checked_memcpy_to:
            __memcpy_chk(shared, own, kBytes, kBytes);
            break;
        case Copy::checked_memcpy_from:
        case Copy::checked_memcpy_that_does_not_fit:
            __memcpy_chk(own, shared, kBytes, copy == Copy::checked_memcpy_from ? kBytes : kLast);
            break;
        case Copy::checked_memmove_to:
            __memmove_chk(shared, own, kBytes, kBytes);
            break;
        case Copy::checked_memmove_from:
            __memmove_chk(own, shared, kBytes, kBytes);
            break;
        case Copy::checked_memset_to:
        default:
            __memset_chk(shared, 0, kBytes, kBytes);
            break;
    }
    // The compiler keeps each read of the run.
    __asm__ volatile("" : : "g"(+own) : "memory");
}

// One thread makes the access, and the other one uses the last byte of the run.  The
// flag gives an order only when it has release and acquire order.
template <bool HasOrder>
void run_copy(model::Run run, Copy copy) noexcept {
    constexpr auto kStore = HasOrder ? release : relaxed;
    constexpr auto kLoad = HasOrder ? acquire : relaxed;
    unsigned char shared[kBytes]{};
    Cell flag{};
    run.threads(
        [&]() noexcept {
            if (is_write(copy))
                make_access(copy, shared);
            else
                shared[kLast] = 1;
            flag.store<kStore>(1);
        },
        [&]() noexcept {
            if (flag.load<kLoad>() == 0) return;
            if (is_write(copy))
                run.require(shared[kLast] == 0, "a read after the flag does not have the byte");
            else
                make_access(copy, shared);
        });
}

// A copy over a word gives the next atomic load the bytes of the copy.
void run_copy_over_a_word(model::Run run) noexcept {
    Cell words[4]{};
    words[3].store<relaxed>(1);
    Cell const next[4]{{2}, {3}, {4}, {5}};
    __builtin_memcpy(&words, &next, sizeof(words));
    run.threads([&]() noexcept { run.require(words[3].load<relaxed>() == 5, "a load does not have the copy"); });
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

}  // namespace

int main() {
    constexpr ::fixy::FixedArray<Copy, 12> kCopies{
        Copy::memcpy_to,           Copy::memcpy_from,        Copy::memmove_to,           Copy::memmove_from,
        Copy::memset_to,           Copy::memcmp_first,       Copy::memcmp_second,        Copy::checked_memcpy_to,
        Copy::checked_memcpy_from, Copy::checked_memmove_to, Copy::checked_memmove_from, Copy::checked_memset_to};
    for (Copy const copy : kCopies) {
        model::explore(::fixy::enum_name_text(copy), {},
                       [copy](model::Run run) noexcept { run_copy<true>(run, copy); });
        expect_failure(::fixy::enum_name_text(copy), "a data race",
                       [copy](model::Run run) noexcept { run_copy<false>(run, copy); });
    }
    model::explore("a copy over a word", {}, run_copy_over_a_word);
    expect_failure("a copy that does not fit", "the program ended the process",
                   [](model::Run run) noexcept { run_copy<true>(run, Copy::checked_memcpy_that_does_not_fit); });
    return 0;
}
