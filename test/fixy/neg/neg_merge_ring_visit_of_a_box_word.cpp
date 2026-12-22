// Negative-compile test.  This file must fail to compile.
//
// The body of a visit in place can copy each cell that it reads.  A merge ring
// of Box words holds words that one pop takes, so a copy of a cell would be a
// second holder of its object.  The ring exists for such a value, and its pops
// give each word.  A visit of it with a body of a caller stops the build with a
// reason (try_visit of fixy/concurrent/MergeRing.h).
//
// Expected diagnostic: the static assertion of the visit.

#include <fixy/concurrent/MergeRing.h>

#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace cc = ::fixy::concurrent;

struct Owner final {};
struct WordAuthority final {};

using Word = ::foundation::core::BoxCell<std::uint64_t, WordAuthority>;
using Ring = cc::MergeRing<Word, cc::LaneCells{8}, cc::LaneCount{2}, Owner>;

[[maybe_unused]] std::size_t lend_words(Ring& ring, Ring::ConsumerProof const& proof,
                                        ::foundation::effects::cap::Nondet nondet) noexcept {
    return ring.try_visit(proof, nondet, [](::foundation::core::View<Word const> /*words*/) noexcept {});
}

}  // namespace

int main() { return 0; }
