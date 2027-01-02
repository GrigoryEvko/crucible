#pragma once

// Owners of objects on pages of their own reservation, which are resident
// from the mint on.
//
//   PageArray<T, N>     N elements on the pages of one reservation.  The
//                       count is in the type, as for a FixedHeapArray, and the
//                       object that holds the array holds only the span and a
//                       pointer
//   PageBox<T>          one object on the pages of one reservation, as a Box
//                       holds one object on the heap
//
// Mints
//   mint_zero_page_array<T, N>(alloc, alignment)
//                       the N elements of T{}.  T{} has a zero in each byte
//                       (ValueInitIsZeroBytes of foundation/Lifetime.h), so
//                       the lifetime of each element starts over zero bytes
//                       with no write of an element
//   mint_page_box<T>(alloc, alignment, build)
//                       the object that build() gives, built in place.  An
//                       object that does not copy or move passes, and so does
//                       an object too large for a stack.  value_init_build<T>
//                       builds T()
//   mint_page_box<T>(alloc, block, alignment, pages, build)
//                       the same box on the stated pages (BoxPages)
//   Each mint takes the allocation capability (foundation/core/AllocTag.h),
//   because it takes pages of memory, so each mint shows Alloc at its call.
//   Each mint gives the error of the kernel when the reserve or the commit
//   fails.
//
// Reads and writes
//   A PageArray has size(), view(), at(index), the loop, and the value doors
//   set, exchange, update, fill, copy_from and copy_window, as a
//   FixedHeapArray has them (foundation/core/FixedHeapArray.h).  A PageBox
//   gives its object through * and ->, as a Box does.  Each owner gives
//   storage(), the bytes of its span, for the page doors, such as a hot
//   region of a policy.
//
// Spans
//   A mint first takes a span of its key from the cache of released spans
//   (take_released_span of foundation/alloc/SpanCache.h): the requested bytes,
//   the alignment and the node of the calling thread.  A cached span is
//   resident, and it holds the bytes of its last owner, so the mint writes
//   each byte before the new owner reads one.  The zero mint zeroes the whole
//   span with one memset.  The box mint builds T() with no memset of the
//   object only for value_init_build<T> of a T whose T() writes each byte
//   (ValueInitWritesEachByte), and zeroes the span first for each other
//   build.  With no cached span, the mint reserves the bytes for reads and
//   writes at once (reserve_read_write of foundation/os/PageSource.h),
//   rounded up to whole pages, at the alignment of a page or of a huge page.
//   Each page then faults in at a write of the mint: T() of a value-init box
//   writes each byte, and each other mint stores one zero in each page.  So
//   each page is resident before the owner gives it out.
//
//   The mint changes no access after the map and takes no
//   MADV_POPULATE_WRITE.  A fault takes only the lock of its own area (Linux
//   6.4 and later).  The advice holds the lock of the map of the process for
//   a read, and it sleeps behind each thread that maps, such as a pipeline
//   that starts its threads.  A change of the access from none to reads and
//   writes can merge the area with a neighbor area and hold the lock of both.
//   On a host where other threads map, each of the two made a create sleep
//   more and run slower, although the advice costs less than the faults on
//   an idle host.
//
//   A mint takes pages of the size of the host, unless its caller states
//   BoxPages::huge_units.  Such a box mint gives the whole units of 2 MiB that
//   lie in a new span to take_huge_units (foundation/os/PageSource.h), before the
//   build writes.  One fault then makes 2 MiB resident in place of 512, and the
//   resident bytes of the span are the same.  A unit with no free huge page on
//   the node gets its pages at the build, as without the statement.  A fault
//   with the advice can wait for a compaction on some settings of the host, so
//   this form takes the tag Block, and a caller whose thread must not wait
//   states huge units only on the other settings (log_pages_of of
//   crucible/LogRows.h).  A cached span keeps the pages that it has.
//   An owner that wants huge pages later gives the range to a policy, which
//   decides.  The alignment of a huge page lets such a policy advise the
//   range.
//
//   A new span gets the placement first_touch before its first page, so no
//   access of the owner takes a fault of the NUMA balancing of the kernel
//   (the balancing of foundation/os/PageSource.h).  A cached span has it
//   already.  The kernel then moves no page of the span to an owner that went
//   to another node.
//
// Owner
//   Each owner moves and does not copy.  A move takes the span, whose pages
//   keep their address, so the pointer of the object stays valid.  The end of
//   an owner releases its span to the cache, which keeps it or unmaps it
//   (the limits of the cache).  Each object is trivially destructible, so the
//   release ends it.

