#pragma once

// The marks of a keyed owner and of a loan key.  Frame.h defines LoanKey (the
// loan key, the dispatch brand), and the class states loan_key_mark and the
// annotation loan_key_class_ of foundation/Linear.h, whose trait
// is_loan_key_class names a key.  The borrow types refuse a key as their
// element through that trait: Ref and Box of foundation/core/Ref.h, View and
// ViewMut of foundation/core/Region.h, and RefMut of foundation/core/Frame.h.
// The header includes only the read of an annotation and <meta>, so the parts
// of a class (foundation/core/TypeParts.h) read the marks with no include of
// Frame.h.

#include <foundation/reflect/Annotation.h>

#include <meta>

namespace foundation::core {

// The mark of a loan key and of a keyed owner.  The kind loan-key-static of
// the rule process-wide-state (utils/tools/quarantine/declaration.cpp, the
// loan-key statics) refuses an object of static or thread storage duration
// that reaches a class with the mark, because a body with no capture reaches
// such an object and the gate does not see it.  A class template whose
// instances are keyed only for some arguments writes loan_key_mark_when.
struct loan_key_mark final {};
struct no_loan_key_mark final {};

template <bool IsKeyed>
inline constexpr auto loan_key_mark_when = no_loan_key_mark{};

template <>
inline constexpr auto loan_key_mark_when<true> = loan_key_mark{};

}  // namespace foundation::core
