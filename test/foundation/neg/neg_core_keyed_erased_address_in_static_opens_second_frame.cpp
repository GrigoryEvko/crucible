// A body of the frame of a keyed holder of a FixedArray opens a second frame
// of the same holder.  It reaches the holder through an erased address in an
// object of static storage duration, so it captures nothing, and the gate of
// the key reads no capture.  The two frames would lend two ViewMuts of two
// brands over the same storage, against the alias proof of
// foundation/core/Frame.h, and the copy of two brands would take its memcpy
// over the overlap.  An erased address is a borrow of its object, so the rule
// view-escape refuses the static object that holds it.  The copy stays out of
// line, so an optimized build proves no overlap of its own.

#include <foundation/core/Array.h>
#include <foundation/core/CallRef.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/Region.h>

#include <utility>

namespace fc = ::foundation::core;

namespace {

template <class Holder>
struct Reach {
    Holder& holder;
};

template <class Target, class Source>
[[gnu::noipa]] void copy_parts(Target target, Source const& source) noexcept {
    fc::copy(std::move(target), source).expect("one count");
}

}  // namespace

int main() {
    auto holder = fc::mint_keyed(fc::fixed_array_owner<int, 64>);
    using ReachOf = Reach<decltype(holder)>;
    ReachOf reach{holder};
    static fc::ErasedAddress kept_reach = fc::mint_erased_address(reach);
    holder.with_mut([](auto outer) noexcept {
        ReachOf& reached = fc::detail::restore_erased_<ReachOf>(kept_reach);
        auto outer_part = fc::take_window<63>(std::move(outer), 0).expect("the window fits");
        reached.holder.with_mut([&outer_part](auto inner) noexcept {
            auto inner_part = fc::take_window<63>(std::move(inner), 1).expect("the window fits");
            copy_parts(std::move(inner_part), outer_part);
        });
    });
    return 0;
}
