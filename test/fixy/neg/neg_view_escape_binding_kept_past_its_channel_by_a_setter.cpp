// A holder keeps a side of a channel through a setter that fills an Option.  The
// side holds a ChannelBinding, whose move runs code, so fill() builds it with a
// placement new, and the holder keeps the borrow of the channel.  The read of
// the holder after the end of the scope of the channel reads dead storage, and
// the kind stale-borrow of the rule view-escape refuses it.  The open door and
// the read stay out of line, so an optimized build sees no dangling pointer of
// its own.

#include <fixy/Core.h>
#include <foundation/ChannelBinding.h>

#include <utility>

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

class Holder {
public:
    void keep(Chan::Side side) noexcept { kept_.fill(std::move(side)); }
    [[nodiscard, gnu::noipa]] int read() const noexcept {
        return kept_.match([](Chan::Side const& side) noexcept { return side.read(); }, [] noexcept { return 0; });
    }

private:
    ::fixy::Option<Chan::Side> kept_{};
};

}  // namespace

int main() {
    Holder holder{};
    {
        Chan chan{};
        holder.keep(chan.open());
    }
    return holder.read();
}
