#pragma once

// The proof that a release of the kernel admits one flag of the kernel floor
// (foundation/os/KernelFloor.h).
//
//   FlagAdmitted<Flag>                 the proof.  No constructor of it is
//                                      public, so only the mint makes one
//   mint_flag_admitted<Flag>(release)  the proof when judge_flag admits the
//                                      row of the flag on the release, or
//                                      none for a row that the release
//                                      refuses or that falls back
//
// A door that needs a flag takes the proof, so a call with no proof does not
// compile, and the door judges no row at run time.  An owner that needs some
// flags holds the proofs that it was minted with, so an owner that the kernel
// cannot serve is no value.  The kernel does not change under a running
// process, so a proof holds for the life of the process, and a child after a
// fork keeps the proofs of its parent.  A proof copies: each copy states the
// same fact.
//
// The mint takes the release, so a test judges a release that lacks a row.
// A caller of the process passes running_kernel().  A bool makes no proof:
// the one constructor is private, and the seal refuses a byte image.
//
// This header is in the layer F0_doors of utils/rule-table.txt.  It includes
// no system header.

#include <foundation/ByteSeal.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Text.h>
#include <foundation/os/KernelFloor.h>

namespace foundation::os {

// A flag of the floor table: an enumerator of KernelFlag, so judge_flag has
// a row for it.
template <KernelFlag Flag>
concept FloorFlag = core::enumerator_name_text(Flag).is_some();

template <KernelFlag Flag>
class FlagAdmitted;

// The proof that the release admits the flag, or none.  Complexity: one
// judge of the row.
template <KernelFlag Flag>
    requires FloorFlag<Flag>
[[nodiscard]] constexpr core::Option<FlagAdmitted<Flag>> mint_flag_admitted(KernelVersion release) noexcept;

// The proof that the running kernel admits the flag Flag.
template <KernelFlag Flag>
class [[nodiscard]] FlagAdmitted final {
public:
    // The flag of the proof.
    static constexpr KernelFlag flag = Flag;

    constexpr FlagAdmitted(FlagAdmitted const&) noexcept = default;
    constexpr FlagAdmitted& operator=(FlagAdmitted const&) noexcept = default;
    ~FlagAdmitted() = default;

private:
    constexpr FlagAdmitted() noexcept = default;

    // The sole friend, and the whole gate: it makes a proof only after the
    // judge of the row admitted the flag.
    template <KernelFlag Other>
        requires FloorFlag<Other>
    friend constexpr auto mint_flag_admitted(KernelVersion release) noexcept -> core::Option<FlagAdmitted<Other>>;

    // The seal refuses each byte route, such as std::bit_cast, so no bytes
    // become a proof.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

template <KernelFlag Flag>
    requires FloorFlag<Flag>
constexpr core::Option<FlagAdmitted<Flag>> mint_flag_admitted(KernelVersion release) noexcept {
    if (judge_flag(Flag, release) != FlagVerdict::admitted) return core::none;
    return core::Option<FlagAdmitted<Flag>>::some(FlagAdmitted<Flag>{});
}

}  // namespace foundation::os
