#pragma once

// Foreign descriptor
//   A ForeignDescriptor holds the int of a descriptor that a C library opened,
//   such as the descriptor of the map of a BPF object.  It owns nothing.  The
//   C library keeps the descriptor open for the time of each use, and no type
//   of the base reads that promise.  A negative int names no descriptor, so
//   each door that takes one gives ebadf for it.
//
//   Two doors take it: map_foreign_region of fixy/os/OwnedMmap.h maps it, and
//   adopt_immutable_memory of fixy/os/Fs.h gives a handle of a second number
//   of its file after the check of the seals.  The class is in this header so
//   that the two doors share one definition with no include of the other.

namespace fixy::mmap {

class ForeignDescriptor final {
    int number_ = -1;

public:
    explicit constexpr ForeignDescriptor(int abi_descriptor) noexcept : number_{abi_descriptor} {}

    // False for a negative int.
    [[nodiscard]] constexpr bool is_open() const noexcept { return number_ >= 0; }

    // The int of the C library, for the door and for a call of a C ABI (the
    // ABI descriptor of fixy/os/Handle.h).
    [[nodiscard]] constexpr int abi_descriptor() const noexcept { return number_; }
};

}  // namespace fixy::mmap
