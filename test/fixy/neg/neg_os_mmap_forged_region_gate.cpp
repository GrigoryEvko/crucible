// The gate of mint_mmap reads the gate of the region door over the modifier
// list of the pack.  The read is a deduction of a member of a class that is
// not a template, and the return type of the member is the answer.  An
// executable map with no trusted_jit has the answer no.  This file states the
// answer yes in an explicit specialization of the member.  The language
// refuses it, because the specialization does not keep the return type of the
// template.  So no unit changes the answer of this member.

#include <fixy/os/Mmap.h>

#include <type_traits>

namespace eff = foundation::effects;

namespace {
using IoBlockCtx = eff::ExecCtx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;
}  // namespace

template <>
constexpr std::true_type
fixy::mmap::detail::region_gates_::region<IoBlockCtx, fixy::mmap::prot::Exec, fixy::mmap::share::Anonymous>(
    fixy::mmap::detail::region_modifiers<> /*list*/) noexcept {
    return {};
}

int main() { return 0; }
