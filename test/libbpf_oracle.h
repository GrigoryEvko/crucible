#pragma once

// The parts of libbpf that each test against it needs: the open of an embedded
// object, the names that libbpf gives, and its error numbers.
//
// The product links no libbpf.  A test that compares an own reader or the own
// loader with libbpf links it, and holds the objects of libbpf in a region of
// its own.

#include <fixy/Core.h>
#include <foundation/Quarantine.h>

#include <bpf/libbpf.h>
#include <bpf/libbpf_legacy.h>  // libbpf_get_error

#include <cstddef>
#include <cstdint>

namespace crucible::test {

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ORACLE[libbpf-open-and-names]: libbpf opens the object of the compare, and it gives its objects and its names as raw pointers of C.  The region goes when libbpf leaves the tree")

// libbpf writes its remarks to stderr with no callback.
inline void silence_libbpf() noexcept { libbpf_set_print(nullptr); }

// The object of bytes as libbpf opens it, with no call of the kernel, or null
// or an encoded error.
[[nodiscard]] inline bpf_object* open_with_libbpf(::fixy::View<std::uint8_t const> bytes,
                                                  bpf_object_open_opts const* options) noexcept {
    return bpf_object__open_mem(::foundation::core::foreign_first(bytes), bytes.size(), options);
}

// The error number of the libbpf call that gave object, or zero for an object.
// libbpf gives null and sets errno, and libbpf_get_error reads that errno for a
// null pointer, so the read is right only directly after the call.
[[nodiscard]] inline int libbpf_error_of(bpf_object const* object) noexcept {
    return ::fixy::narrow<int>(-libbpf_get_error(object)).expect("an error number is an int");
}

// The characters of a name that libbpf gives, up to its zero.  A null name is
// empty.  The characters live as long as the object that holds the name.
// Complexity: one pass over the characters.
[[nodiscard]] inline ::fixy::TextView libbpf_name(char const* name) noexcept {
    if (name == nullptr) return ::fixy::TextView{};
    std::size_t count = 0;
    while (name[count] != '\0')
        ++count;
    return ::fixy::mint_foreign_text(name, ::fixy::ElementCount{count}).characters();
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

}  // namespace crucible::test
