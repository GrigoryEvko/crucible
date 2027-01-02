// A program of the base with no C library (test/bare/BareLibrary.h).  The first argument names the case:
//
//   facts   the arguments, the thread storage, the canary, the memory, the files and the text of a report
//   fatal   a fatal report, which ends the process with its text
//   smash   a function that writes past the end of an object in its frame, which the canary shows
//   code    an exit code that is not zero
//
// The link itself shows that the base needs no other symbol: the program links no library but foundation.

#include "BareLibrary.h"

#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Algorithms.h>
#include <foundation/core/Array.h>
#include <foundation/core/Parse.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Report.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Auxiliary.h>
#include <foundation/os/File.h>
#include <foundation/os/ThreadExit.h>

#include <cstddef>
#include <cstdint>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[raw-frame-and-address]: the test writes past the end of a C array, which each type of the base refuses, and it reads the address of a cell")
// Writes count bytes into an object of eight bytes.
[[gnu::noinline]] static void write_bytes_in_a_frame(std::size_t count) noexcept {
    unsigned char volatile bytes[8]{};
    unsigned char volatile* at = bytes;
    for (std::size_t index = 0; index < count; ++index)
        at[index] = 0x41;
}
template <class T>
[[nodiscard]] static std::uint64_t address_of(T const& object) noexcept {
    return __builtin_bit_cast(std::uint64_t, __builtin_addressof(object));
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

namespace bare = ::crucible::test::bare;
namespace core = ::foundation::core;
namespace os = ::foundation::os;

// The cells of the thread storage: one with a value in the program file, one with zeros, and one with the
// alignment of a cache line.
constinit thread_local std::uint64_t cell_with_a_value = 0x1122334455667788;
constinit thread_local core::FixedArray<std::uint64_t, 16> cells_with_zeros{};
struct alignas(64) CacheLineCell final {
    std::uint64_t value = 77;
    core::FixedArray<std::uint64_t, 7> rest{};
};
constinit thread_local CacheLineCell aligned_cell{};

void test_the_arguments() noexcept {
    CRUCIBLE_FATAL_INVARIANT(bare::argument_at(0).is_some());
    CRUCIBLE_FATAL_INVARIANT(bare::argument_at(1) == core::some(core::TextView{"facts"}));
    CRUCIBLE_FATAL_INVARIANT(bare::argument_at(2) == core::some(core::TextView{"two words"}));
    CRUCIBLE_FATAL_INVARIANT(bare::argument_at(3).is_none());
}

void test_the_thread_storage() noexcept {
    CRUCIBLE_FATAL_INVARIANT(cell_with_a_value == 0x1122334455667788);
    for (std::uint64_t const word : cells_with_zeros)
        CRUCIBLE_FATAL_INVARIANT(word == 0);
    CRUCIBLE_FATAL_INVARIANT(aligned_cell.value == 77);
    CRUCIBLE_FATAL_INVARIANT(address_of(aligned_cell) % 64 == 0);
    cell_with_a_value = 5;
    CRUCIBLE_FATAL_INVARIANT(cell_with_a_value == 5);
}

// The part of a text before the first such character, or the whole text.  Complexity: O(n).
[[nodiscard]] core::TextView part_before(core::TextView text, char end) noexcept {
    std::size_t count = 0;
    while (count < text.size() && *text.suffix_after(count).begin() != end)
        ++count;
    return text.prefix_up_to(count);
}

// The access of the map of the process that holds an address, such as r--p, or an empty text for no such map.  Each
// line of the text begins with the first address and the end of a map, such as 7f00-7f80.
[[nodiscard]] core::TextView access_at(core::TextView maps, std::uint64_t address) noexcept {
    while (maps.size() > 0) {
        core::TextView const line = part_before(maps, '\n');
        core::TextView const first = part_before(line, '-');
        core::TextView const rest = line.suffix_after(first.size() + 1);
        core::TextView const end = part_before(rest, ' ');
        if (address >= core::parse_hex<std::uint64_t>(first).expect("a map has a first address")
            && address < core::parse_hex<std::uint64_t>(end).expect("a map has an end"))
            return rest.suffix_after(end.size() + 1).prefix_up_to(4);
        maps = maps.suffix_after(line.size() + 1);
    }
    return core::TextView{};
}

// Texts whose addresses the start of the program completed, and a cell that the program can write.
constinit core::FixedArray<core::TextView, 2> const relocated_texts{core::TextView{"first"}, core::TextView{"second"}};
constinit std::uint64_t written_cell = 1;

void test_the_relocated_data() noexcept {
    std::uint64_t letters = 0;
    for (core::TextView const& text : relocated_texts)
        letters += text.size();
    CRUCIBLE_FATAL_INVARIANT(letters == 11);
    CRUCIBLE_FATAL_INVARIANT(relocated_texts.at(core::index<1>()) == core::TextView{"second"});
    core::FixedText<16384> maps{};
    auto const test = ::foundation::effects::testing::test();
    os::read_file(test.io, test.block, "/proc/self/maps", maps).expect("the kernel gives the maps of the process");
    CRUCIBLE_FATAL_INVARIANT(access_at(maps.view(), address_of(relocated_texts)) == core::TextView{"r--p"});
    CRUCIBLE_FATAL_INVARIANT(access_at(maps.view(), address_of(written_cell)) == core::TextView{"rw-p"});
}

void test_the_canary() noexcept {
    bare::RandomWords const words = bare::read_guard_words();
    CRUCIBLE_FATAL_INVARIANT(words == bare::read_random_words());
    CRUCIBLE_FATAL_INVARIANT(words.canary != 0 && (words.canary & 0xFF) == 0);
    CRUCIBLE_FATAL_INVARIANT(words.pointer_guard != 0 && words.pointer_guard != words.canary);
}

void test_the_start_functions_of_the_base() noexcept {
    std::uint64_t const page = os::read_auxiliary(os::AuxiliaryEntry::page_size).value_or(0);
    CRUCIBLE_FATAL_INVARIANT(page >= 4096 && page % 4096 == 0);
    CRUCIBLE_FATAL_INVARIANT(os::has_thread_exit_key());
    CRUCIBLE_FATAL_INVARIANT(os::run_at_thread_exit(os::ThreadExitPlace::first_probe, [] noexcept {}).is_ok());
}

void test_the_memory() noexcept {
    core::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    auto const box = core::mint_box<std::uint64_t>(alloc, std::uint64_t{42});
    CRUCIBLE_FATAL_INVARIANT(*box == 42);
    for (std::uint32_t round = 0; round < 3; ++round) {
        auto const words =
            core::mint_heap_array_with<std::uint64_t>(alloc, core::HeapCount<std::uint64_t>::constant<200000>(),
                                                      [](std::size_t index) noexcept { return std::uint64_t{index}; });
        std::uint64_t sum = 0;
        for (std::uint64_t const word : words)
            sum += word;
        CRUCIBLE_FATAL_INVARIANT(sum == std::uint64_t{200000} * 199999 / 2);
    }
}

// Complexity: O(n * m) in the two texts.
[[nodiscard]] bool has_part(core::TextView text, core::TextView part) noexcept {
    for (std::size_t position = 0; position < text.size(); ++position)
        if (core::starts_with(text.suffix_after(position), part)) return true;
    return false;
}

// The process has no library: each map with a file is the program itself or a part of the kernel.
void test_no_library_is_there() noexcept {
    core::FixedText<16384> maps{};
    auto const test = ::foundation::effects::testing::test();
    os::read_file(test.io, test.block, "/proc/self/maps", maps).expect("the kernel gives the maps of the process");
    CRUCIBLE_FATAL_INVARIANT(maps.size() > 0 && maps.size() < 16384);
    CRUCIBLE_FATAL_INVARIANT(has_part(maps.view(), core::TextView{"test_bare_program"}));
    CRUCIBLE_FATAL_INVARIANT(!has_part(maps.view(), core::TextView{".so"}));
}

}  // namespace

std::uint8_t crucible::test::bare::run_bare_program() noexcept {
    core::TextView const wanted = argument_at(1).value_or(core::TextView{"facts"});
    if (wanted == core::TextView{"fatal"}) core::fatal("the program stops here on purpose, with the number {}", 1712);
    if (wanted == core::TextView{"smash"}) {
        write_bytes_in_a_frame(64);
        return 0;
    }
    if (wanted == core::TextView{"code"}) return 3;
    test_the_arguments();
    test_the_thread_storage();
    test_the_relocated_data();
    test_the_canary();
    test_the_start_functions_of_the_base();
    test_the_memory();
    test_no_library_is_there();
    core::report(core::Sink::Out, "test_bare_program: all tests passed, page {} bytes\n",
                 os::read_auxiliary(os::AuxiliaryEntry::page_size).value_or(0));
    return 0;
}
