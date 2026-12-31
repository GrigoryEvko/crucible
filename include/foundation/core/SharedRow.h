#pragma once

// A row of objects that many threads share by design, such as the deques and
// the frames of a pool of workers.
//
//   SharedRow<T, N>     N objects of a Synchronized type T in one array.
//                       at(index) gives a reference to the object at a proven
//                       Index<N>
//   HeadedRow<Head, T, N>
//                       a head, a count, and N places for objects of T, of
//                       which the constructor starts the first count ones.
//                       size() is the count, at(index) gives the object of a
//                       started place, and peek() gives the head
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
//
// A row with a head
//   The frame of a function holds a HeadedRow whose N is the most that a call
//   can use, such as one word for each member of the largest pool.  A call that
//   uses two objects then writes two and not N.  The head and the count stand
//   before the places, so one read of their cache line gives both.  Each thread
//   reads the head, and no thread writes it.

#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/ByteMarks.h>
#include <foundation/core/Index.h>

#include <cstddef>
#include <cstdint>
#include <new>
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

template <class Head, SharedRowObject T, std::size_t N>
    requires IndexCount<N> && std::is_trivially_destructible_v<T>
class HeadedRow;

namespace detail {

// The places of a HeadedRow.  Its count tells which places hold an object, and no
// code reads another one.  The constructor starts no object.
template <class T, std::size_t N>
union[[= ::foundation::core::counted_slots{}]] RowPlaces {
private:
    // The active member before the first object starts.  It holds no value.
    struct NoObjectYet final {};

    NoObjectYet no_object_yet_;
    T objects_[N];
    // The bytes of the array.  No code reads or writes them.  With this member the
    // union has no padding byte, so GCC 16 clears no byte of a place (ListSlots of
    // foundation/core/List.h).
    unsigned char bytes_[sizeof(T) * N];

    // Only the row of the same objects reaches a place.
    template <class Head, SharedRowObject Object, std::size_t Count>
        requires IndexCount<Count> && std::is_trivially_destructible_v<Object>
    friend class ::foundation::core::HeadedRow;

public:
    constexpr RowPlaces() noexcept : no_object_yet_{} {}
};

}  // namespace detail

// A head and the first count objects of a row of N places (a row with a head).
template <class Head, SharedRowObject T, std::size_t N>
    requires IndexCount<N> && std::is_trivially_destructible_v<T>
class HeadedRow final : ::foundation::Pinned<HeadedRow<Head, T, N>> {
public:
    // Starts the first count objects, and builds the head from its parts.  Each part is a
    // named object, because a head can hold a reference to it.  The caller keeps such a part
    // alive as long as the row.  Complexity: O(count).
    template <class... Parts>
        requires std::is_nothrow_constructible_v<Head, Parts&...>
    explicit constexpr HeadedRow(std::uint32_t count, Parts&... parts) noexcept : count_{count}, head_{parts...} {
        CRUCIBLE_PRE(count <= N);
        for (std::uint32_t place = 0; place < count; ++place)
            ::new(static_cast<void*>(places_.objects_ + place)) T();
    }

    // The count of the objects that started.
    [[nodiscard]] constexpr std::uint32_t size() const noexcept { return count_; }

    // The head, for a read.
    [[nodiscard]] constexpr std::remove_reference_t<Head> const& peek() const& noexcept { return head_; }
    void peek() const&& = delete("the head of a temporary row dangles at the end of the full expression");

    // The object of a started place.  Complexity: O(1).
    [[nodiscard]] constexpr T const& at(Index<N> index) const& noexcept {
        CRUCIBLE_PRE(index.raw() < count_);
        return places_.objects_[index.raw()];
    }
    void at(Index<N> index) const&& = delete("an object of a temporary row dangles at the end of the full "
                                             "expression");

private:
    std::uint32_t const count_;
    Head const head_;
    detail::RowPlaces<T, N> places_{};
};

}  // namespace foundation::core
