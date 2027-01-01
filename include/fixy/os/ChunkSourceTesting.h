#pragma once

// The test doors of a chunk source (foundation/alloc/Window.h).
//
//   refuse_decommits(ctx, source)
//                    makes each later decommit of the window of the source
//                    give the refusal einval with no call, for a context that
//                    owns Test
//   admit_decommits(ctx, source)
//                    lets the decommits of the window reach the kernel again
//   bytes_of_chunk(ctx, source, chunk)
//                    the View of the committed bytes of an owned chunk, or no
//                    value when its extent holds no range yet
//   mark_purge_running(ctx, source)
//                    stores the word of a step of a purge of this process,
//                    as a step that a fork stops leaves it in the child
//   mark_extent_claimed(ctx, source, chunk)
//                    stores the claim mark of this process into the word of
//                    the extent of the chunk, as a winner that commits
//   free_extent_claim(ctx, source, chunk)
//                    gives that claim back as free, and wakes each waiter
//   pass_told_turn(ctx, source)
//                    counts 2^30 flips that the heaps hear of.  The word of the
//                    look is the same after them, so a test meets a rest that
//                    lasts for a whole turn of it (foundation/alloc/Purge.h)
//
// The purge of a chunk source keeps a chunk dirty when the kernel refuses
// the decommit of its run, and it leaves the pages of a purged chunk reading
// zero.  A test runs the refusal through the test door of
// fixy/os/DecommitRefusal.h on the reservation of the window, and it reads
// the bytes of a chunk through a View, with no raw address.  No door of the
// source gives the window out.  The one definition of ChunkSourceTestingDoor
// below lends the reservation and the bytes only to the doors of this
// header, which take a context that owns Test.  A chunk that the caller owns
// holds no block of another heap, and a dirty chunk is poisoned for
// AddressSanitizer, so the View is of an owned chunk only.  The mark of a
// running purge lets a test fork a child in the state that a fork in the
// middle of a step leaves, with no race (the fork rule of the dirty chunks).
//
// This header is in the layer X3_os of utils/rule-table.txt.  It issues no
// system call.

#include <fixy/os/DecommitRefusal.h>

#include <foundation/NoObject.h>
#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/Window.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Array.h>
#include <foundation/os/PageSource.h>

#include <cstdint>

namespace fixy::pages {

template <class Ctx>
    requires CtxRefusesDecommits<Ctx>
void refuse_decommits(Ctx const& ctx, ::foundation::alloc::ChunkSource& source) noexcept;

template <class Ctx>
    requires CtxRefusesDecommits<Ctx>
void admit_decommits(Ctx const& ctx, ::foundation::alloc::ChunkSource& source) noexcept;

template <class Ctx>
    requires CtxRefusesDecommits<Ctx>
[[nodiscard]] ::foundation::core::Option<::foundation::core::View<std::uint8_t>>
bytes_of_chunk(Ctx const& ctx, ::foundation::alloc::ChunkSource& source,
               ::foundation::alloc::OwnedChunk chunk) noexcept;

template <class Ctx>
    requires CtxRefusesDecommits<Ctx>
void mark_purge_running(Ctx const& ctx, ::foundation::alloc::ChunkSource& source) noexcept;

template <class Ctx>
    requires CtxRefusesDecommits<Ctx>
void mark_extent_claimed(Ctx const& ctx, ::foundation::alloc::ChunkSource& source,
                         ::foundation::alloc::ChunkIndex chunk) noexcept;

template <class Ctx>
    requires CtxRefusesDecommits<Ctx>
void free_extent_claim(Ctx const& ctx, ::foundation::alloc::ChunkSource& source,
                       ::foundation::alloc::ChunkIndex chunk) noexcept;

template <class Ctx>
    requires CtxRefusesDecommits<Ctx>
void pass_told_turn(Ctx const& ctx, ::foundation::alloc::ChunkSource& source) noexcept;

}  // namespace fixy::pages

