// The address of each process-wide object, as the party that holds this file
// sees it: one of the two libraries, or the program of the test.  See
// process_wide_libraries.h.  An object whose name sits in a detail namespace of
// foundation or fixy has no row here: the claim test reads the record of
// producer claims through its public check.  The probe settings of the ledger
// have no row, because their header needs the bench harness.

#include "process_wide_libraries.h"

#include <crucible/CKernel.h>
#include <crucible/RegistrationSeal.h>
#include <crucible/SchemaTable.h>
#include <crucible/warden/Registry.h>
#include <fixy/Ctx.h>
#include <fixy/os/DirectoryLock.h>
#include <fixy/os/Fs.h>
#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/HeapFront.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Root.h>
#include <foundation/effects/Effect.h>
#include <foundation/ThreadSlot.h>
#include <foundation/os/Fork.h>
#include <foundation/os/KernelFloor.h>

#include <utility>

namespace process_wide_libraries {

namespace {

template <std::size_t Count>
[[nodiscard]] ObjectKey key_at(::fixy::FixedArray<::fixy::AddressKey, Count> const& keys, unsigned index) noexcept {
    return keys.view().get(index).map([](auto key) noexcept { return *key; });
}

}  // namespace

ObjectKey own_object_key(unsigned index) noexcept {
    using ::fixy::mint_address_key;
    return key_at(
        ::fixy::FixedArray<::fixy::AddressKey, 8>{
            mint_address_key(&crucible::detail::static_ckernel_table_),
            mint_address_key(crucible::global_ckernel_table().value()),
            mint_address_key(&crucible::global_schema_table()),
            mint_address_key(&crucible::late_schema_table()),
            mint_address_key(&crucible::warden::HotRegionRegistry::instance()),
            mint_address_key(&::foundation::alloc::alloc_root_),
            mint_address_key(&::foundation::alloc::sentinel_heap_),
            mint_address_key(&::foundation::alloc::sentinel_front_),
        },
        index);
}

ObjectKey own_thread_object_key(unsigned index) noexcept {
    using ::fixy::mint_address_key;
    return key_at(::fixy::FixedArray<::fixy::AddressKey, 3>{mint_address_key(&per_thread_value),
                                                            mint_address_key(&per_thread_local()),
                                                            mint_address_key(&PerThreadHolder::held)},
                  index);
}

ObjectKey own_control_key(unsigned index) noexcept {
    using ::fixy::mint_address_key;
    return key_at(::fixy::FixedArray<::fixy::AddressKey, 2>{mint_address_key(&control_value),
                                                            mint_address_key(&control_thread_value)},
                  index);
}

// The member holds an address, so its value is read as a comparison with
// the address of the first object on this thread: 1 when it points there.
// Index 3 is the ThreadLocalRef cell.
std::uint64_t own_thread_object_value(unsigned index) noexcept {
    if (index == 0) return per_thread_value;
    if (index == 1) return per_thread_local();
    if (index == 3) return ThreadCell{}.peek();
    return PerThreadHolder::held == &per_thread_value ? 1u : 0u;
}

::fixy::AddressKey own_heap_cell_key() noexcept { return ::fixy::mint_address_key(&::foundation::alloc::tls_heap_); }

bool is_own_heap_sentinel() noexcept { return ::foundation::alloc::is_sentinel(::foundation::alloc::current_heap()); }

std::uint16_t own_heap_id() noexcept { return static_cast<std::uint16_t>(::foundation::alloc::current_heap().self()); }

void mint_blocks(CrossingBlocks& blocks, std::uint64_t value) noexcept {
    using Boxed = ::fixy::Box<std::uint64_t>;
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    blocks.boxes = ::fixy::some(::fixy::mint_heap_array_with<Boxed>(
        alloc, ::fixy::HeapCount<Boxed>::constant<kCrossingBoxes>(), [alloc, value](std::size_t position) noexcept {
            return ::fixy::mint_box<std::uint64_t>(alloc, value + position);
        }));
    blocks.span =
        ::fixy::some(::fixy::mint_heap_array(alloc, ::fixy::HeapCount<std::uint8_t>::constant<kCrossingSpanBytes>(),
                                             static_cast<std::uint8_t>(value & 0xffu)));
}

bool end_blocks(CrossingBlocks& blocks, std::uint64_t value) noexcept {
    auto const boxes = std::move(blocks.boxes).expect("another party minted the boxes");
    auto const span = std::move(blocks.span).expect("another party minted the span");
    std::uint64_t expected = value;
    bool is_right = boxes.size() == kCrossingBoxes;
    for (::fixy::Box<std::uint64_t> const& box : boxes.view()) {
        is_right = is_right && *box == expected;
        ++expected;
    }
    ::fixy::View<std::uint8_t const> const bytes = span.view();
    auto const is_stamp = [value](auto byte) noexcept { return *byte == (value & 0xffu); };
    return is_right && bytes.size() == kCrossingSpanBytes && bytes.first().is_some_and(is_stamp)
        && bytes.last().is_some_and(is_stamp);
}

bool refuses_the_lock_of_no_directory() noexcept {
    constexpr ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    ::fixy::fs::DirectoryHandle const none{};
    return ::fixy::fs::mint_directory_lock(ctx, none.ref(), ::fixy::fs::LockReach::local_file_system).is_err();
}

bool closes_a_seal_of_its_own() noexcept {
    constexpr ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    crucible::RegistrationSeal seal{};
    seal.seal(ctx);
    return seal.is_sealed();
}

}  // namespace process_wide_libraries

