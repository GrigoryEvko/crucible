// Callers that take a try form of the base on their usual path and then work on what it gave.
//
// A try form asks the heap one time and gives a Result.  Such a call is rare, and it is still on the
// usual path of its caller.  GCC counts the code around a call of a cold function as cold too, so one
// mark cold on a try form moves its whole caller into the cold section and compiles it for size.
// test/shape/check_hot_sections.py reads the object of this unit, and it refuses a caller there.
//
// Each probe is [[gnu::used]] and [[gnu::noinline]], so the compiler emits it, and it is static, so
// its name stays in this unit.

#include <fixy/Core.h>

#include <foundation/core/BumpArena.h>
#include <foundation/core/ChunkQueue.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::shape {

// The family of the arena of a probe.
struct[[= ::foundation::brand::arena_family_brand{}]] ProbeFamily final {};

using ProbeArena = ::fixy::BumpArena<ProbeFamily>;
using ProbeQueue = ::fixy::ChunkQueue<256, std::uint64_t>;
using Words = ::fixy::View<std::uint64_t const>;
using ::foundation::effects::Alloc;

// The work behind a try form: a loop that the optimizer can make wide.
[[nodiscard]] static std::uint64_t sum_words(Words words) noexcept {
    std::uint64_t sum = 0;
    for (std::uint64_t const word : words)
        sum += word * 3 + 1;
    return sum;
}

[[gnu::used, gnu::noinline]] static std::uint64_t sum_behind_a_first_block(ProbeArena& arena, Alloc alloc,
                                                                           Words words) noexcept {
    if (arena.try_take_block(alloc).is_err()) return 0;
    return sum_words(words);
}

[[gnu::used, gnu::noinline]] static std::uint64_t sum_behind_added_chunks(ProbeQueue& queue, Alloc alloc,
                                                                          Words words) noexcept {
    queue.append_chunk(alloc);
    if (queue.try_append_chunk(alloc).is_err()) return 0;
    return sum_words(words);
}

[[gnu::used, gnu::noinline]] static std::uint64_t sum_behind_an_appended_row(ProbeQueue& queue, Alloc alloc,
                                                                             Words words) noexcept {
    if (queue.try_append(alloc, std::uint64_t{7}).is_err()) return 0;
    return sum_words(words);
}

[[gnu::used, gnu::noinline]] static std::uint64_t sum_behind_a_cut(ProbeQueue& queue, Alloc alloc,
                                                                   Words words) noexcept {
    CRUCIBLE_LET_ELSE(blocks, queue.try_take_front_blocks(alloc, queue.first() + queue.size() / 2), 0);
    return std::move(blocks).cut().size() + sum_words(words);
}

[[gnu::used, gnu::noinline]] static std::uint64_t sum_behind_refusable_arrays(Alloc alloc, ::fixy::MaskedCount count,
                                                                              Words words) noexcept {
    CRUCIBLE_LET_ELSE(masked, ::fixy::try_mint_masked_array<std::uint64_t>(alloc, count), 0);
    CRUCIBLE_LET_ELSE(columns,
                      ::fixy::try_mint_heap_columns_in_runs<64>(
                          alloc, ::fixy::ElementCount{words.size()}, [](std::size_t /*end*/) noexcept {},
                          [](std::size_t position) noexcept { return std::uint64_t{position}; }),
                      0);
    return masked.size() + columns.size() + sum_words(words);
}

}  // namespace crucible::shape
