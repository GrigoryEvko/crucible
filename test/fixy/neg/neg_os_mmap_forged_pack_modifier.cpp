// The door of a region receives the modifiers of a pack: the share flags
// that stack on the primary share, and the licences.  The modifiers of one
// atom come from a member of a class that is not a template, and the return
// type of the member is the list.  The prot atom of an executable map adds
// no modifier.  This file states that it adds the licence trusted_jit, in an
// explicit specialization of the member.  The language refuses it, because
// the specialization does not keep the return type of the template.  So no
// unit adds a licence that the pack does not name through this member.

#include <fixy/os/Mmap.h>

#include <type_traits>

template <>
constexpr fixy::mmap::detail::region_modifiers<fixy::atom::mmap::trusted_jit>
fixy::mmap::detail::modifier_parts_::of<fixy::atom::mmap::with_prot<fixy::mmap::prot::Exec>>(
    std::type_identity<fixy::atom::mmap::with_prot<fixy::mmap::prot::Exec>> /*atom*/) noexcept {
    return {};
}

int main() { return 0; }
