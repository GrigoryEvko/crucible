// The control of the check of the inline string instructions
// (test/shape/check_string_instructions.py).
//
// The function below holds one rep movsb in an asm statement, so its object
// holds the instruction in each build with a sanitizer.  Under
// AddressSanitizer GCC calls memcpy for each builtin copy, so no copy of the
// language gives the instruction there.  The check must find it, so it cannot
// pass with a search that finds nothing.

#include <foundation/Quarantine.h>

#include <cstddef>
#include <cstdint>

namespace crucible::shape {

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[string-instruction-control]: an asm statement with rep movsb is the control of the scan of the objects")

void copy_with_string_instruction(std::uint8_t* to, std::uint8_t const* from, std::size_t count) noexcept;

void copy_with_string_instruction(std::uint8_t* to, std::uint8_t const* from, std::size_t count) noexcept {
    asm volatile("rep movsb" : "+D"(to), "+S"(from), "+c"(count) : : "memory");
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

}  // namespace crucible::shape
