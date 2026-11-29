// The walk of the components of a type and the identity hash read the member
// type of a pointer to member.  The read is a deduction of a member of a class
// that is not a template, and the argument of the return type is the answer.
// This file states the member type long for a pointer to a member of the type
// Needle, in an explicit specialization of the member.  The language refuses
// it, because the specialization does not keep the return type of the
// template.  So no unit changes the member type that a walk reads.

#include <foundation/reflect/TypeComponents.h>

#include <type_traits>

namespace {
struct Needle {};
struct Holder {
    Needle needle;
};
}  // namespace

template <>
constexpr std::type_identity<long>
foundation::reflect::detail::member_pointer_parts_::member_of<Needle, Holder>(Needle Holder::* /*pointer*/) noexcept {
    return {};
}

int main() { return 0; }
