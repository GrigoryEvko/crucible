#pragma once

// The version of the guard word of an op, and the version of each kind of file
// that holds guard words.
//
// A replay knows an op again by its guard word (compute_shape_hash of
// vessel/torch/entry_slots.h).  An image of a region (crucible/Serialize.h) and a
// trace file (crucible/TraceLoader.h) hold the word of each op.  When the word of
// one op changes, the files of before hold words that no live op has, so each kind
// of file needs a new version.  The version of a file is an expression of
// GUARD_WORD_VERSION, so one change of this constant changes all of them.
//
// test/test_guard_word_version.cpp holds a list of ops with their guard words.  It is
// red when a word changes.  Raise GUARD_WORD_VERSION then, and write the words of the
// list again.

#include <cstdint>
#include <utility>

namespace crucible {

// The version of the guard word, which only grows.
enum class GuardWordVersion : uint32_t {
};

// The version of all that a kind of file holds beside its guard words: the places of
// the bytes, and each other hash.  It only grows.
enum class FileLayoutVersion : uint32_t {
};

// 1 (2026-12-27): the first counted version.  The word of an input takes an
// independent constant for each lane (crucible/DimHash.h).  The histories of the two
// kinds of files name each change before it.
inline constexpr GuardWordVersion GUARD_WORD_VERSION{1};

// The version of a file with a layout and with the guard words of a version: the sum of
// the two.  Each of them only grows, so a change of one gives a version that no file of
// before has.
[[nodiscard]] consteval uint32_t file_version_of(FileLayoutVersion layout,
                                                 GuardWordVersion words = GUARD_WORD_VERSION) noexcept {
    return std::to_underlying(layout) + std::to_underlying(words);
}

}  // namespace crucible
