#pragma once

// The word that a transport moves for a choice or for a keyed step: the
// label word of a key, or the position of a branch.  The event log records
// the same word for a Select and an Offer of a keyed choice.  It holds the
// 64 bits of the word and costs what the integer costs.  The registry gives
// each word (branch_wire_word_v of fixy/session/Transport.h and
// step_wire_word_v of fixy/session/Protocol.h).  A transport that reads a
// raw wire makes the word at that edge with LabelWord{raw}, and it writes
// the word to the wire with std::to_underlying.

#include <cstdint>

namespace fixy::session {

enum class LabelWord : std::uint64_t {
};

// A label declares its wire number with stable_number of
// foundation/reflect/StableNumber.h, an annotation of the type that names the
// label:
//
//   struct [[=::foundation::reflect::stable_number{7}]] Shrink {};
//
// The label word of a key whose label declares a number is the number with
// the top bit set, so a rename of the label, a move to another namespace
// and a new place of its branch keep the word.  A number is below 2^63, and
// a label declares one number at most (rules 8 and 9 of the section on
// branches and labels of fixy/session/Fold.h).
//
// The first protocol version that has a label, and the first version that no
// longer has it, annotations beside its stable_number:
//
//   struct [[=stable_number{7}]] [[=label_since{3}]] [[=label_until{5}]] Shrink {};
//
// A label with no label_since is in the oldest version, and a label with no
// label_until is in each later version.  A Versioned protocol reads them
// (the section on versions of fixy/session/Fold.h).  A label declares each
// one time at most, and label_until is after label_since.
struct label_since {
    std::uint32_t value = 0;
};
struct label_until {
    std::uint32_t value = 0;
};

// The versions that a Versioned protocol speaks: each version from `oldest`
// to `current`.  A peer of a version older than `oldest` gets a refusal.
struct Versions {
    std::uint32_t oldest = 0;
    std::uint32_t current = 0;
};

}  // namespace fixy::session
