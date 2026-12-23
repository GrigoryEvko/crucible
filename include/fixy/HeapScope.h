#pragma once

// The heap scope of foundation/heap/HeapScope.h in namespace fixy: many small
// objects that one thread makes and ends inside one call.  That header tells when to
// use it.  Each line is a using-declaration of the one entity, as in fixy/Core.h.
//
//   mint_heap_scope(alloc, body)            calls body with the scope
//   mint_box<T>(scope.place(), arguments...)
//                                           a LocalBox<T, Brand>, with mint_box of
//                                           fixy/Core.h
//
// The family stays out of fixy/Core.h, because few units open a scope, and its
// header reads the state of a heap (foundation/alloc/HeapState.h).  So only those
// units parse the two headers.

#include <foundation/heap/HeapScope.h>

namespace fixy {

using ::foundation::heap::HeapPlace;
using ::foundation::heap::HeapScope;
using ::foundation::heap::LocalBox;
using ::foundation::heap::mint_heap_scope;

}  // namespace fixy
