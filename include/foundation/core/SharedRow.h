#pragma once

// A row of objects that many threads share by design, such as the deques and
// the frames of a pool of workers.
//
//   SharedRow<T, N>     N objects of a Synchronized type T in one array.
//                       at(index) gives a reference to the object at a proven
//                       Index<N>
//
// A FixedArray lends an element that its holder writes only in a body,
// because a reference out of the body could reach a writer of the array.  The
// objects of a shared row are Synchronized (foundation/Transfer.h): each door
// of an object is safe while another thread uses it, so a second reference to
// an object takes nothing from the first.  So the row gives the reference
// out, and a holder can keep it, such as the end of a deque that binds its
// deque for the life of a worker.  A row of a temporary gives no reference,
// because the reference would dangle at the end of the full expression.
//
// The row does not copy and does not move, because a holder keeps a
// reference to an object.  The objects start with their default constructor,
// in the order of the indexes.

#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/core/Index.h>

#include <cstddef>
#include <type_traits>

namespace foundation::core {

// An object of a shared row: a Synchronized class that starts with no
// argument.
template <class T>
concept SharedRowObject =
    std::is_class_v<T> && ::foundation::transfer::Synchronized<T> && std::is_nothrow_default_constructible_v<T>;

template <SharedRowObject T, std::size_t N>
    requires IndexCount<N>
class SharedRow final : ::foundation::Pinned<SharedRow<T, N>> {
public:
    constexpr SharedRow() noexcept = default;

    [[nodiscard]] static constexpr std::size_t size() noexcept { return N; }

    // The object at a proven index.  Complexity: O(1).
    [[nodiscard]] constexpr T& at(Index<N> index) & noexcept { return objects_[index.raw()]; }
    [[nodiscard]] constexpr T const& at(Index<N> index) const& noexcept { return objects_[index.raw()]; }
    void at(Index<N> index) && = delete("an object of a temporary row dangles at the end of the full expression");
    void at(Index<N> index) const&& = delete("an object of a temporary row dangles at the end of the full "
                                             "expression");

private:
    T objects_[N]{};
};

}  // namespace foundation::core