#include <foundation/Lifetime.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/PlaceFacts.h>
#include <foundation/alloc/SpanCache.h>
#include <foundation/core/AllocTag.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Index.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Region.h>
#include <foundation/core/Scalar.h>
#include <foundation/os/Errno.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <cstdint>
#include <meta>
#include <new>
#include <type_traits>

namespace foundation::alloc {

// An object of a page owner: an object that an owner holds, that the release
// of the pages ends, and that fits the alignment of a page.
template <class T>
concept PageObject = core::OwnedElement<T> && std::is_trivially_destructible_v<T> && (alignof(T) <= 4096);

// The element of a page array, with a count that an Index and a View of a
// fixed extent can hold.
template <class T, std::size_t N>
concept PageArrayShape = PageObject<T> && core::IndexCount<N> && core::ViewExtent<T, N>;

// The arguments of mint_zero_page_array: the value-initialized element has
// a zero in each byte, and each closed enumeration in it names zero.
template <class T, std::size_t N>
concept CanMintZeroPageArray = PageArrayShape<T, N> && ::foundation::lifetime::ValueInitIsZeroBytes<T>
                            && core::detail::names_zero_throughout_at(^^T);

// The arguments of mint_page_box: a build that gives the T with no throw and
// with no argument.  The result is a T, so the mint builds the object from it
// in place, with no copy and no move.  The build holds no linear value by
// value, because the mint calls it with no consume.
template <class T, class Build>
concept CanMintPageBox =
    PageObject<T> && ::foundation::linear::LentNothrowCall<Build&>
    && std::same_as<::foundation::linear::lent_result_t<Build&>, T> && core::ArmsHoldNoLinearValue<Build>;

// The build of T().  For a T whose T() writes each byte, the box mint takes
// a cached span with no memset of the object.
template <class T>
struct ValueInitBuild final {
    [[nodiscard]] constexpr T operator()() const noexcept { return T(); }
};
template <class T>
inline constexpr ValueInitBuild<T> value_init_build{};

// The pages of a new span of a box mint (the spans).
enum class BoxPages : std::uint8_t {
    // Pages of the size of the host.
    base = 0,
    // A huge page for each whole unit of 2 MiB that lies in the span, where the
    // node has a free one.
    huge_units = 1,
};

template <class T, std::size_t N>
    requires PageArrayShape<T, N>
class PageArray;

template <class T>
    requires PageObject<T>
class PageBox;

namespace detail {

// The one builder of an owner from its span, which the mints call.  Each
// owner befriends it, so only a mint builds an owner.
struct PageOwnerBuild;

}  // namespace detail

}  // namespace foundation::alloc

namespace foundation::core {

// The door of a page array to the raw constructors of a View (the doors of
// the owners above foundation/core/Region.h).  The invariant: the mint
// starts N live elements from the first one before it builds the array, the
// array holds their pages to its end, and a move keeps their address.  So
// the View of a fixed extent N holds live elements only.  PageArray is the
// one friend.
class PageArrayCountDoor final : ::foundation::NoObject<PageArrayCountDoor> {
    template <class T, std::size_t N>
        requires ::foundation::alloc::PageArrayShape<T, N>
    friend class ::foundation::alloc::PageArray;

    // The N live elements from first.
    template <std::size_t N, class T>
    [[nodiscard]] CRUCIBLE_INLINE static constexpr View<T, N> held_run_(T* first) noexcept {
        return View<T, N>{first};
    }
};

}  // namespace foundation::core

