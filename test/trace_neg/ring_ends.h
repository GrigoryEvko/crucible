#pragma once

// The ends of a new trace ring and of a new metadata log for a fixture.  Each
// helper builds a keyed split (fixy/concurrent/SpscEnds.h) and calls the body
// with one end, so a fixture calls a door of a side with the end of that
// side, and the gate of the door gives the diagnostic of the fixture.  The
// parts of the split are read by name, with no structured binding.

#include <crucible/MetaLog.h>
#include <crucible/TraceRing.h>
#include <crucible/ValidatedOp.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/ParkWord.h>
#include <fixy/concurrent/SpscEnds.h>
#include <foundation/effects/Effect.h>

namespace crucible::test {

// The entry of a fixture of an append door: the sealed entry of a schema hash
// of one, which the trust ladder admits.  A fixture appends it through the
// door of its gate, so the gate gives the one diagnostic of the fixture.
inline TraceRing::SealedEntry const fixture_sealed_entry{::fixy::build_sealed, []() noexcept {
                                                             TraceRing::Entry entry{};
                                                             entry.schema_hash = SchemaHash{1};
                                                             return entry;
                                                         }};

[[nodiscard]] inline TraceRing::ValidatedEntry fixture_entry() noexcept {
    return validate_entry(mint_ffi_entry(fixture_sealed_entry)).expect("the trust ladder admits the fixture entry");
}

// The seed of the parked word of a fixture ring, from the background load
// context of the test witness.
[[nodiscard]] inline ::fixy::concurrent::ParkSeed make_ring_seed() noexcept {
    return TraceRing::make_park_seed(::fixy::BgLoadCtx{::foundation::effects::testing::bg()});
}

template <class Body>
void with_ring_producer(Body&& body) noexcept {
    auto minted = ::fixy::concurrent::mint_spsc_split<TraceRing>(
        ::foundation::effects::testing::test().alloc, ::foundation::effects::testing::test().alloc, make_ring_seed());
    ::fixy::concurrent::with_producer(minted.split, minted.producer_token, static_cast<Body&&>(body));
}

template <class Body>
void with_ring_consumer(Body&& body) noexcept {
    auto minted = ::fixy::concurrent::mint_spsc_split<TraceRing>(
        ::foundation::effects::testing::test().alloc, ::foundation::effects::testing::test().alloc, make_ring_seed());
    ::fixy::concurrent::with_consumer(minted.split, minted.consumer_token, static_cast<Body&&>(body));
}

template <class Body>
void with_log_producer(Body&& body) noexcept {
    auto minted = ::fixy::concurrent::mint_spsc_split<MetaLog>(::foundation::effects::testing::test().alloc,
                                                               ::foundation::effects::testing::test().alloc);
    ::fixy::concurrent::with_producer(minted.split, minted.producer_token, static_cast<Body&&>(body));
}

}  // namespace crucible::test
