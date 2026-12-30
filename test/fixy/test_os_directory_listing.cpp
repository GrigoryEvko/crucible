// The listings over the handle of a directory of fixy/os/Fs.h (the
// listings): list_entries gives the entries of a directory in the byte order
// of their names, with their types, and for_each_entry gives the same entries
// in the order of the kernel.  Each listing opens the directory one more
// time, so two listings of one handle give the same entries, and the offset
// of the handle does not move.  A bound below the count gives the capacity
// step, and a handle that holds no descriptor gives the open step with ebadf.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/Fs.h>
#include <foundation/Platform.h>
#include <foundation/core/Array.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Directory.h>

#include <cstddef>
#include <utility>

namespace {

namespace core = ::foundation::core;
namespace eff = ::foundation::effects;
namespace fs = ::fixy::fs;
namespace os = ::foundation::os;
using ::foundation::os::Errno;

using WriteTruncate = ::fixy::atom::fs::mode<fs::open_mode::WriteTruncate>;
using DirectoryRef = fs::DirectoryRef<fs::directory_rights>;

// The context of each door of the test: the file calls, Alloc, IO, Block and
// Nondet.
constexpr ::fixy::TestRunnerCtx kCtx{eff::testing::test()};

// One entry that a visitor of the test kept.  A FixedList holds its elements
// in a union, so the entry holds no Option: has_type tells if type holds the
// type of the entry.
struct KeptEntry {
    core::FixedText<os::kMaxEntryNameBytes> name{};
    bool has_type = false;
    os::FileType type = os::FileType::regular;
};
using KeptEntries = core::FixedList<KeptEntry, 16>;

// A visitor that keeps each entry, at most 16.
[[nodiscard]] auto keep_into(KeptEntries& kept) noexcept {
    return [&kept](os::DirectoryEntry const& entry) noexcept {
        KeptEntry copy{};
        entry.type().match(
            [&copy](os::FileType type) noexcept {
                copy.has_type = true;
                copy.type = type;
            },
            []() noexcept {});
        bool const is_copied = copy.name.append(entry.name().view()).is_ok();
        CRUCIBLE_FATAL_INVARIANT(is_copied);
        bool const is_kept = kept.append(copy).is_ok();
        return is_kept ? os::Visit::proceed : os::Visit::stop;
    };
}

// True when the kept entry at position has the name and the type.
[[nodiscard]] bool holds_entry_at(KeptEntries const& kept, std::size_t position, core::TextView name,
                                  os::FileType type) noexcept {
    return kept.view().get(position).is_some_and([name, type](auto entry) noexcept {
        return entry->name.view() == name && entry->has_type && entry->type == type;
    });
}

// True when one kept entry has the name.  Complexity: linear in the kept
// entries.
[[nodiscard]] bool holds_name(KeptEntries const& kept, core::TextView name) noexcept {
    bool is_held = false;
    for (KeptEntry const& entry : kept.view()) {
        is_held = is_held || entry.name.view() == name;
    }
    return is_held;
}

[[nodiscard]] fs::TemporaryDirectory make_owner() {
    ::foundation::os::RootSet const roots = fs::mint_test_root_set(kCtx, fs::RootPlan{});
    return std::move(fs::mint_temporary_directory(kCtx, roots.ref()).expect("the temporary directory opens")).consume();
}

// Makes the empty regular file name under dir.
void make_file(DirectoryRef dir, fixy::CText name) {
    bool const is_made = fs::mint_file_at<WriteTruncate>(kCtx, dir, name)
                             .match(
                                 [](fixy::Linear<fs::FileOf<WriteTruncate>> opened) {
                                     fs::FileOf<WriteTruncate> const file = std::move(opened).consume();
                                     return file.is_open();
                                 },
                                 [](Errno) { return false; });
    CRUCIBLE_FATAL_INVARIANT(is_made);
}

// Fills dir with the files b, a and B and the directory c.  In the byte order
// of the names, B (0x42) comes before a (0x61).
void fill(DirectoryRef dir) {
    make_file(dir, "b");
    make_file(dir, "a");
    make_file(dir, "B");
    bool const is_made = fs::make_directory_at(kCtx, dir, "c").is_ok();
    CRUCIBLE_FATAL_INVARIANT(is_made);
}

// The entries of dir in the byte order of the names, kept.
[[nodiscard]] KeptEntries sorted_entries_of(DirectoryRef dir) {
    KeptEntries kept{};
    bool const is_listed = fs::list_entries(kCtx, dir, os::EntryBound::constant<16>())
                               .match(
                                   [&kept](os::EntryList list) noexcept {
                                       list.for_each(keep_into(kept));
                                       return true;
                                   },
                                   [](os::ListingError) noexcept { return false; });
    CRUCIBLE_FATAL_INVARIANT(is_listed);
    return kept;
}

// The sorted list gives each entry in the byte order of the names, with its
// type.
void test_lists_in_the_byte_order() {
    fs::TemporaryDirectory const owner = make_owner();
    fill(owner.ref());
    KeptEntries const kept = sorted_entries_of(owner.ref());
    CRUCIBLE_FATAL_INVARIANT(kept.size() == 4);
    CRUCIBLE_FATAL_INVARIANT(holds_entry_at(kept, 0, core::TextView{"B"}, os::FileType::regular));
    CRUCIBLE_FATAL_INVARIANT(holds_entry_at(kept, 1, core::TextView{"a"}, os::FileType::regular));
    CRUCIBLE_FATAL_INVARIANT(holds_entry_at(kept, 2, core::TextView{"b"}, os::FileType::regular));
    CRUCIBLE_FATAL_INVARIANT(holds_entry_at(kept, 3, core::TextView{"c"}, os::FileType::directory));
}

// A context that owns no Alloc lists with the allocation door apart, in the same
// order.
void test_lists_with_the_allocation_door_apart() {
    fs::TemporaryDirectory const owner = make_owner();
    fill(owner.ref());
    auto const reader =
        kCtx.in_row<foundation::effects::Row<foundation::effects::Effect::IO, foundation::effects::Effect::Block>>();
    KeptEntries kept{};
    bool const is_listed = fs::list_entries(reader, kCtx.cap().alloc, owner.ref(), os::EntryBound::constant<16>())
                               .match(
                                   [&kept](os::EntryList list) noexcept {
                                       list.for_each(keep_into(kept));
                                       return true;
                                   },
                                   [](os::ListingError) noexcept { return false; });
    CRUCIBLE_FATAL_INVARIANT(is_listed && kept.size() == 4);
    CRUCIBLE_FATAL_INVARIANT(holds_entry_at(kept, 0, core::TextView{"B"}, os::FileType::regular));
    CRUCIBLE_FATAL_INVARIANT(holds_entry_at(kept, 3, core::TextView{"c"}, os::FileType::directory));
}

// Each listing reads a new open of the directory, so a second listing of one
// handle gives each entry again.  A listing of the descriptor of the handle
// would leave its offset at the end, and the second listing would give no
// entry.
void test_two_listings_give_each_entry() {
    fs::TemporaryDirectory const owner = make_owner();
    fill(owner.ref());
    KeptEntries first{};
    KeptEntries second{};
    bool const is_first = fs::for_each_entry(kCtx, owner.ref(), keep_into(first)).is_ok();
    bool const is_second = fs::for_each_entry(kCtx, owner.ref(), keep_into(second)).is_ok();
    CRUCIBLE_FATAL_INVARIANT(is_first && is_second);
    CRUCIBLE_FATAL_INVARIANT(first.size() == 4 && second.size() == 4);
    KeptEntries const sorted_first = sorted_entries_of(owner.ref());
    KeptEntries const sorted_second = sorted_entries_of(owner.ref());
    CRUCIBLE_FATAL_INVARIANT(sorted_first.size() == 4 && sorted_second.size() == 4);
}

// The listing in the order of the kernel gives the entries of the sorted
// list, and an answer stop ends it after one entry.
void test_streams_the_entries_of_the_list() {
    fs::TemporaryDirectory const owner = make_owner();
    fill(owner.ref());
    KeptEntries streamed{};
    bool const is_streamed = fs::for_each_entry(kCtx, owner.ref(), keep_into(streamed)).is_ok();
    CRUCIBLE_FATAL_INVARIANT(is_streamed);
    KeptEntries const sorted = sorted_entries_of(owner.ref());
    CRUCIBLE_FATAL_INVARIANT(streamed.size() == sorted.size());
    for (KeptEntry const& entry : sorted.view()) {
        CRUCIBLE_FATAL_INVARIANT(holds_name(streamed, entry.name.view()));
    }
    std::size_t visited = 0;
    bool const is_stopped = fs::for_each_entry(kCtx, owner.ref(), [&visited](os::DirectoryEntry const&) noexcept {
                                ++visited;
                                return os::Visit::stop;
                            }).is_ok();
    CRUCIBLE_FATAL_INVARIANT(is_stopped && visited == 1);
}

// A bound below the count of the entries gives the capacity step with
// eoverflow, and no list.
void test_bounds_the_sorted_list() {
    fs::TemporaryDirectory const owner = make_owner();
    fill(owner.ref());
    bool const is_full =
        fs::list_entries(kCtx, owner.ref(), os::EntryBound::constant<2>())
            .err()
            .is_some_and([](os::ListingError error) {
                return error == os::ListingError{.step = os::ListingStep::capacity, .error = Errno::eoverflow};
            });
    CRUCIBLE_FATAL_INVARIANT(is_full);
}

// A handle that holds no descriptor gives the open step with ebadf, and the
// visitor gets no entry.
void test_an_empty_handle_gives_ebadf() {
    fs::DirectoryHandle const empty{};
    std::size_t visited = 0;
    bool const is_refused =
        fs::for_each_entry(kCtx, empty.ref(),
                           [&visited](os::DirectoryEntry const&) noexcept {
                               ++visited;
                               return os::Visit::proceed;
                           })
            .err()
            .is_some_and([](os::ListingError error) {
                return error == os::ListingError{.step = os::ListingStep::open, .error = Errno::ebadf};
            });
    CRUCIBLE_FATAL_INVARIANT(is_refused && visited == 0);
    bool const is_list_refused =
        fs::list_entries(kCtx, empty.ref(), os::EntryBound::constant<2>())
            .err()
            .is_some_and([](os::ListingError error) {
                return error == os::ListingError{.step = os::ListingStep::open, .error = Errno::ebadf};
            });
    CRUCIBLE_FATAL_INVARIANT(is_list_refused);
}

}  // namespace

int main() {
    test_lists_in_the_byte_order();
    test_lists_with_the_allocation_door_apart();
    test_two_listings_give_each_entry();
    test_streams_the_entries_of_the_list();
    test_bounds_the_sorted_list();
    test_an_empty_handle_gives_ebadf();
    return 0;
}