namespace foundation::alloc {

namespace detail {

// Releases the span of an owner of T to the cache of the process, unless a
// move took it.  When T holds a secret (HoldsSecret of
// foundation/core/Zeroize.h), each byte of the span first takes the kept
// clear of zeroize_range, so the cache holds no byte of a secret.  The test
// is an if constexpr, so each other T pays nothing.
template <class T>
inline void release_held_span(ResidentSpan&& span, bool is_held) noexcept {
    if (!is_held) return;
    if constexpr (core::HoldsSecret<T>) {
        core::zeroize_range(span.bytes());
    }
    release_span(static_cast<ResidentSpan&&>(span));
}

}  // namespace detail

// The array states by_arguments<0>{} of foundation/Transfer.h: it owns its
// elements, as a FixedHeapArray owns its elements, and it moves between
// threads as its element type does.  Its one pointer names the first element
// on the pages of its own span.
template <class T, std::size_t N>
    requires PageArrayShape<T, N>
class [[nodiscard]][[= ::foundation::transfer::by_arguments<0>{}]] PageArray final
    : public core::RunReadVerbs<PageArray<T, N>, T, N, N, core::ReadVerbSet::view_and_loop>,
      public core::FixedRunDoors<PageArray<T, N>, T, N> {
    friend struct detail::PageOwnerBuild;

    ResidentSpan span_;
    // The first element, or null after a move took the span.
    T* first_ = nullptr;

    PageArray(ResidentSpan&& span, T* first) noexcept : span_{static_cast<ResidentSpan&&>(span)}, first_{first} {}

    // The View of the const elements, which view() of the base gives with the
    // key RunReadKey that only the base builds.
    [[nodiscard]] friend constexpr core::View<T const, N>
    read_run_(core::RunReadKey const& /*key*/, PageArray const& array CRUCIBLE_LIFETIMEBOUND) noexcept {
        return core::PageArrayCountDoor::held_run_<N, T const>(array.first_);
    }
    friend void read_run_(core::RunReadKey const& key, PageArray const&& array) =
        delete("the run of a temporary array ends with the full expression: name the array first");

public:
    using element_type = T;

    // The pages of the elements (foundation/alloc/Demand.h).
    [[nodiscard]] static consteval MemoryBound most_memory() noexcept {
        return MemoryBound{.own_pages = whole_pages(core::ByteCount{N * sizeof(T)})};
    }

    PageArray(PageArray&& other) noexcept : span_{static_cast<ResidentSpan&&>(other.span_)}, first_{other.first_} {
        other.first_ = nullptr;
    }
    PageArray(PageArray const&) = delete("a PageArray owns its pages alone: a copy would release them two times");
    PageArray&
    operator=(PageArray const&) = delete("a PageArray owns its pages alone: a copy would release them two times");
    PageArray& operator=(PageArray&&) =
        delete("an assignment would release the pages of the elements that a reader of the target holds");
    ~PageArray() { detail::release_held_span<T>(static_cast<ResidentSpan&&>(span_), first_ != nullptr); }

    [[nodiscard]] static constexpr std::size_t size() noexcept { return N; }

    // The run of the elements for the base, with the key of a frame, as for
    // a FixedHeapArray.
    [[nodiscard]] friend constexpr core::View<T, N> frame_run_(core::detail::FrameKey const& /*key*/,
                                                               PageArray& array) noexcept {
        return core::PageArrayCountDoor::held_run_<N>(array.first_);
    }

    // The element at a proven index for the base, with the key of a frame, as
    // for a FixedHeapArray.
    [[nodiscard]] friend constexpr T& frame_element_(core::detail::FrameKey const& /*key*/, PageArray& array,
                                                     core::Index<N> index) noexcept {
        return array.first_[index.raw()];
    }

    // The bytes of the span, whole pages, for the page doors.
    [[nodiscard]] core::View<std::uint8_t> storage() & noexcept { return span_.bytes(); }
    void storage() && = delete("the bytes of a temporary array are released at the end of the full expression");

    // The read at(index), the value doors set, exchange, update, fill,
    // copy_from and copy_window, the element door with_element, and the
    // refused frame door with_mut come from the base FixedRunDoors of
    // foundation/core/Array.h, as for a FixedHeapArray.
};

// The box states by_arguments<0>{} of foundation/Transfer.h: it owns its
// object, as a Box does, and it moves between threads as its object does.
// Its one pointer names the object on the pages of its own span.
template <class T>
    requires PageObject<T>
class [[nodiscard]][[= ::foundation::transfer::by_arguments<0>{}]] PageBox final {
    friend struct detail::PageOwnerBuild;

