// Negative compile test.  This file must fail to compile.
//
// The right of a thread borrows a channel.  The shared body of run_beside_rights captures nothing and
// uses the channel through its right.  The continuation owns the Box of the channel and ends it at the
// same time.  The gate reads the class of the right beside the two bodies.
//
// Expected diagnostic: the reason of run_beside_rights for a channel of another body.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/ByteSeal.h>
#include <foundation/EndProof.h>
#include <foundation/Linear.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace eff = ::foundation::effects;
namespace cc = ::fixy::concurrent;
namespace perm = ::foundation::permissions;

namespace {

struct WireTag {};

// A right to read one channel.
template <class Wire>
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]] ReadingSeat final {
    Wire& wire_;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

public:
    explicit ReadingSeat(Wire& wire) noexcept : wire_{wire} {}
    ReadingSeat(ReadingSeat const&) = delete("a seat is one right");
    ReadingSeat& operator=(ReadingSeat const&) = delete("a seat is one right");
    ReadingSeat(ReadingSeat&&) noexcept = default;
    ReadingSeat& operator=(ReadingSeat&&) = delete("a seat keeps its channel for its life");
    ~ReadingSeat() = default;

    ::foundation::EndProof<ReadingSeat> read() && noexcept {
        static_cast<void>(wire_.capacity());
        return {};
    }
};

template <class Wire>
void run_all(::fixy::BgLoadCtx const& ctx, Wire& wire, ::fixy::Box<Wire>&& channel) noexcept {
    ::fixy::FixedList<ReadingSeat<Wire>, 1> seats{};
    static_cast<void>(seats.append(ReadingSeat<Wire>{wire}).expect("the list has one place"));
    ::fixy::thread::run_beside_rights(
        ctx, ::fixy::thread::ThreadOptions{}, std::move(seats),
        [](::fixy::thread::BesideIndex /*index*/, ReadingSeat<Wire> seat, auto const& /*own*/) noexcept {
            return std::move(seat).read();
        },
        [owner = std::move(channel)]() mutable noexcept { ::fixy::Box<Wire> const last = std::move(owner); })
        .match([](auto) noexcept {},
               [](auto /*refusal*/) noexcept { ::fixy::fatal("the thread door starts the threads"); });
}

}  // namespace

int main() {
    ::fixy::BgLoadCtx const ctx{eff::testing::bg()};
    auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::wire, WireTag>>();
    using Wire = cc::channel_t<int, 2, decltype(root)>;
    ::foundation::linear::drop(std::move(root));
    ::fixy::Box<Wire> channel = ::fixy::mint_box<Wire>(eff::testing::test().alloc);
    run_all(ctx, *channel, std::move(channel));
    return 0;
}
