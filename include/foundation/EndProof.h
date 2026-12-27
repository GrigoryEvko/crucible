#pragma once

// The proof that a linear value ended at its own consumer.
//
//   EndProof<Right>    the end of one value of the class Right
//
//   EndProof<Arrival> arrive(Ctx const& ctx) && noexcept;    // the consumer
//
// Reason
//   A right that a thread holds, such as the right to arrive at a latch, can end
//   with no use: a path returns early, or an arm forgets it.  The other side then
//   waits for ever, and no type of the right sees it.  So the consumer of the
//   right gives a proof, and a door that lends the right to a body asks for that
//   proof as the result of the body.  A path of the body with no consume has no
//   proof to give back, so the body does not compile.
//
// Source
//   Only the class Right makes an EndProof<Right>, in its consumer.  A proof does
//   not copy, and no bytes become one (foundation/ByteSeal.h).  So one consume
//   gives one proof.  The proof of a different class is a different type, such as
//   the right of an object with a different brand.
//
// Two rights of one class
//   Two rights of one class have one type of proof, so no type tells which of the
//   two ended.  The count does: a door that gives n rights of a class to n bodies
//   gets n proofs, and one consume gives one proof.  So each of the n rights
//   ended, also when two bodies swap their rights, as long as no body reaches one
//   more right of the class.
//
// Cost
//   A proof is empty, and its move and its end run no code.  So it goes through a
//   call in no register and takes no byte.
//
// Use
//   A caller of a consumer outside such a door has no use for the proof, so the
//   class is not [[nodiscard]].

#include <foundation/ByteSeal.h>

namespace foundation {

// The proof that one value of the class Right ended at its own consumer (the
// source).
template <class Right>
class EndProof final {
    constexpr EndProof() noexcept = default;
    friend Right;

    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

public:
    EndProof(EndProof const&) = delete("one end of a right gives one proof");
    EndProof& operator=(EndProof const&) = delete("one end of a right gives one proof");
    constexpr EndProof(EndProof&&) noexcept = default;
    EndProof&
    operator=(EndProof&&) = delete("a proof goes from the consumer of the right to the door that asks for it");
    ~EndProof() = default;
};

}  // namespace foundation