    ResidentSpan span_;
    // The object, or null after a move took the span.
    T* object_ = nullptr;

    PageBox(ResidentSpan&& span, T* object) noexcept : span_{static_cast<ResidentSpan&&>(span)}, object_{object} {}

public:
    using element_type = T;

    // The pages of the object (foundation/alloc/Demand.h).
    [[nodiscard]] static consteval MemoryBound most_memory() noexcept {
        return MemoryBound{.own_pages = whole_pages(core::ByteCount{sizeof(T)})};
    }

    PageBox(PageBox&& other) noexcept : span_{static_cast<ResidentSpan&&>(other.span_)}, object_{other.object_} {
        other.object_ = nullptr;
    }
    PageBox(PageBox const&) = delete("a PageBox owns its pages alone: a copy would release them two times");
    PageBox& operator=(PageBox const&) = delete("a PageBox owns its pages alone: a copy would release them two times");
    PageBox& operator=(PageBox&&) =
        delete("an assignment would release the pages of the object that a reader of the target holds");
    ~PageBox() { detail::release_held_span<T>(static_cast<ResidentSpan&&>(span_), object_ != nullptr); }

    [[nodiscard]] CRUCIBLE_INLINE T& operator*() & noexcept { return *object_; }
    [[nodiscard]] CRUCIBLE_INLINE T const& operator*() const& noexcept { return *object_; }
    [[nodiscard]] CRUCIBLE_INLINE T* operator->() & noexcept { return object_; }
    [[nodiscard]] CRUCIBLE_INLINE T const* operator->() const& noexcept { return object_; }
    T& operator*() && = delete("a borrow of a temporary PageBox dangles at the end of the full expression");
    T const& operator*() const&& = delete("a borrow of a temporary PageBox dangles at the end of the full expression");
    T* operator->() && = delete("a borrow of a temporary PageBox dangles at the end of the full expression");
    T const* operator->() const&& = delete("a borrow of a temporary PageBox dangles at the end of the full expression");

    // The bytes of the span, whole pages, for the page doors.
    [[nodiscard]] core::View<std::uint8_t> storage() & noexcept { return span_.bytes(); }
    void storage() && = delete("the bytes of a temporary box are released at the end of the full expression");
};

namespace detail {

// The first byte of a span.  first_of_ is a hidden friend of View, which the
// lookup of its arguments finds.
[[nodiscard]] inline std::uint8_t* first_byte_(ResidentSpan& span) noexcept {
    return first_of_(core::detail::BaseLayerRead{}, span.bytes());
}

struct PageOwnerBuild {
    // The shape of a mint of bytes on the node of the calling thread.  A host
    // that tells no node gives the node zero.
    [[nodiscard]] static SpanShape key_of(std::size_t bytes, os::ReserveAlignment alignment) noexcept {
        return SpanShape{
            .bytes = bytes,
            .alignment = alignment,
            .node = os::current_node().match([](os::NumaNodeId node) noexcept { return node; },
                                             [](os::Errno) noexcept { return os::NumaNodeId::constant<0>(); })};
    }

    // The write that makes the pages of a new span resident.
    enum class FirstTouch : std::uint8_t {
        // The build writes each byte, so each page faults in at the build.
        by_build,
        // The mint stores one zero in each page, which leaves the zero bytes
        // of the kernel as they are.
        each_page,
    };

