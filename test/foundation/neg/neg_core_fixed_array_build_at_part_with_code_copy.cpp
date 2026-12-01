// An argument of the value door build_at of a FixedArray is a const reference
// to a part of an element, and the part has a copy constructor of its own.
// The element takes its slot while the function runs, so the door reads such
// an argument into its frame first.  A copy of this part is no copy of bytes,
// so the door refuses the argument.

#include <foundation/core/Array.h>
#include <foundation/core/Index.h>

namespace {

struct Counted {
    int value = 0;
    Counted() noexcept = default;
    Counted(Counted const& other) noexcept : value{other.value} {}
    Counted& operator=(Counted const&) noexcept = default;
};

struct Holder {
    Counted counted{};
    long first = 0;
    long second = 0;
};

[[nodiscard]] Holder remake(Counted const& counted) noexcept {
    Holder made{};
    made.first = counted.value;
    return made;
}

}  // namespace

int main() {
    ::foundation::core::FixedArray<Holder, 2> holders{};
    holders.build_at(::foundation::core::index<0>(), remake, holders.at(::foundation::core::index<1>()).counted);
    return static_cast<int>(holders.at(::foundation::core::index<0>()).first);
}
