// Negative-compile test.  This file must fail to compile.
//
// A body of a batch receive can copy each cell that it reads.  The cell of a
// channel of Box words names an object that one pop takes, so a copy of the
// cell would be a second holder of the object.  A ring lends no value that
// holds an address (RingLendValue of foundation/core/RingCells.h), and such a
// channel gives each word through a pop.
//
// Expected diagnostic: the cell of the word of a Box is no value that a ring
// lends.

#include <fixy/concurrent/PermissionedChannel.h>

#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>

#include <cstdint>

namespace {

namespace cc = ::fixy::concurrent;

struct WireTag final {};
struct WireBrand final {};
struct FrameBrand final {};
struct WordAuthority final {};

using Word = ::foundation::core::BoxCell<std::uint64_t, WordAuthority>;
using Wire = cc::PermissionedChannel<cc::ChannelForm::wire, Word, 8, WireTag, WireBrand>;

[[maybe_unused]] bool lend_words(Wire::consumer_handle<FrameBrand>& consumer) noexcept {
    return consumer.try_receive_batch([](::foundation::core::View<Word const> /*words*/) noexcept {}).is_ok();
}

}  // namespace

int main() { return 0; }
