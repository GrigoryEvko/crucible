// A file outside TypeFold.h writes an explicit specialization of the kept
// answer of a fold.  Each check of the bytes of a type trusts the kept record of
// the class: a forged record admits a class that holds an address or a secret.
// C++ has no orphan rule, so without the plugin this file compiles.  The rule
// specialization-home refuses each specialization of a template of the tree
// outside the file that defines it, in each build.

#include <foundation/core/ByteFacts.h>
#include <foundation/core/TypeFold.h>

struct HoldsAddress final {
    int* target = nullptr;
};

template <>
inline constexpr ::foundation::core::ByteFacts foundation::core::detail::kept_fact_v<
    ::foundation::core::detail::ByteFold<::foundation::core::ByteFacts>, HoldsAddress> = {};

int main() { return 0; }
