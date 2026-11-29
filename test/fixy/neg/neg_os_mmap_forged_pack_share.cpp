// The gate of mint_mmap and the type of the region read the primary share of
// a pack.  The read is a deduction of a member of a class that is not a
// template, and the argument of the return type of the member is the share.
// This file states the share Shared for the atom of a private map, in an
// explicit specialization of the member.  The language refuses it, because
// the specialization does not keep the return type of the template.  So no
// unit changes the share that this member gives.

#include <fixy/os/Mmap.h>

#include <type_traits>

template <>
constexpr std::type_identity<fixy::mmap::share::Shared>
fixy::mmap::detail::atom_parts_::share<fixy::mmap::share::Private>(
    std::type_identity<fixy::atom::mmap::with_share<fixy::mmap::share::Private>> /*atom*/) noexcept {
    return {};
}

int main() { return 0; }
