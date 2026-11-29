// The gate of mint_mmap and the type of the region read the prot of a pack.
// The read is a deduction of a member of a class that is not a template, and
// the argument of the return type of the member is the prot.  This file
// states the prot ReadOnly for the atom of an executable map, in an explicit
// specialization of the member.  The language refuses it, because the
// specialization does not keep the return type of the template.  So no unit
// changes the prot that this member gives.

#include <fixy/os/Mmap.h>

#include <type_traits>

template <>
constexpr std::type_identity<fixy::mmap::prot::ReadOnly> fixy::mmap::detail::atom_parts_::prot<fixy::mmap::prot::Exec>(
    std::type_identity<fixy::atom::mmap::with_prot<fixy::mmap::prot::Exec>> /*atom*/) noexcept {
    return {};
}

int main() { return 0; }
