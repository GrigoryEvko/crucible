// Negative compile test.  This file must fail to compile.
//
// A row of a pin table gives the enumerator and its value.  The two fields are
// const and have no initializer, so a row that leaves out the value is an error.
// With an initializer on the field, the row would pin the value zero in silence.
//
// Expected diagnostic: the const field with no value, which names the field.

#include <foundation/reflect/EnumPins.h>

namespace neg_reflect_enum_value_pin_leaves_out_value_types {
enum class Phase : unsigned char {
    idle = 1
};
}  // namespace neg_reflect_enum_value_pin_leaves_out_value_types

int main() {
    using neg_reflect_enum_value_pin_leaves_out_value_types::Phase;
    constexpr ::foundation::reflect::enum_value_pin<Phase> row{.enumerator = Phase::idle};
    return static_cast<int>(row.value);
}