process_wide_libraries::ObjectKey process_wide_object_key(unsigned index) noexcept {
    return process_wide_libraries::own_object_key(index);
}

process_wide_libraries::ObjectKey process_wide_thread_object_key(unsigned index) noexcept {
    return process_wide_libraries::own_thread_object_key(index);
}

void process_wide_set_thread_objects(std::uint64_t value) noexcept {
    using namespace process_wide_libraries;
    per_thread_value = value;
    per_thread_local() = value;
    PerThreadHolder::held = &per_thread_value;
    ThreadCell{}.store(value);
}

process_wide_libraries::ObjectKey process_wide_control_key(unsigned index) noexcept {
    return process_wide_libraries::own_control_key(index);
}

std::uint64_t process_wide_thread_object_value(unsigned index) noexcept {
    return process_wide_libraries::own_thread_object_value(index);
}

void process_wide_report_floor_fallbacks() noexcept {
    ::foundation::os::report_kernel_fallbacks_once(::foundation::os::minimum_kernel());
}

void process_wide_open_init_door() noexcept {
    static_cast<void>(::foundation::effects::host::InitOwner::mint_init_context());
}

::fixy::AddressKey process_wide_heap_cell_key() noexcept { return process_wide_libraries::own_heap_cell_key(); }

int process_wide_heap_is_sentinel() noexcept { return process_wide_libraries::is_own_heap_sentinel() ? 1 : 0; }

void process_wide_start_alloc_root() noexcept { ::foundation::alloc::ensure_root(); }

int process_wide_sentinel_holds_host_map() noexcept {
    namespace alloc = ::foundation::alloc;
    alloc::BiasedChunkMap const map = alloc::sentinel_heap_.chunk_map();
    bool const is_host_map = alloc::alloc_root_.is_ready() && !map.is_empty()
                          && map == alloc::alloc_root_.window(alloc::kHostWindow).chunk_map();
    return is_host_map && alloc::sentinel_heap_.self() == alloc::ChunkOwner::none ? 1 : 0;
}

void process_wide_claim_heap() noexcept {
    static_cast<void>(::foundation::alloc::claim_thread_heap(::foundation::effects::testing::test().alloc));
}

std::uint16_t process_wide_heap_id() noexcept { return process_wide_libraries::own_heap_id(); }

void process_wide_mint_blocks(process_wide_libraries::CrossingBlocks& blocks, std::uint64_t value) noexcept {
    process_wide_libraries::mint_blocks(blocks, value);
}

bool process_wide_end_blocks(process_wide_libraries::CrossingBlocks& blocks, std::uint64_t value) noexcept {
    return process_wide_libraries::end_blocks(blocks, value);
}

std::uint64_t process_wide_count_calls() noexcept {
    static constinit std::uint64_t calls = 0;
    return ++calls;
}

std::uint32_t process_wide_thread_slot() noexcept { return ::foundation::current_thread_slot().raw(); }

std::uint64_t process_wide_fork_epoch() noexcept { return ::foundation::os::current_fork_epoch().raw(); }

std::uint64_t process_wide_read_auxiliary(::foundation::os::AuxiliaryEntry entry) noexcept {
    return ::foundation::os::read_auxiliary(entry).value_or(0);
}
