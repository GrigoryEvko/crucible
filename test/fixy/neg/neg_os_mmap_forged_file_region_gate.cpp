// The gate of the map of a file reads the gate of the region door over the
// modifier list of the pack.  The read is a deduction of a member of a class
// that is not a template, and the return type of the member is the answer.  A
// handle with only the write right has the answer no, because a map reads the
// file.  This file states the answer yes in an explicit specialization of the
// member.  The language refuses it, because the specialization does not keep
// the return type of the template.  So no unit changes the answer of this member.

#include <fixy/os/Fs.h>
#include <fixy/os/Mmap.h>

#include <type_traits>

namespace eff = foundation::effects;

namespace {
using IoBlockCtx = eff::ExecCtx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;
using Faults = fixy::atom::mmap::faults_on_truncate;
}  // namespace

template <>
constexpr std::true_type
fixy::mmap::detail::region_gates_::file_region<IoBlockCtx, fixy::mmap::prot::ReadOnly, fixy::mmap::share::Shared,
                                               fixy::os::kind::File, fixy::os::RightSet::write>(
    fixy::mmap::detail::region_modifiers<Faults> /*list*/) noexcept {
    return {};
}

int main() { return 0; }
