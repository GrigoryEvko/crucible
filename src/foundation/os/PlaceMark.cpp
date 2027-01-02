// The mark of the place of a move (PlaceMark.h): its word, and the compare of the word at an
// address that can have no map, through the raw primitive of foundation/os/Syscall.h.

#include "PlaceMark.h"

#include <foundation/NoObject.h>
#include <foundation/core/Choice.h>
#include <foundation/os/Errno.h>
#include <foundation/os/FutexWords.h>
#include <foundation/os/Syscall.h>

#include <cstdint>

namespace foundation::os {

namespace detail {

// The source of the key of the futex call of this file (SyscallKey of
// foundation/os/Syscall.h).  The moves of a map run below each context, so no mint takes the
// key from one.  The class is defined only in this file, so only this file makes the key.  No
// object of the class exists.
class PlaceMarkKey final : ::foundation::NoObject<PlaceMarkKey> {
public:
    [[nodiscard]] static constexpr SyscallKey<Syscall::futex> make_() noexcept { return SyscallKey<Syscall::futex>{}; }
};

}  // namespace detail

namespace {

[[nodiscard]] std::uint32_t word_of(Reservation const& owner, std::uintptr_t first) noexcept {
    std::uint64_t const mixed = __builtin_bit_cast(std::uintptr_t, &owner) ^ first;
    return static_cast<std::uint32_t>(mixed * 0x9E3779B97F4A7C15ULL >> 32) | 1U;
}

}  // namespace

PlaceMark::PlaceMark(Reservation const& owner, std::uintptr_t first) noexcept
    : first_{first}, word_{word_of(owner, first)} {}

void PlaceMark::write() const noexcept { *__builtin_bit_cast(std::uint32_t volatile*, first_) = word_; }

void PlaceMark::erase() const noexcept { *__builtin_bit_cast(std::uint32_t volatile*, first_) = 0; }

bool PlaceMark::is_there() const noexcept {
    KernelTimespec const past{};
    Errno answer = Errno::eintr;
    while (answer == Errno::eintr) {
        core::Result<core::Unit, Errno> const waited =
            unit_of(raw_syscall(detail::PlaceMarkKey::make_(), first_, kFutexWaitBitsetPrivate, word_,
                                static_cast<void const*>(&past), Word{}, kFutexBitsetMatchAny));
        // An answer with no error is a wake, which comes only after an equal word too.
        answer = waited.err().value_or(Errno::etimedout);
    }
    return answer == Errno::etimedout;
}

}  // namespace foundation::os
