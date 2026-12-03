// A side of a channel holds a ChannelBinding, whose move runs code, so fill()
// builds the side in the slot of the Option with a placement new.  The Option
// keeps the borrow of the channel, and the read after the end of the scope of
// the channel reads dead storage.  The kind stale-borrow of the rule
// view-escape refuses that read.  The open door and the read stay out of line,
// so an optimized build sees no dangling pointer of its own.

#include <fixy/Core.h>
#include <foundation/ChannelBinding.h>

namespace {

struct Chan {
    int value = 4;
    struct Side {
        ::foundation::ChannelBinding<Chan> binding;
        [[nodiscard]] int read() const noexcept { return binding->value; }
    };
    [[nodiscard, gnu::noipa]] Side open() noexcept {
        return Side{::foundation::ChannelBinding<Chan>{*this, ::foundation::BindingKey<Chan>{}}};
    }
};

[[gnu::noipa]] int read_kept(::fixy::Option<Chan::Side> const& kept) noexcept {
    return kept.match([](Chan::Side const& side) noexcept { return side.read(); }, [] noexcept { return 0; });
}

}  // namespace

int main() {
    ::fixy::Option<Chan::Side> kept{};
    {
        Chan chan{};
        kept.fill(chan.open());
    }
    return read_kept(kept);
}
