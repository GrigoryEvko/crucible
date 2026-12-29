#pragma once

// The opt-out region of the quarantine rule (misc/GUIDE.md section XXII, R7).
//
// CRUCIBLE_I_KNOW_WHAT_IM_DOING("CLASS[tag]: reason") opens a region, and
// CRUCIBLE_END_I_KNOW_WHAT_IM_DOING closes it.  A finding of a raw type, a raw
// call or a raw header inside a region is reported as opted-out and is not an
// error.  The reason starts with its class (ABI, C-HEADER, PROBE, ORACLE or
// MEASURE) and a tag of at most 32 bytes of lowercase words and hyphens, unique
// in the folder.  The rows of the kind region of utils/ledgers/quarantine.txt
// count the regions of each folder and key, and that count only decreases.
//
// The text names each kind of a borrow, a move, a linear value, a brand, a forged
// proof, a contract or shared state that the region covers, after the tag:
//
//     CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[spent-handle](moved-use): reason")
//
// The region covers no other kind of these, so a finding of one that the text does
// not name counts as outside of a region.  The ledger counts each named kind in its
// own row.  Two names have a comma and a space between them.  Correct the code before
// you name a kind.  The reason of a borrow kind says who holds the storage and until
// when.
//
// The build defines CRUCIBLE_QUARANTINE_ACTIVE when it loads the quarantine
// plugin (utils/tools/quarantine/Quarantine.cmake), and the macros then
// expand to the two pragmas of the plugin.  The plugin refuses each such
// pragma that these macros do not make.  With no plugin, the macros expand
// to nothing: a compile without the plugin knows no pragma quarantine, and
// GCC warns about an unknown pragma.

#if defined(CRUCIBLE_QUARANTINE_ACTIVE)
#define CRUCIBLE_QUARANTINE_PRAGMA_(text) _Pragma(#text)
#define CRUCIBLE_I_KNOW_WHAT_IM_DOING(reason) CRUCIBLE_QUARANTINE_PRAGMA_(quarantine I_KNOW_WHAT_IM_DOING(reason))
#define CRUCIBLE_END_I_KNOW_WHAT_IM_DOING CRUCIBLE_QUARANTINE_PRAGMA_(quarantine END_I_KNOW_WHAT_IM_DOING)
#else
#define CRUCIBLE_I_KNOW_WHAT_IM_DOING(reason)
#define CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
#endif