    // The whole units of 2 MiB that lie in a committed range from the first byte
    // of its reservation on, or none.  The kernel can give any address of a page,
    // so the first unit can start after the first byte.  Complexity: O(1).
    [[nodiscard]] static core::Option<os::CommittedRange> units_in(os::Reservation& reservation,
                                                                   os::CommittedRange const& range) noexcept {
        constexpr std::size_t kUnit = core::kHugePageBytes.raw();
        std::size_t const bytes = range.size().raw();
        std::size_t const head = (kUnit - reservation.address_of(range.reserved()) % kUnit) % kUnit;
        if (head >= bytes) return core::none;
        std::size_t const whole = (bytes - head) / kUnit * kUnit;
        if (whole == 0) return core::none;
        return reservation.part_of(range, core::side_as<os::side::RangeStart>(core::ByteCount{head}),
                                   core::ByteCount{whole});
    }

    // Gives the whole units of the bytes to huge pages (BoxPages::huge_units).
    // Complexity: three calls of the kernel, and one fault for each unit.
    static void take_units(core::Block block, os::Reservation& reservation, os::CommittedRange const& range) noexcept {
        units_in(reservation, range)
            .match(
                [&reservation, block](os::CommittedRange units) noexcept {
                    static_cast<void>(reservation.take_huge_units(block, units, os::Placement::first_touch()));
                },
                []() noexcept {});
    }

    // Reserves and commits the bytes of the key.  With a tag Block, the whole
    // units of the bytes take huge pages (take_units).  With each_page, the mint
    // stores one zero in each page, so each page faults in through the lock of
    // its own area.  A kernel that refuses the placement leaves the span as it
    // is.  Complexity: three calls of the kernel, the ones of take_units, and one
    // fault for each page of no unit.
    [[nodiscard]] static core::Result<ResidentSpan, os::Errno> take_new(SpanShape const& key, FirstTouch touch,
                                                                        core::Option<core::Block> huge_units) noexcept {
        CRUCIBLE_TRY(reservation, os::reserve_read_write(core::ByteCount{key.bytes}, key.alignment));
        static_cast<void>(reservation.bind(reservation.whole(), os::Placement::first_touch()));
        CRUCIBLE_TRY(committed, reservation.commit(reservation.whole()));
        static_cast<core::Option<core::Block>&&>(huge_units)
            .match(
                [&reservation, &committed](core::Block block) noexcept { take_units(block, reservation, committed); },
                []() noexcept {});
        if (touch == FirstTouch::each_page) {
            std::size_t const page = reservation.page_size().raw();
            core::View<std::uint8_t> const bytes = reservation.bytes_of(committed);
            std::uint8_t* const first = first_of_(core::detail::BaseLayerRead{}, bytes);
            for (std::size_t offset = 0; offset < bytes.size(); offset += page)
                first[offset] = 0;
        }
        return ResidentSpan{static_cast<os::Reservation&&>(reservation), committed, key};
    }

    // A resident span of the key with a zero in each byte: a cached span that
    // a memset zeroes, or new pages that the mint touches (take_new).
    [[nodiscard]] static core::Result<ResidentSpan, os::Errno>
    take_zeroed(SpanShape const& key, core::Option<core::Block> huge_units) noexcept {
        core::Option<DirtySpan> cached = take_released_span(key);
        if (cached.is_some()) return static_cast<core::Option<DirtySpan>&&>(cached).expect("a span").zeroed();
        return take_new(key, FirstTouch::each_page, static_cast<core::Option<core::Block>&&>(huge_units));
    }

    // The body of the two box mints.  Complexity: as for mint_page_box.
    template <class T, class Build>
    [[nodiscard]] static core::Result<PageBox<T>, os::Errno>
    take_box(os::ReserveAlignment alignment, core::Option<core::Block> huge_units, Build& build) noexcept {
        SpanShape const key = key_of(sizeof(T), alignment);
        if constexpr (std::same_as<Build, ValueInitBuild<T>> && ::foundation::lifetime::ValueInitWritesEachByte<T>) {
            core::Option<DirtySpan> cached = take_released_span(key);
            if (cached.is_some()) {
                BuiltSpan<T> built =
                    static_cast<core::Option<DirtySpan>&&>(cached).expect("a span").template build_value_init<T>();
                return box<T>(static_cast<ResidentSpan&&>(built.span), built.object);
            }
            CRUCIBLE_TRY(span,
                         take_new(key, FirstTouch::by_build, static_cast<core::Option<core::Block>&&>(huge_units)));
            T* const object = ::new(first_byte_(span)) T(::foundation::linear::call_lent(build));
            return box<T>(static_cast<ResidentSpan&&>(span), object);
        } else {
            CRUCIBLE_TRY(span, take_zeroed(key, static_cast<core::Option<core::Block>&&>(huge_units)));
            T* const object = ::new(first_byte_(span)) T(::foundation::linear::call_lent(build));
            return box<T>(static_cast<ResidentSpan&&>(span), object);
        }
    }

