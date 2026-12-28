#pragma once

// The purger of the host source in the process of a test.
//
//   TestPurger::flip()              the steps of the purge of the host up to its next
//                                   flip of the epoch, and the word of the look after it
//   TestPurger::purge_each_chunk()  gives each chunk that went to the source before the
//                                   call back to the kernel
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
        ::foundation::heap::RootTesting::with_host_source(
            ::foundation::effects::testing::test(), [](::foundation::alloc::ChunkSource& source) noexcept {
                ::foundation::alloc::ChunkPurgeWriter<TestPurger> const writer{};
                while (source.purge_step(writer).progress == ::foundation::alloc::PurgeProgress::carried) {}
            });
        ::foundation::heap::RootTesting::tell_flip(::foundation::effects::testing::test());
    }

    // A chunk of the current generation goes back at the second flip.
    static void purge_each_chunk() noexcept {
        flip();
        flip();
    }
};
