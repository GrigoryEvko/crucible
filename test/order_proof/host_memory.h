#pragma once

// The memory of this process by its addresses.
//
// A library of kernels gets its output as an address, and a model of the
// machine reads and writes the memory of a kernel at the addresses that the
// kernel computes.  These functions are the one place where an address becomes
// a run of elements, and where a run gives its address.  The caller knows that
// the elements at the address live, and that no other code uses them during a
// write.

#include <fixy/Core.h>
#include <fixy/OwnedRegion.h>
#include <foundation/Linear.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Row.h>
#include <foundation/permissions/Permission.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::test::order {

// The tag of a run that a caller writes at an address.
struct HostMemoryTag {
    using permission_row = ::foundation::effects::Row<>;
};

// Ends the ownership of a run after its write.  The memory stays with the
// caller that gave its address.
template <class Region>
[[nodiscard]] ::fixy::Unit end_host_run(Region region) noexcept {
    ::foundation::linear::drop(std::move(region).release());
    return ::fixy::Unit{};
}

// The body of the frame of a write: it gives the run of the frame to the body
// of the caller.
template <class Body>
struct HostRunBody {
    Body const& body;

    template <class Run>
    void operator()(Run run) const noexcept {
        body(std::move(run));
    }
};

// The count elements at an address, for a read.
template <class T>
[[nodiscard]] ::fixy::View<T const> view_at(std::uint64_t address, std::size_t count) noexcept {
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[host-memory-read]: a library and a model name the memory of this process by an address")
    return ::fixy::mint_foreign_view(__builtin_bit_cast(T const*, address), ::fixy::ElementCount{count});
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
}

// Calls frame_body with the ViewMut of the count elements at an address.
template <class T, class FrameBody>
[[nodiscard]] ::fixy::Unit write_host_run(std::uint64_t address, std::size_t count,
                                          FrameBody const& frame_body) noexcept {
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[host-memory-write]: a library and a model name the memory of this process by an address")
    return end_host_run(::fixy::with_mut(
        ::fixy::mint_foreign_owned_region(__builtin_bit_cast(T*, address), ::fixy::ElementCount{count},
                                          ::foundation::permissions::mint_permission_root<HostMemoryTag>()),
        frame_body));
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
}

// Calls body with the ViewMut of the count elements at an address.
template <class T, class Body>
void write_at(std::uint64_t address, std::size_t count, Body const& body) noexcept {
    static_cast<void>(write_host_run<T>(address, count, HostRunBody<Body>{body}));
}

// The address of the first element of a view.
template <class View>
[[nodiscard]] std::uint64_t address_of_first(View const& view) noexcept {
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[host-memory-address]: a library and a model take the address of a run as a number")
    return __builtin_bit_cast(std::uint64_t, ::foundation::core::foreign_first(view));
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
}

// The bytes of the largest access of one instruction, as words.
inline constexpr std::size_t kAccessBytes = 64;
using AccessWords = ::fixy::FixedArray<std::uint64_t, kAccessBytes / 8>;

// The count bytes at an address, and zero after them.  The address needs no
// alignment.  A count past kAccessBytes ends the process.
[[nodiscard]] inline AccessWords load_bytes(std::uint64_t address, std::size_t count) noexcept {
    ::fixy::FixedArray<std::byte, kAccessBytes> bytes{};
    bytes.copy_window(0, view_at<std::byte>(address, count)).expect("an access has at most 64 bytes");
    return ::fixy::bit_cast<AccessWords>(bytes);
}

// Writes the first count bytes of the words to an address.
inline void store_bytes(std::uint64_t address, std::size_t count, AccessWords const& words) noexcept {
    auto const bytes = ::fixy::bit_cast<::fixy::FixedArray<std::byte, kAccessBytes>>(words);
    ::fixy::View<std::byte const> const image = bytes.view().window(0, count).expect("an access has at most 64 bytes");
    write_at<std::byte>(address, count, [image](auto run) noexcept {
        ::fixy::copy(std::move(run), image).expect("the run and the image have one count");
    });
}

// Writes the low bytes of a word to an address, at most 8.
inline void store_word(std::uint64_t address, std::size_t count, std::uint64_t word) noexcept {
    AccessWords words{};
    words.set(::fixy::index<0>(), word);
    store_bytes(address, count, words);
}

// The word of 32 bits at an address.
[[nodiscard]] inline std::uint32_t load_word(std::uint64_t address) noexcept {
    AccessWords const words = load_bytes(address, sizeof(std::uint32_t));
    return ::fixy::wrapping_narrow<std::uint32_t>(words.at(::fixy::index<0>()));
}

}  // namespace crucible::test::order
