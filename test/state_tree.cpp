// The bodies of the tree of a state (test/state_tree.h).

#include "state_tree.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Directory.h>
#include <foundation/os/Errno.h>
#include <foundation/os/PathText.h>

#include <cstddef>
#include <utility>

namespace crucible::test {

namespace {

using EntryPath = ::foundation::os::PathText<96>;
using Truncate = ::fixy::atom::fs::mode<::fixy::fs::open_mode::WriteTruncate>;
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
constexpr auto kMostEntries = ::foundation::os::EntryBound::constant<4096>();

[[nodiscard]] StateEntry entry_at(StateEntries const& entries, std::size_t place) noexcept {
    return *entries.get(place).expect("a place of a walk has an entry");
}

// A search for the names of one state in the other one.  Both have the same order, so a search starts behind the entry
// that the last one found.
class Walk final {
public:
    explicit Walk(StateEntries const& entries) noexcept : entries_{entries} {}

    // Complexity: one compare for a name that both states have at the next place, and one walk for each other name.
    [[nodiscard]] ::fixy::Option<StateEntry> find(::fixy::TextView name) noexcept {
        for (std::size_t step = 0; step < entries_.size(); ++step) {
            std::size_t const place = (place_ + step) % entries_.size();
            StateEntry const entry = entry_at(entries_, place);
            if (entry.name != name) continue;
            place_ = place + 1;
            return ::fixy::some(StateEntry{entry});
        }
        return ::fixy::none;
    }

private:
    StateEntries const& entries_;
    std::size_t place_ = 0;
};

[[nodiscard]] bool is_directory(::fixy::TextView name) noexcept { return ::fixy::ends_with(name, "/"); }

[[nodiscard]] bool is_in_root(::fixy::TextView name) noexcept {
    return ::fixy::find(name, '/').value_or(name.size()) + 1 >= name.size();
}

[[nodiscard]] EntryPath path_of(::fixy::TextView name) noexcept {
    EntryPath path{};
    path.append(is_directory(name) ? name.prefix_up_to(name.size() - 1) : name)
        .expect("the name of an entry fits a path");
    return path;
}

[[nodiscard]] ::fixy::fs::DirectoryHandle make_root(::fixy::fs::TemporaryDirectory const& scratch,
                                                    ::fixy::CText name) noexcept {
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::fs::make_directory_at(kTest, scratch.ref(), name).is_ok());
    return ::fixy::fs::open_directory_at(kTest, scratch.ref(), name).expect("the root of the states opens");
}

}  // namespace

StateTree::StateTree(::fixy::fs::TemporaryDirectory const& scratch, ::fixy::CText name) noexcept
    : scratch_{scratch}, name_{name}, root_{make_root(scratch, name)} {}

void StateTree::turn_to(StateEntries next CRUCIBLE_LIFETIMEBOUND) noexcept {
    clear_root_(next);
    Walk kept{next};
    for (StateEntry const& entry : held_.view())
        if (kept.find(entry.name).is_none() && !is_in_root(entry.name)) remove_(entry.name);
    Walk old{held_};
    for (std::size_t place = 0; place < next.size(); ++place) {
        StateEntry entry = entry_at(next, place);
        ::fixy::Option<StateEntry> const before = old.find(entry.name);
        if (is_directory(entry.name)) {
            if (before.is_none()) make_directory_(entry.name);
            continue;
        }
        StateEntry const file =
            before.match([](StateEntry const& held) noexcept { return held; }, []() noexcept { return StateEntry{}; });
        bool const has_same_bytes = before.is_some() && file.bytes == entry.bytes;
        if (!has_same_bytes || is_in_root(entry.name)) write_(entry);
        entry.was_read = has_same_bytes && file.was_read;
        next.set(place, entry);
    }
    held_ = std::move(next);
}

void StateTree::note_read(::fixy::TextView file) noexcept {
    for (std::size_t place = 0; place < held_.size(); ++place) {
        StateEntry entry = entry_at(held_, place);
        if (entry.name != file) continue;
        entry.was_read = true;
        held_.set(place, entry);
    }
}

bool StateTree::was_read(::fixy::TextView file) const noexcept {
    return held_.view().walk().any_of(
        [file](StateEntry const& entry) noexcept { return entry.was_read && entry.name == file; });
}

void StateTree::remove() noexcept {
    for (std::size_t place = 0; place < held_.size(); ++place)
        if (is_directory(entry_at(held_, place).name)) expect_entries_(place);
    held_ = StateEntries{};
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::fs::remove_tree_at(kTest, scratch_.ref(), name_).is_ok());
}

void StateTree::make_directory_(::fixy::TextView name) const noexcept {
    EntryPath const path = path_of(name);
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::fs::make_directory_at(kTest, root_.ref(), path.c_text()).is_ok());
}

void StateTree::write_(StateEntry const& entry) const noexcept {
    EntryPath const path = path_of(entry.name);
    ::fixy::fs::FileOf<Truncate> const file = ::fixy::fs::mint_file_at<Truncate>(kTest, root_.ref(), path.c_text())
                                                  .expect("a file of a state opens")
                                                  .consume();
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::fs::write_full(kTest, file.ref(), entry.bytes).is_ok());
}

// The removal of a directory takes its entries too, so a later one of them is not there.
void StateTree::remove_(::fixy::TextView name) const noexcept {
    EntryPath const path = path_of(name);
    auto const removed = ::fixy::fs::remove_tree_at(kTest, root_.ref(), path.c_text());
    CRUCIBLE_TEST_ASSERT(kTest, removed.is_ok() || removed.err() == ::fixy::some(::foundation::os::Errno::enoent));
}

// Removes each entry of the root other than a directory that both states have.
void StateTree::clear_root_(StateEntries const& next) const noexcept {
    ::foundation::os::EntryList const listed =
        ::fixy::fs::list_entries(kTest, root_.ref(), kMostEntries).expect("the root of a state lists its entries");
    listed.for_each([this, &next](::foundation::os::DirectoryEntry const& entry) noexcept {
        EntryPath directory{};
        directory.append(entry.name().view()).expect("the name of an entry fits a path");
        directory.append('/').expect("the name of a directory fits a path");
        ::fixy::TextView const name = directory.c_text().view();
        auto const has_name = [name](StateEntry const& held) noexcept { return held.name == name; };
        if (!held_.view().walk().any_of(has_name) || !next.view().walk().any_of(has_name)) remove_(entry.name().view());
        return ::foundation::os::Visit::proceed;
    });
}

// Ends the process when the directory at place has another count of entries than its state.
void StateTree::expect_entries_(std::size_t place) const noexcept {
    ::fixy::TextView const directory = entry_at(held_, place).name;
    std::size_t count = 0;
    for (std::size_t next = place + 1; next < held_.size(); ++next) {
        ::fixy::TextView const name = entry_at(held_, next).name;
        if (!::fixy::starts_with(name, directory)) break;
        if (is_in_root(name.suffix_after(directory.size()))) ++count;
    }
    EntryPath const path = path_of(directory);
    ::fixy::fs::DirectoryHandle const opened =
        ::fixy::fs::open_directory_at(kTest, root_.ref(), path.c_text()).expect("a directory of a state opens");
    ::foundation::os::EntryList const listed =
        ::fixy::fs::list_entries(kTest, opened.ref(), kMostEntries).expect("a directory of a state lists its entries");
    CRUCIBLE_TEST_ASSERT(kTest, listed.count() == count && "a look changes no directory of a state");
}

}  // namespace crucible::test