    template <class T, std::size_t N>
    [[nodiscard]] static PageArray<T, N> array(ResidentSpan&& span, T* first) noexcept {
        static_assert(::foundation::linear::HoldsNoLinearValue<T>,
                      "PageArray: the release of the pages runs no code of an element, so a linear element would be "
                      "lost: hold it in a HeapArray");
        return PageArray<T, N>{static_cast<ResidentSpan&&>(span), first};
    }

    template <class T>
    [[nodiscard]] static PageBox<T> box(ResidentSpan&& span, T* object) noexcept {
        static_assert(::foundation::linear::HoldsNoLinearValue<T>,
                      "PageBox: the release of the pages runs no code of the object, so a linear object would be lost: "
                      "hold it in a Box");
        return PageBox<T>{static_cast<ResidentSpan&&>(span), object};
    }
};

}  // namespace detail

// The N elements of T{} on resident pages with a zero in each byte, with no
// write of an element: T{} has a zero in each byte, so the lifetime of each
// element starts over the zero bytes.  Complexity: a take of the cache and a
// memset of the span, or three calls of the kernel and one fault for each page.
template <class T, std::size_t N>
    requires CanMintZeroPageArray<T, N>
[[nodiscard]] core::Result<PageArray<T, N>, os::Errno> mint_zero_page_array(core::Alloc /*allocation*/,
                                                                            os::ReserveAlignment alignment) noexcept {
    CRUCIBLE_TRY(span, detail::PageOwnerBuild::take_zeroed(detail::PageOwnerBuild::key_of(N * sizeof(T), alignment),
                                                           core::none));
    T* const first = ::foundation::lifetime::detail::start_over_own_bytes_<T>(detail::first_byte_(span), N);
    return detail::PageOwnerBuild::array<T, N>(static_cast<ResidentSpan&&>(span), first);
}

// The object that build() gives, built in place on resident pages.  A
// cached span holds the bytes of its last owner.  The mint writes each one:
// T() of value_init_build<T> writes each byte when ValueInitWritesEachByte
// holds, and each other build gets a span that a memset zeroed.  The build
// runs through call_lent of foundation/Linear.h, as the build of a Sealed
// does.  Complexity: the cost of build, and a take of the cache and at most a
// memset of the span, or three calls of the kernel and one fault for each page.
template <class T, class Build>
    requires CanMintPageBox<T, Build>
[[nodiscard]] core::Result<PageBox<T>, os::Errno> mint_page_box(core::Alloc /*allocation*/,
                                                                os::ReserveAlignment alignment, Build build) noexcept {
    return detail::PageOwnerBuild::take_box<T>(alignment, core::none, build);
}

// The same box, whose new span gets the stated pages (the spans).  With
// BoxPages::huge_units, a fault of the mint can wait for a compaction of the
// kernel on some settings of the host, so the mint takes the tag Block.
// Complexity: as above, with one fault for each unit that gets a huge page in
// place of the faults of its pages, and three calls of the kernel more.
template <class T, class Build>
    requires CanMintPageBox<T, Build>
[[nodiscard]] core::Result<PageBox<T>, os::Errno> mint_page_box(core::Alloc /*allocation*/, core::Block block,
                                                                os::ReserveAlignment alignment, BoxPages pages,
                                                                Build build) noexcept {
    return detail::PageOwnerBuild::take_box<T>(
        alignment, pages == BoxPages::huge_units ? core::some(block) : core::Option<core::Block>{core::none}, build);
}

}  // namespace foundation::alloc
