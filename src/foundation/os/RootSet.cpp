// The door of the root set (foundation/os/RootSet.h).  The end of a set
// closes its numbers through the raw primitive of foundation/os/Syscall.h,
// so this file includes no system header.

#include <foundation/os/RootSet.h>

#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/core/Algorithms.h>
#include <foundation/core/Fatal.h>
#include <foundation/os/Syscall.h>

#include <cstddef>
#include <utility>

namespace foundation::os::detail {

// The source of the keys of the calls of this file (SyscallKey of
// foundation/os/Syscall.h).  The end of a set runs below each context, so no
// mint takes its keys from one.  The class is defined only in this file, so
// only this file makes its keys.  No object of the class exists.
class RootSetDoorKey final : ::foundation::NoObject<RootSetDoorKey> {
public:
    template <Syscall Call>
    [[nodiscard]] static constexpr SyscallKey<Call> make_() noexcept {
        return SyscallKey<Call>{};
    }
};

}  // namespace foundation::os::detail

namespace foundation::os {

namespace {

// The fatal exit of the end of a set while a borrow of it lives.
[[noreturn]] CRUCIBLE_COLD void report_lent_end_() noexcept {
    core::fatal("a root set ends while a borrow of it lives: end each borrow, and join each thread that holds one, "
                "before the end of the set");
}

// Each slot of the entries in use, in order.
template <class Body>
void for_each_slot(RootEntries const& entries, Body&& body) noexcept {
    for (std::size_t position = 0; position < entries.size(); ++position) {
        for (RootSlot const slot : RootSlot::check(position)) {
            body(slot);
        }
    }
}

// The offset of the part beneath root in path, or no value when root does not
// hold path on a part boundary.  Both texts are canonical, so the root "/"
// holds each path, and each other root holds a path that is the root itself
// or the root and a slash.  Complexity: linear in the size of root.
[[nodiscard]] core::Option<std::size_t> part_offset_under(core::TextView path, core::TextView root) noexcept {
    using Offset = core::Option<std::size_t>;
    if (root == core::TextView{"/"}) return Offset::some(std::size_t{1});
    if (!core::starts_with(path, root)) return core::none;
    if (path.size() == root.size()) return Offset::some(path.size());
    if (!core::starts_with(path.suffix_after(root.size()), core::TextView{"/"})) return core::none;
    return Offset::some(root.size() + 1);
}

}  // namespace

RootSet::RootSet(RootPlanId plan, RootEntries&& entries) noexcept : plan_{plan}, entries_{std::move(entries)} {
    CRUCIBLE_FATAL_INVARIANT(entries_.size() >= kHostRoots);
}

RootSet::~RootSet() noexcept {
    lends_.refuse_while_lent<report_lent_end_>();
    for_each_slot(entries_, [this](RootSlot slot) noexcept {
        entries_.at(slot).opened.match(
            [](OpenNumber number) noexcept {
                static_cast<void>(raw_syscall(detail::RootSetDoorKey::make_<Syscall::close>(), number.raw()));
            },
            [](Errno) noexcept {});
    });
}

core::Result<OpenNumber, Errno> RootSetRef::number_of(RootSlot slot) const noexcept {
    if (!set_->entries_.holds(slot)) return core::err(Errno::ebadf);
    return set_->entries_.at(slot).opened;
}

RootRightsWord RootSetRef::rights_of(RootSlot slot) const noexcept {
    if (!set_->entries_.holds(slot)) return RootRightsWord{};
    return set_->entries_.at(slot).rights;
}

AbsoluteCText RootSetRef::path_of(RootSlot slot) const& noexcept {
    if (!set_->entries_.holds(slot)) return AbsoluteCText{};
    return set_->entries_.at(slot).path.c_text();
}

core::Result<RootMatch, RootRefusal> RootSetRef::match(core::TextView path, RootRightsWord needed) const noexcept {
    core::Option<RootMatch> best{};
    std::size_t best_size = 0;
    for_each_slot(set_->entries_, [this, path, &best, &best_size](RootSlot slot) noexcept {
        core::TextView const root = set_->entries_.at(slot).path.c_text().view();
        bool const is_longer = best.is_none() || root.size() > best_size;
        for (std::size_t const offset : part_offset_under(path, root)) {
            if (is_longer) {
                best = core::Option<RootMatch>::some(RootMatch{.slot = slot, .part_offset = offset});
                best_size = root.size();
            }
        }
    });
    CRUCIBLE_LET_ELSE(found, std::move(best), core::err(RootRefusal::outside_every_root));
    if (number_of(found.slot).is_err()) return core::err(RootRefusal::root_absent);
    if (!holds_rights(rights_of(found.slot), needed)) return core::err(RootRefusal::lacks_rights);
    return found;
}

}  // namespace foundation::os
