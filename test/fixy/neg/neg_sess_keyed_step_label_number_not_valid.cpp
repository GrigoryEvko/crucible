// A keyed step outside a choice reads the label word of its key when it
// moves its message.  The label declares two numbers, so it has no word, and
// the read stops with a refusal that names rule 8 of the section on branches
// and labels of fixy/session/Fold.h.

#include <fixy/session/Projection.h>

namespace s = fixy::session;

namespace neg_sess_keyed_step_label_number_not_valid_types {
struct[[= ::foundation::reflect::stable_number{3}]][[= ::foundation::reflect::stable_number{4}]] Twice {};
}  // namespace neg_sess_keyed_step_label_number_not_valid_types

using namespace neg_sess_keyed_step_label_number_not_valid_types;

using Step = s::Send<s::Labelled<Twice, int>, s::End>;

int main() {
    constexpr s::LabelWord word = s::step_wire_word_v<Step>;
    return static_cast<int>(word == s::LabelWord{});
}
