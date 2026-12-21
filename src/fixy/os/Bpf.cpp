// The bpf door of fixy (fixy/os/Bpf.h): the makes, the reads and the writes
// of the BPF objects of the kernel.  It issues the raw primitive of
// foundation/os/Syscall.h, so this file includes no system header.  The test
// of the door compares the records of the attributes and the words of the
// header with <linux/bpf.h>.  A call that a signal interrupts runs again.

#include <fixy/os/Bpf.h>

#include <foundation/core/Choice.h>
#include <foundation/core/Region.h>
#include <foundation/os/Errno.h>
#include <foundation/os/Syscall.h>

#include <cstddef>
#include <cstdint>

namespace fixy::bpf::detail {

namespace {

namespace core = ::foundation::core;
namespace os = ::foundation::os;

// The address of the first element of a run, as a word of the kernel.  An
// empty run gives zero.
// The address of a byte as a word of the kernel.
[[nodiscard]] std::uint64_t word_of(void const* address) noexcept {
    return std::uint64_t{__builtin_bit_cast(std::uintptr_t, address)};
}

template <class T>
[[nodiscard]] std::uint64_t address_word(core::View<T> run) noexcept {
    if (run.size() == 0) return 0;
    return word_of(first_of_(core::detail::BaseLayerRead{}, run));
}

}  // namespace

core::Result<int, os::Errno> make_object_(CallKey key, std::uint32_t command,
                                          core::View<std::byte const> attributes) noexcept {
    auto const call = ::fixy::granted_call(key);
    std::byte const* const record = first_of_(core::detail::BaseLayerRead{}, attributes);
    std::size_t const size = attributes.size();
    return os::result_of_restarted([call, command, record, size] {
               return os::raw_syscall(call, command, static_cast<void const*>(record), size);
           })
        .and_then([](std::uint64_t descriptor) noexcept -> core::Result<int, os::Errno> {
            return core::narrow<int>(descriptor)
                .match([](int number) noexcept -> core::Result<int, os::Errno> { return number; },
                       []() noexcept -> core::Result<int, os::Errno> { return core::err(os::Errno::ebadf); });
        });
}

core::Result<core::Unit, os::Errno> issue_command_(CallKey key, std::uint32_t command,
                                                   core::View<std::byte const> attributes) noexcept {
    auto const call = ::fixy::granted_call(key);
    std::byte const* const record = first_of_(core::detail::BaseLayerRead{}, attributes);
    std::size_t const size = attributes.size();
    return os::result_of_restarted([call, command, record, size] {
               return os::raw_syscall(call, command, static_cast<void const*>(record), size);
           })
        .map([](std::uint64_t) noexcept { return core::Unit{}; });
}

std::uint64_t address_of_bytes_(core::View<std::byte const> bytes) noexcept { return address_word(bytes); }

std::uint64_t address_of_room_(core::View<char> room) noexcept { return address_word(room); }

std::uint64_t address_of_text_(core::CText text) noexcept { return word_of(core::detail::c_text_first_(text)); }

core::FixedArray<char, kNameBytes> name_bytes_(ObjectName name) noexcept {
    core::FixedArray<char, kNameBytes> bytes{};
    std::size_t place = 0;
    for (char const letter : name) {
        core::Index<kNameBytes>::check(place).match(
            [&bytes, letter](core::Index<kNameBytes> index) noexcept { bytes.set(index, letter); }, [] noexcept {});
        ++place;
    }
    return bytes;
}

std::size_t log_length_(core::View<char> room) noexcept {
    std::size_t length = 0;
    for (char const letter : room) {
        if (letter == '\0') break;
        ++length;
    }
    return length;
}

}  // namespace fixy::bpf::detail
