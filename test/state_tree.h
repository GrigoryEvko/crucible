#pragma once

// A tree of files that goes from one state of a disk to the next one, for a test that looks at many states.
//
//   StateTree tree{scratch, "state"};
//   tree.turn_to(entries)    makes the files and the directories of the entries under scratch, and no other one
//   tree.note_read(file)     the test read a file of the tree well
//   tree.was_read(file)      true when the test noted the file, and each state since then has the same bytes in it
//   tree.remove()            removes the tree
//
// Turn
//   Two states in a row differ in few files, and the store of a test has up to 256 directories.  So a file and a
//   directory that both states have stay as they are.  The test opens a store on the tree, and the open can write in
//   the root.  So each turn makes the files of the root again.  Nothing writes under the directories: remove() ends the
//   process when a directory of the last state has another count of entries than the state.
//
// Entries
//   The name of an entry is its path from the root, such as objects/c0/00000000000001.  A directory has a slash at the
//   end of its name.  The entries come in the byte order of their names, so a directory comes before its entries.  They
//   borrow the texts of the state, so the state lives until the next turn or until remove().
//
// The bodies are in state_tree.cpp, which each test of a tree has as a second source.

#include <fixy/Core.h>
#include <fixy/os/Fs.h>

#include <cstddef>

namespace crucible::test {

// A file or a directory of a state (the entries).
struct StateEntry {
    ::fixy::TextView name{};
    ::fixy::TextView bytes{};
    bool was_read = false;
};
using StateEntries = ::fixy::HeapArray<StateEntry>;

class StateTree final {
public:
    StateTree(::fixy::fs::TemporaryDirectory const& scratch, ::fixy::CText name) noexcept;

    StateTree(StateTree const&) = delete("one tree has one owner");
    StateTree& operator=(StateTree const&) = delete("one tree has one owner");
    ~StateTree() = default;

    // Complexity: one listing of the root, one walk of both states, and one more walk and some calls for each entry that
    // only one of them has.
    void turn_to(StateEntries next CRUCIBLE_LIFETIMEBOUND) noexcept;

    void note_read(::fixy::TextView file) noexcept;
    [[nodiscard]] bool was_read(::fixy::TextView file) const noexcept;

    void remove() noexcept;

private:
    void make_directory_(::fixy::TextView name) const noexcept;
    void write_(StateEntry const& entry) const noexcept;
    void remove_(::fixy::TextView name) const noexcept;
    void clear_root_(StateEntries const& next) const noexcept;
    void expect_entries_(std::size_t place) const noexcept;

    ::fixy::fs::TemporaryDirectory const& scratch_;
    ::fixy::CText name_;
    ::fixy::fs::DirectoryHandle root_;
    StateEntries held_{};
};

}  // namespace crucible::test
