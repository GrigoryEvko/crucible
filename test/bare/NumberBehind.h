#pragma once

// The reader of a number in a text of the kernel, for the programs of test/bare/.

#include <fixy/Core.h>
#include <foundation/core/Algorithms.h>
#include <foundation/core/Parse.h>

#include <cstddef>
#include <cstdint>

namespace crucible::test::bare {

// The number behind a key, such as the 48 of the line "VmPTE:  48 kB".  A text with no such number ends the program.
// Complexity: O(n * m) in the text and the key.
[[nodiscard]] inline std::uint64_t number_behind(::fixy::TextView text, ::fixy::TextView key) noexcept {
    for (std::size_t position = 0; position < text.size(); ++position) {
        if (!::foundation::core::starts_with(text.suffix_after(position), key)) continue;
        ::fixy::TextView rest = text.suffix_after(position + key.size());
        while (rest.size() > 0 && (*rest.begin() == ' ' || *rest.begin() == '\t'))
            rest = rest.suffix_after(1);
        std::size_t digits = 0;
        while (digits < rest.size() && *rest.suffix_after(digits).begin() >= '0'
               && *rest.suffix_after(digits).begin() <= '9')
            ++digits;
        return ::foundation::core::parse<std::uint64_t>(rest.prefix_up_to(digits))
            .expect("the key has a number behind it");
    }
    ::fixy::fatal("the text of the kernel does not hold the key {}", key);
}

}  // namespace crucible::test::bare
