#pragma once

// The purger of the host source in the process of a test.
//
//   TestPurger::flip()              the steps of the purge of the host up to its next
//                                   flip of the epoch, and the word of the look after it
//   TestPurger::flip_the_source_alone()
//                                   the same steps, and no heap hears of the flip
//   TestPurger::purge_each_chunk()  gives each chunk that went to the source before the
//                                   call back to the kernel
//   TestPurger::serve_boxes()       one call for the boxes of the heaps, which opens
//                                   their chain
//   TestPurger::serve_each_box()    the calls for each box that waits
//   TestPurger::close_boxes()       the end of the service of the boxes
//
// A test turns the epoch with it and reads no clock.  The test starts no purger of the
// process, and one thread at a time calls it, so the class makes the proof of the one
// purger at each flip.

#include <foundation/alloc/Purge.h>
#include <foundation/alloc/Window.h>
#include <foundation/effects/Effect.h>
#include <foundation/heap/RootTesting.h>

class TestPurger final {
public:
    static void flip() noexcept {
        flip_the_source_alone();
        ::foundation::heap::RootTesting::tell_flip(::foundation::effects::testing::test());
    }

    static void flip_the_source_alone() noexcept {
        ::foundation::heap::RootTesting::with_host_source(
            ::foundation::effects::testing::test(), [](::foundation::alloc::ChunkSource& source) noexcept {
                ::foundation::alloc::ChunkPurgeWriter<TestPurger> const writer{};
                while (source.purge_step(writer).progress == ::foundation::alloc::PurgeProgress::carried) {}
            });
    }

    // A chunk of the current generation goes back at the second flip.
    static void purge_each_chunk() noexcept {
        flip();
        flip();
    }

    // One look at the boxes of the heaps, with at most one call (foundation/alloc/RunBox.h).  The
    // first one opens their chain, and the end of the service closes it.
    static ::foundation::alloc::BoxService serve_boxes() noexcept {
        return ::foundation::heap::RootTesting::serve_boxes(::foundation::effects::testing::test());
    }
    // One whole look: the calls up to the one with no box behind it.
    static ::foundation::alloc::BoxService serve_each_box() noexcept {
        for (;;) {
            ::foundation::alloc::BoxService const service = serve_boxes();
            if (service != ::foundation::alloc::BoxService::has_rest) return service;
        }
    }
    static void close_boxes() noexcept {
        ::foundation::heap::RootTesting::close_boxes(::foundation::effects::testing::test());
    }
};
