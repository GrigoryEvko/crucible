// Tests of zeroize_range of foundation/core/Region.h, the kept clear of
// foundation/core/Zeroize.h over a View of bytes.
//
// A block of 4096 bytes with a pattern in each byte takes the clear of a
// window, for windows of each offset of a stride of 97 bytes and of counts
// that grow by a factor of three.  Each byte of the window then reads zero,
// and each byte outside it keeps its pattern, so the clear writes no byte past
// either end of the window.  An empty window writes nothing.  A View of
// std::byte over the block, and the run of a build of a FixedArray, take the
// same clear.  The end of a Box of a record that holds a secret clears its
// block before the block goes back, also when the record holds a sum.

#include <foundation/core/Region.h>

#include <foundation/AlignedBytes.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace core = ::foundation::core;

constexpr std::size_t kBlockBytes = 4096;

// The byte of the pattern at a position: a value from 1 to 251, so no byte of
// the pattern is zero.
[[nodiscard]] constexpr std::uint8_t pattern_at(std::size_t position) noexcept {
    return core::wrapping_narrow<std::uint8_t>(position % 251 + 1);
}

// A block of kBlockBytes bytes with the pattern.
[[nodiscard]] ::foundation::AlignedBytes<64> patterned_block() noexcept {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    ::foundation::AlignedBytes<64> block =
        ::foundation::mint_aligned_bytes_zeroed(alloc, ::foundation::alloc::BlockBytes<64>::constant<kBlockBytes>());
    std::size_t position = 0;
    for (std::uint8_t& byte : block.view()) {
        byte = pattern_at(position);
        ++position;
    }
    return block;
}

// 0 when each byte of the window reads zero and each other byte of the block
// keeps its pattern, and 1 otherwise.
[[nodiscard]] int check_block(core::View<std::uint8_t> whole, std::size_t offset, std::size_t count) noexcept {
    std::size_t position = 0;
    for (std::uint8_t const byte : whole) {
        bool const is_inside = position >= offset && position - offset < count;
        std::uint8_t const expected = is_inside ? std::uint8_t{0} : pattern_at(position);
        if (byte != expected) return 1;
        ++position;
    }
    return 0;
}

// The clear of a window of the View of unsigned char of the block, and of a
// window of its View of std::byte.
[[nodiscard]] int check_window(std::size_t offset, std::size_t count) noexcept {
    ::foundation::AlignedBytes block = patterned_block();
    core::zeroize_range(block.view().window(offset, count).expect("the window is in the block"));
    if (check_block(block.view(), offset, count) != 0) return 1;
    ::foundation::AlignedBytes other = patterned_block();
    core::zeroize_range(core::byte_view(other.view()).window(offset, count).expect("the window is in the block"));
    return check_block(other.view(), offset, count) != 0 ? 2 : 0;
}

// Complexity: about 43 offsets times 9 counts, each a block of 4096 bytes.
[[nodiscard]] int check_each_window() noexcept {
    for (std::size_t offset = 0; offset < kBlockBytes; offset += 97) {
        for (std::size_t count = 0; offset + count <= kBlockBytes; count = count * 3 + 1) {
            if (int const rc = check_window(offset, count); rc != 0) return rc;
        }
    }
    if (int const rc = check_window(kBlockBytes - 1, 1); rc != 0) return 10 + rc;
    if (int const rc = check_window(kBlockBytes, 0); rc != 0) return 20 + rc;
    return check_window(0, kBlockBytes) != 0 ? 30 : 0;
}

// The clear of the whole run of a build: each byte of the array reads zero.
[[nodiscard]] int check_build_run() noexcept {
    core::FixedArray<std::uint8_t, 64> const bytes = core::build_fixed_array<std::uint8_t, 64>([](auto run) noexcept {
        std::size_t position = 0;
        for (std::uint8_t& byte : run) {
            byte = pattern_at(position);
            ++position;
        }
        core::zeroize_range(std::move(run));
    });
    for (std::uint8_t const byte : bytes.view()) {
        if (byte != 0) return 40;
    }
    return 0;
}

// A record that holds a secret: the end of its Box clears its block before
// the block goes back (OwnerBlocks of foundation/core/Storage.h).  A read
// of a free block is no read that a test can make, so the test runs the clear
// on each end under the sanitizers, and the kept clear itself is the clear of
// zeroize_range above.  The test of the secret carriers in test/fixy reads the
// pages of a holder after its release.
struct[[= core::secret_payload{}]] SecretWords final {
    std::uint64_t first = 0;
    std::uint64_t second = 0;

    constexpr SecretWords(std::uint64_t left, std::uint64_t right) noexcept : first{left}, second{right} {}
    SecretWords(SecretWords const&) = delete("a secret has one holder");
    SecretWords& operator=(SecretWords const&) = delete("a secret has one holder");
    constexpr SecretWords(SecretWords&& other) noexcept : first{other.first}, second{other.second} { other.clear(); }
    SecretWords& operator=(SecretWords&&) = delete("the record is built once");
    constexpr ~SecretWords() { clear(); }

private:
    constexpr void clear() noexcept {
        core::zeroize_bytes(first);
        core::zeroize_bytes(second);
    }
};

[[nodiscard]] int check_secret_boxes() noexcept {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    std::uint64_t sum = 0;
    for (std::uint64_t round = 1; round <= 64; ++round) {
        core::Box<SecretWords> box = core::mint_box<SecretWords>(alloc, SecretWords{round, ~round});
        sum += box->first;
    }
    return core::HoldsSecret<SecretWords> && sum == 64 * 65 / 2 ? 0 : 50;
}

// A record that holds a secret and a sum.  The clear of its ended block writes over the tag
// of the sum, where no sum lives any more.
struct SecretWithChoice final {
    SecretWords words;
    core::Option<std::uint64_t> choice{};
};

[[nodiscard]] int check_secret_choices() noexcept {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    auto const record_at = [](std::size_t position) noexcept {
        std::uint64_t const word = position + 1;
        return SecretWithChoice{.words = SecretWords{word, ~word}, .choice = core::some(word)};
    };
    std::uint64_t sum = 0;
    auto const add_choice = [&sum](SecretWithChoice const& record) noexcept {
        sum += record.choice.match([](std::uint64_t word) noexcept { return word; },
                                   []() noexcept { return std::uint64_t{0}; });
    };
    for (std::size_t round = 0; round < 64; ++round) {
        core::Box<SecretWithChoice> const box = core::mint_box<SecretWithChoice>(alloc, record_at(round));
        add_choice(*box);
    }
    core::HeapArray<SecretWithChoice> const run = core::mint_heap_array_with<SecretWithChoice>(
        alloc, core::HeapCount<SecretWithChoice>::constant<9>(), record_at);
    for (SecretWithChoice const& record : run.view())
        add_choice(record);
    return core::HoldsSecret<SecretWithChoice> && sum == 64 * 65 / 2 + 9 * 10 / 2 ? 0 : 60;
}

}  // namespace

int main() {
    if (int const rc = check_each_window(); rc != 0) return rc;
    if (int const rc = check_secret_boxes(); rc != 0) return rc;
    if (int const rc = check_secret_choices(); rc != 0) return rc;
    return check_build_run();
}
