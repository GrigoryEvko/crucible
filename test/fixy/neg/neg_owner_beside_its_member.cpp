// Negative-compile test. This file must fail to compile.
//
// rename takes a View of an array of the caller, gives the array of the name new
// storage, and then reads the View.  The call gives the array of the name itself, so
// the View names freed storage.  The two parameters have different classes, because
// one object holds the other one as a member.
//
// Expected diagnostic: the call gives one object to two parameters.

#include <fixy/Core.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace {

using Letters = ::fixy::HeapArray<char>;

struct Document final {
    Letters name{};
    Letters body{};
    std::size_t length = 0;

    void rename(Letters const& letters, Letters storage) noexcept {
        ::fixy::View<char const> const source = letters.view();
        name = std::move(storage);
        length = source.size();
    }
};

[[maybe_unused]] std::size_t rename_by_its_name(Letters letters, Letters storage) noexcept {
    Document document{};
    document.name = std::move(letters);
    document.rename(document.name, std::move(storage));
    return document.length;
}

}  // namespace

int main() { return 0; }
