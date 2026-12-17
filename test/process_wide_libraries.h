#pragma once

// The entry points that two shared libraries export for
// test_process_wide_across_libraries.  The test loads the two libraries with
// dlopen and RTLD_LOCAL, as crucible_native.py loads the two vessel
// libraries.  process_wide_writer.cpp puts a value into each process-wide
// object, and process_wide_reader.cpp reads it back.  process_wide_objects.cpp
// is compiled into the two libraries, and it gives the address of each object
// as the library that asks sees it.

#include <fixy/Core.h>
#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/ThreadLocalRef.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>

namespace process_wide_libraries {

// The single-producer state whose claim the two libraries share.
struct SharedBrand {
    ::foundation::effects::host::ProducerClaim<SharedBrand> claim;
};

// Objects for each thread, in the three shapes that the marker takes.  The
// test shows one object for each thread across the two libraries.  The member
// has the shape of a flag that a thread keeps about the stage it holds.
CRUCIBLE_PROCESS_WIDE inline constinit thread_local std::uint64_t per_thread_value = 0;

CRUCIBLE_PROCESS_WIDE inline std::uint64_t& per_thread_local() noexcept {
    thread_local std::uint64_t instance = 0;
    return instance;
}

struct PerThreadHolder {
    CRUCIBLE_PROCESS_WIDE static inline constinit thread_local const std::uint64_t* held = nullptr;
};

// The cell of a ThreadLocalRef.  The two libraries name one tag and one value
// type, so a thread reads one cell, whatever library reads it.  The tag has
// the visibility of each class of the tree, as the tag of a product user has.
struct ThreadCellTag {};
using ThreadCell = ::foundation::ThreadLocalRef<ThreadCellTag, unsigned long long>;

// The controls carry no marker, so each library holds its own copy.  They
// show that the test loads two separate copies, so a shared address above is
// the work of the marker and not of the load.
inline constinit std::uint64_t control_value = 0;
inline constinit thread_local std::uint64_t control_thread_value = 0;

// Arbitrary schema hashes.  The test is about the tables, not the hash.
inline constexpr std::uint64_t kPublishedHash = 0x5A11000000000001ULL;
inline constexpr std::uint64_t kRegisteredHash = 0x5A11000000000002ULL;
inline constexpr std::uint64_t kNamedHash = 0x5A11000000000003ULL;
inline constexpr char kSchemaName[] = "aten::process_wide_probe";

}  // namespace process_wide_libraries

extern "C" {

// Defined in the writer library.  process_wide_write publishes a static
// kernel table, registers one kernel and one schema name.  The brand is
// built there, and its claim is won on the calling thread.
[[gnu::visibility("default")]] void process_wide_write() noexcept;
[[gnu::visibility("default")]] void* process_wide_claim_brand() noexcept;
[[gnu::visibility("default")]] void process_wide_release_brand(void* brand) noexcept;

// Defined in the reader library.
[[gnu::visibility("default")]] std::uint8_t process_wide_classify(std::uint64_t schema_hash) noexcept;
[[gnu::visibility("default")]] ::fixy::TextView process_wide_schema_name(std::uint64_t schema_hash) noexcept;
[[gnu::visibility("default")]] int process_wide_is_brand_usable() noexcept;
// Claims a second brand object on the calling thread.  The claim ends the
// process when a different thread holds a claim of the brand.
[[gnu::visibility("default")]] void process_wide_claim_a_second_brand() noexcept;

// Defined in the two libraries.  Null past the last object.
[[gnu::visibility("default")]] const void* process_wide_object_address(unsigned index) noexcept;

// Defined in the two libraries, for the objects of the calling thread.  The
// address is null past the last object.  The set writes each object and the
// ThreadLocalRef cell, and the value of index 3 is the value of that cell,
// which has no address.
[[gnu::visibility("default")]] const void* process_wide_thread_object_address(unsigned index) noexcept;
[[gnu::visibility("default")]] void process_wide_set_thread_objects(std::uint64_t value) noexcept;
[[gnu::visibility("default")]] std::uint64_t process_wide_thread_object_value(unsigned index) noexcept;

// Defined in the two libraries: the address of each control, null past the last.
[[gnu::visibility("default")]] const void* process_wide_control_address(unsigned index) noexcept;

// Defined in the two libraries.  The first writes the report of the fallback
// rows that the release of the kernel floor lacks, through the one cell of the
// process (report_kernel_fallbacks_once of foundation/os/KernelFloor.h).  The
// second opens the init door, which writes the report of the running kernel
// through the same cell.  dlsym of the test finds each one by its C name.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[dlsym-finds-entry]: dlsym finds each entry point of a test library by its C name")
[[gnu::visibility("default")]] void process_wide_report_floor_fallbacks() noexcept;
[[gnu::visibility("default")]] void process_wide_open_init_door() noexcept;

// Defined in the two libraries, for the allocator of the base
// (foundation/alloc/Root.h): the key of the address of the cell of the heap of
// the calling thread, 1 when the cell names the sentinel heap, the init of
// the root, 1 when the sentinel holds the chunk map of the host window and no
// own entry, the claim of a heap for the calling thread, and the entry of the
// heap of the calling thread (0 for the sentinel).
[[gnu::visibility("default")]] ::fixy::AddressKey process_wide_heap_cell_key() noexcept;
[[gnu::visibility("default")]] int process_wide_heap_is_sentinel() noexcept;
[[gnu::visibility("default")]] void process_wide_start_alloc_root() noexcept;
[[gnu::visibility("default")]] int process_wide_sentinel_holds_host_map() noexcept;
[[gnu::visibility("default")]] void process_wide_claim_heap() noexcept;
[[gnu::visibility("default")]] std::uint16_t process_wide_heap_id() noexcept;
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// Defined in the two libraries, for the dense slot of a thread
// (foundation/ThreadSlot.h): the slot of the calling thread, which the first
// call of the thread claims, and the fork epoch of the process
// (foundation/os/Fork.h).
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[dlsym-finds-slot]: dlsym finds the slot and fork entries of a test library by name")
[[gnu::visibility("default")]] std::uint32_t process_wide_thread_slot() noexcept;
[[gnu::visibility("default")]] std::uint64_t process_wide_fork_epoch() noexcept;
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

}  // extern "C"
