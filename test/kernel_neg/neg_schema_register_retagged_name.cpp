// Negative-compile test. This file must fail to compile.
//
// A Sanitized name comes only from sanitize_schema_name, the one validator of
// a schema name from outside the process.  A retag of a FromUser name to
// Sanitized records a check that no code ran.  An External name takes no
// retag at all, so this fixture takes a name of a user.  It retags the name
// and registers it through register_schema_name.  On the old table the
// retagged name registered, so bytes that no check read became a name that
// each reader trusts.
//
// Expected diagnostic: no register_schema_name takes the retagged name,
// because it does not satisfy SchemaNameSource.

#include <crucible/SchemaTable.h>
#include <fixy/Tagged.h>
#include <fixy/Tags.h>

namespace crucible {

[[maybe_unused]] static SchemaRegistration
register_trace_name(VigilFgCtx const& fg, ::foundation::effects::Alloc allocation,
                    ::fixy::Tagged<::fixy::TextView, ::fixy::tags::source::FromUser> const& name) {
    auto const laundered =
        ::fixy::Tagged<::fixy::TextView, ::fixy::tags::source::FromUser>{name}.retag<::fixy::tags::source::Sanitized>();
    return register_schema_name(fg, allocation, laundered);
}

}  // namespace crucible

int main() { return 0; }
