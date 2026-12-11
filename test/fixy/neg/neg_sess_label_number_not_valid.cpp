// A label of the choice declares a number with the top bit set.  The top bit
// marks each label word, so the number has no word, and the gate refuses the
// choice (rule 8 of the section on branches and labels of
// fixy/session/Fold.h).

#include <fixy/session/Projection.h>

#include <cstdint>

namespace s = fixy::session;

namespace neg_sess_label_number_not_valid_types {
struct[[= ::foundation::reflect::stable_number{std::uint64_t{1} << 63}]] Huge {};
struct[[= ::foundation::reflect::stable_number{9}]] Shrink {};
}  // namespace neg_sess_label_number_not_valid_types

using namespace neg_sess_label_number_not_valid_types;

using Menu = s::Select<s::Send<s::Labelled<Huge, void>, s::End>, s::Send<s::Labelled<Shrink, void>, s::End>>;

int main() {
    s::ensure_choices_well_formed<Menu>();
    return 0;
}
