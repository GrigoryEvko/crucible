// A holder of its own key borrows no part of an argument that the caller moves into its
// mint.
//
// Violation: the holder keeps a View, and the argument is a temporary with an array.  The
// maker gives the holder a View of that array through a second name of the argument, and
// the array ends with the call.
//
// Expected diagnostic: OwnHolderMake of foundation/core/KeyedMint.h refuses the maker, and
// it names BorrowsNoRvalueArgument of foundation/core/Choice.h.

#include <foundation/core/Array.h>
#include <foundation/core/KeyedMint.h>
#include <foundation/core/Region.h>

#include <concepts>
#include <cstddef>

namespace {
using IntView = ::foundation::core::View<int const>;

struct Holder {
    IntView note{};
    ::foundation::core::FixedArray<int, 4> own{7, 7, 7, 7};
};

class NoteKeeper final {
    IntView note_{};
    [[no_unique_address]] ::foundation::core::HolderKey<NoteKeeper> key_{};

public:
    explicit NoteKeeper(IntView note) noexcept : note_{note} {}
    [[nodiscard]] int sum() const noexcept {
        int total = 0;
        for (int const number : note_)
            total += number;
        return total;
    }
};

struct KeeperMaker {
    template <class Brand>
        requires(!std::same_as<Brand, ::foundation::core::Unkeyed>)
    [[nodiscard]] NoteKeeper operator()(::foundation::core::MintedBrand<Brand>, Holder&& other) const noexcept {
        Holder& second = other;
        return NoteKeeper{second.own.view()};
    }
};
}  // namespace

int main() {
    auto const keeper = ::foundation::core::mint_keyed(KeeperMaker{}, Holder{});
    return keeper.sum() == 28 ? 0 : 2;
}