// The one definition of the test door of a chunk source.  The home row of
// utils/rule-table.txt names this header as its one home.  Its members are
// private, and its seven friends are the doors of a test below.  No object of
// the class exists.
class foundation::alloc::ChunkSourceTestingDoor final : ::foundation::NoObject<ChunkSourceTestingDoor> {
    template <class Ctx>
        requires ::fixy::pages::CtxRefusesDecommits<Ctx>
    friend void fixy::pages::refuse_decommits(Ctx const& ctx, ::foundation::alloc::ChunkSource& source) noexcept;
    template <class Ctx>
        requires ::fixy::pages::CtxRefusesDecommits<Ctx>
    friend void fixy::pages::admit_decommits(Ctx const& ctx, ::foundation::alloc::ChunkSource& source) noexcept;
    template <class Ctx>
        requires ::fixy::pages::CtxRefusesDecommits<Ctx>
    friend ::foundation::core::Option<::foundation::core::View<std::uint8_t>>
    fixy::pages::bytes_of_chunk(Ctx const& ctx, ::foundation::alloc::ChunkSource& source,
                                ::foundation::alloc::OwnedChunk chunk) noexcept;
    template <class Ctx>
        requires ::fixy::pages::CtxRefusesDecommits<Ctx>
    friend void fixy::pages::mark_purge_running(Ctx const& ctx, ::foundation::alloc::ChunkSource& source) noexcept;
    template <class Ctx>
        requires ::fixy::pages::CtxRefusesDecommits<Ctx>
    friend void fixy::pages::mark_extent_claimed(Ctx const& ctx, ::foundation::alloc::ChunkSource& source,
                                                 ::foundation::alloc::ChunkIndex chunk) noexcept;
    template <class Ctx>
        requires ::fixy::pages::CtxRefusesDecommits<Ctx>
    friend void fixy::pages::free_extent_claim(Ctx const& ctx, ::foundation::alloc::ChunkSource& source,
                                               ::foundation::alloc::ChunkIndex chunk) noexcept;
    template <class Ctx>
        requires ::fixy::pages::CtxRefusesDecommits<Ctx>
    friend void fixy::pages::pass_told_turn(Ctx const& ctx, ::foundation::alloc::ChunkSource& source) noexcept;

    [[nodiscard]] static ::foundation::os::Reservation& window_of_(ChunkSource& source) noexcept {
        return source.window_reservation_();
    }
    [[nodiscard]] static ::foundation::core::Option<::foundation::core::View<std::uint8_t>>
    bytes_of_(ChunkSource& source, OwnedChunk chunk) noexcept {
        return source.bytes_of_chunk_(chunk);
    }
    static void mark_purge_running_(ChunkSource& source) noexcept { source.mark_purge_running_(); }
    static void mark_extent_claimed_(ChunkSource& source, ChunkIndex chunk) noexcept {
        source.mark_extent_claimed_(chunk);
    }
    static void free_extent_claim_(ChunkSource& source, ChunkIndex chunk) noexcept { source.free_extent_claim_(chunk); }
    static void pass_told_turn_(ChunkSource& source) noexcept { source.pass_told_turn_(); }
};

namespace fixy::pages {

template <class Ctx>
    requires CtxRefusesDecommits<Ctx>
void refuse_decommits(Ctx const& ctx, ::foundation::alloc::ChunkSource& source) noexcept {
    refuse_decommits(ctx, ::foundation::alloc::ChunkSourceTestingDoor::window_of_(source));
}

template <class Ctx>
    requires CtxRefusesDecommits<Ctx>
void admit_decommits(Ctx const& ctx, ::foundation::alloc::ChunkSource& source) noexcept {
    admit_decommits(ctx, ::foundation::alloc::ChunkSourceTestingDoor::window_of_(source));
}

template <class Ctx>
    requires CtxRefusesDecommits<Ctx>
[[nodiscard]] ::foundation::core::Option<::foundation::core::View<std::uint8_t>>
bytes_of_chunk(Ctx const& /*ctx*/, ::foundation::alloc::ChunkSource& source,
               ::foundation::alloc::OwnedChunk chunk) noexcept {
    return ::foundation::alloc::ChunkSourceTestingDoor::bytes_of_(source, chunk);
}

template <class Ctx>
    requires CtxRefusesDecommits<Ctx>
void mark_purge_running(Ctx const& /*ctx*/, ::foundation::alloc::ChunkSource& source) noexcept {
    ::foundation::alloc::ChunkSourceTestingDoor::mark_purge_running_(source);
}

template <class Ctx>
    requires CtxRefusesDecommits<Ctx>
void mark_extent_claimed(Ctx const& /*ctx*/, ::foundation::alloc::ChunkSource& source,
                         ::foundation::alloc::ChunkIndex chunk) noexcept {
    ::foundation::alloc::ChunkSourceTestingDoor::mark_extent_claimed_(source, chunk);
}

template <class Ctx>
    requires CtxRefusesDecommits<Ctx>
void free_extent_claim(Ctx const& /*ctx*/, ::foundation::alloc::ChunkSource& source,
                       ::foundation::alloc::ChunkIndex chunk) noexcept {
    ::foundation::alloc::ChunkSourceTestingDoor::free_extent_claim_(source, chunk);
}

template <class Ctx>
    requires CtxRefusesDecommits<Ctx>
void pass_told_turn(Ctx const& /*ctx*/, ::foundation::alloc::ChunkSource& source) noexcept {
    ::foundation::alloc::ChunkSourceTestingDoor::pass_told_turn_(source);
}

}  // namespace fixy::pages
