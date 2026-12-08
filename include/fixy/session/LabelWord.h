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

}  // namespace fixy::session
