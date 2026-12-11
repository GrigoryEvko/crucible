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

// The declared wire number of a label, an annotation of the type that names
// the label:
//
//   struct [[=::fixy::session::label_number{7}]] Shrink {};
//
// The label word of a key whose label declares a number is the number with
// the top bit set, so a rename of the label, a move to another namespace
// and a new place of its branch keep the word.  A number is below 2^63, and
// a label declares one number at most (rules 8 and 9 of the section on
// branches and labels of fixy/session/Fold.h).
struct label_number {
    std::uint64_t value = 0;
};

}  // namespace fixy::session
