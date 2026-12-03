// The shared part of the quarantine plugin of GCC: the files of the source
// root, the places, the findings, the rule table and the state of one unit.
// Each source of the plugin includes this header first.
//
// Sources
//     Quarantine.cmake builds crucible_quarantine.so from these sources.  Each
//     rule family of the plugin has one source:
//         plugin.cpp       the arguments, the hooks of the unit and the report
//         rule_table.cpp   the reader of the rule table and of the list of
//                          the headers that cannot compile alone, on rows.h
//         regions.cpp      the opt-out regions and their two pragmas
//         library.cpp      the library entities and the admitted list
//         owner.cpp        the family owner: each named reference of the code,
//                          the names that the front end folds (the folded
//                          names), the rule owners and the claims of the
//                          rule syscalls
//         declaration.cpp  the family declaration property: the walk of the
//                          namespaces, the classes and the templates
//         expression.cpp   the family expression shape: the walk of a body
//         include.cpp      the family include closure: the include rules, the
//                          door units, the seals, the heavy headers, the names
//                          of a higher root and the provenance of each place
//         unit.cpp         the family unit fact: the contract semantic of the
//                          unit and the optimize options of each function
//         home.cpp         the family home: where a definition or a
//                          specialization of an entity stands
//         specialization.cpp
//                          the family specialization home: the home of each
//                          template of the tree, and its open mark
//         namespace.cpp    the family base namespace: each declaration of a
//                          namespace of the base outside the base
//         body.cpp        the family library code: the code of a library in
//                          each function that the unit compiles, from an RTL
//                          pass
//         linear.cpp       the family linear: the paths of a body and the
//                          linear values on them, for the rule must-consume,
//                          and the shapes of the linear and the branded
//                          types, for the six rules of the shapes
//         gate.cpp         the family door gate: each public function
//                          template of the base that calls a body of its
//                          caller, for the kind ungated-body of the rule
//                          must-consume
//         contract.cpp     the contract rule
//         fresh_brand.cpp  the family fresh brand: the template parameters of a
//                          mint whose default is a closure, for the rule
//                          fresh-brand
//         binding.cpp      the family binding hook: each call of the hook
//                          of a structured binding, for the rule
//                          binding-hook
//         borrow.cpp       the family borrow match: each write of an arm of
//                          a borrow match to the sum that the match reads,
//                          for the rule borrow-match
//         route.cpp        the family borrow route: how a borrow of one type
//                          reaches an object of another type
//         live.cpp         the family live borrow: each use of a borrow after
//                          an event that can end its object, for the kind
//                          stale-borrow of the rule view-escape
//
// Rule table
//     utils/rule-table.txt gives the layers of the base, the headers that
//     each layer can include, the door of each system header, the admitted
//     entities of the standard library, the quarantined directories, the
//     enforce mode of each path and the files of the language.  Its head
//     comment gives the rows, and utils/assay/core/ruletable.py reads the
//     same rows in Python.  The plugin takes the table as rules=PATH.
//
// Files
//     Each file has one class, from its real path:
//         base          a file that a layer row of the table holds
//         quarantined   a file that a quarantine row of the table holds
//         unclassified  a file under the source root or in the build
//                       directory that no row holds
//         exempt        a file that a host row or a kernel row holds: a host
//                       build tool that links a foreign API, or kernel C
//                       that a different compiler compiles.  The quarantine
//                       rule does not apply to it, and its row gives the
//                       reason
//         outside       a system header, a file outside the source root, or
//                       a scratch buffer
//     The longest path of a layer row, a quarantine row, a host row or a
//     kernel row decides.  The plugin gives an error for each unclassified
//     file that a unit reads.
//     The contract rule and the opt-out regions apply to each file under the
//     source root and in the build directory.  The quarantine rule applies to
//     a quarantined file only.  Its rule of the library names also applies to
//     a base file of the language, and to each other base file in its
//     sentinel unit (the base kinds).
//     The plugin takes the build directory as build=PATH.  A file that the
//     build writes there, such as a generated header or a unit that xxd
//     writes, has the path kBuildPrefix and its path inside the build
//     directory, such as @build/test/layer/walk_headers/walk_headers.h.  So a
//     generated file has the same name in each build directory, also in one
//     outside the source root, and a quarantine row with that prefix holds it.
//     The real path decides the class, and the system flag of a line map
//     does not: a file under the root that -isystem or #pragma GCC
//     system_header marks is not a library file (in_library_file_at).  A file
//     under the root holds no #line directive, no line marker and no #pragma
//     GCC system_header, because each one changes the file, the line or the
//     system flag of the code after it (include.cpp, the provenance).
//
// Rules and kinds
//     Each finding has a rule and a kind.  The registry utils/registry.txt
//     gives each rule of the engine plugin with its kinds, and the part kinds
//     of the rule registry compares those kinds with the table kRuleKinds
//     below.
//     The rule quarantine:
//     std-entity            a named reference to a declaration in namespace std.
//                           A typedef or an alias template of namespace std that
//                           the type of a declaration names is one too, such as
//                           std::size_t
//     replace-pending:ENTRY a use that the admit row of ENTRY admits, when the
//                           row has `until FAMILY`, such as std::bit_cast.  Each
//                           such row has a kind of its own, so the ratchet holds
//                           the uses of each entry in each file and a new use of
//                           one entry cannot pass behind a removed use of another
//     std-object            a variable, data member, parameter or return type whose
//                           type holds a class or an enumeration of the standard
//                           library, also through a typedef of fixy, such as
//                           std::memory_order
//     c-library-object      the same, for a struct, union or enumeration in the
//                           global namespace of a library header: a header
//                           outside the source root, such as a C header or the
//                           header of a third-party library that -I names
//     raw-pointer-object    a variable, data member, parameter or return type of
//                           type T*
//     raw-function-pointer  the same, for a pointer to a function or to a member
//     c-array-object        a variable or data member of type T[N], and a
//                           variable, data member, parameter or return type of
//                           a reference to T[N]
//     long-double           a variable, data member, parameter or return type
//                           of long double, also through a pointer, a
//                           reference or an array, and an expression of type
//                           long double, such as a literal with the suffix L
//                           or a cast.  The entity of an expression is "long
//                           double".  A long double has 64 bits of significand
//                           on x86_64 and 113 on aarch64, so one computation
//                           gives two results on the two targets.  The base
//                           refuses it in Float, in Formattable and in the
//                           Protocol family
//     raw-new-delete        a new-expression or a delete-expression, and a
//                           declaration of an allocation function that is not
//                           deleted, such as a replacement of operator new
//     c-library-call        a use of a function or a variable in the global
//                           namespace of a library header, such as memcpy or
//                           optind, and a call of a builtin that has a function
//                           of the C library behind it, such as
//                           __builtin_memcpy.  A use of a foreign symbol of the
//                           tree is one too: a function or a variable that a
//                           file of the root declares with an asm label or the
//                           attribute weakref, or with C language linkage when
//                           the unit does not define it
//     foreign-symbol        the declaration of such a foreign symbol in a
//                           quarantined file, such as extern "C" void abort()
//                           or a function with __asm__("memcpy")
//     compiler-builtin      a call of each other builtin of GCC that the source
//                           spells, such as __builtin_trap or __atomic_load_n,
//                           __builtin_bit_cast and va_arg
//     inline-asm            an asm statement, and a variable in a register
//                           that an asm label names
//     assert-expansion      an expansion of the macro assert of a system header.
//                           libcpp reports the expansion, so the finding is the
//                           same with and without NDEBUG.  A token that the
//                           definition of assert spells, such as __assert_fail
//                           or __builtin_FILE, is no finding of its own
//     layer-header          an include of a header outside the root that the
//                           allow rows do not give the layer of the base file
//     door-header           an include of a door header by a file that is not
//                           its door
//     upward-include        an include of a header of a higher layer, or of a
//                           file outside the base, by a base file
//     base-std-entity       a std-entity in a base file that is no file of the
//                           language, in its sentinel unit (the base kinds)
//     base-std-object       the same, for a std-object
//     base-c-library-object the same, for a c-library-object
//     base-c-library-call   the same, for a c-library-call
//     forged-tag            a copy of bytes into a type that holds the tag of a
//                           sum, a class with the annotation
//                           foundation::core::closed_tag: a call of a function
//                           whose admit row has plain-result, a
//                           __builtin_bit_cast, a memcpy, memmove, mempcpy or
//                           memset onto such a type from a different type, a
//                           conversion of a pointer to such a type into a
//                           pointer to bytes or to void that can write (the
//                           byte views), and a member of such a type of a
//                           union with a second member of bytes.  It is an
//                           error in each file under the root and in each
//                           mode (the closed tags of library.cpp)
//     enum-cast             a cast of a number, a bool or a value of another
//                           enumeration into an enumeration with enumerators,
//                           in a quarantined file: a static_cast, a functional
//                           cast, a braced cast, a cast of C and the braced
//                           initializer of a declaration, and an empty brace
//                           E{} whose 0 names no enumerator.  Such a cast can
//                           make a value that names no enumerator.  An
//                           enumeration with the mark open_values takes each
//                           value.  fixy::enum_from and fixy::enum_from_field
//                           are the doors (the casts into an enumeration of
//                           expression.cpp)
//     raw-size-arithmetic   a sum or a product of an unsigned type of 64
//                           bits with no constant operand, as the size
//                           argument of a door of a size-door row or as the
//                           index of a subscript of a class of a base file,
//                           in a quarantined file.  The argument can pass
//                           through conversions and one const local.  A sum
//                           or a product that wraps gives a wrong size or a
//                           wrong index with no report.  The entity is the
//                           door and the operator (the raw sizes of
//                           expression.cpp)
//     opted-out           a finding of each kind of each rule, inside a region
//                           that CRUCIBLE_I_KNOW_WHAT_IM_DOING("CLASS: reason")
//                           opens.  Its entity is the kind and the entity of the
//                           finding inside the region
//     region                no finding: each region of a file under the root,
//                           with its reason, so that the ledger of the rule
//                           counts the regions of each file and reason
//     The rule contract-specifier:
//     contract-specifier    a `pre` or a `post` contract specifier (in each file
//                           under the root and in each mode)
//     The rule binding-hook (binding.cpp, in each mode):
//     binding-hook          a call of the hook of a structured binding outside
//                           the initializer of a name of a binding
//     The rule borrow-match (borrow.cpp, in each mode):
//     borrow-match          an assignment, a move or a mutating call, in an arm
//                           of a borrow match, of the sum that the match reads
//     The rule detsafe-ledger (the seal rows, include.cpp):
//     sealed-include        an #include of a file under a sealed PREFIX by a
//                           file of the include closure of its seal ROOT
//     sealed-name           a declaration of the namespace of a sealed PREFIX
//                           in a file of that closure, or a reference to a
//                           declaration of that namespace that such a file
//                           spells
//     The rule heavy-include (the heavy and light rows, include.cpp):
//     heavy-include         an include of a header with a heavy row by a file
//                           under include/
//     unmeasured-header     an include of a header outside the root that no
//                           heavy row and no light row gives, by such a file
//     The rule layer-boundary (include.cpp):
//     upward-name           a declaration of the namespace of a higher project
//                           root in a base file, or a reference to such a
//                           declaration that a base file spells
//     The rule door-unit (include.cpp, the door units):
//     header-door           an include of a door header by its owner, when the
//                           owner is no source file
//     mixed-headers         the include that adds the second family of system
//                           headers to a door file: the Linux UAPI headers and
//                           the headers of the C library
//     The rule contract-semantic (unit.cpp, in each mode):
//     contract-semantic     a unit whose contract semantic is not ignore and
//                           whose command line defines
//                           CRUCIBLE_CONTRACT_SEMANTIC_IGNORE, or the reverse
//     The rule fast-math-override (unit.cpp, in each mode):
//     fast-math-override    a function of a file under the root whose optimize
//                           attribute or GCC optimize pragma turns on a
//                           fast-math option that the command line does not
//                           turn on
//     The rules of the families declaration property (declaration.cpp, the
//     family) and expression shape (expression.cpp) read each quarantined
//     file, and a base file in its sentinel unit (the sentinel).  A finding of
//     such a rule is an error only in the mode error, no opt-out region covers
//     it, and the module of its rule judges it against the ledger of the rule
//     (is_family_kind).  A record is no finding (is_record_kind).
//     The rule mint:
//     mint                  no finding: one record of each mint, with its facts,
//                           for the HS14 floor and the inventory of the mints
//     mint-alias            no finding: one record of each alias of a class
//                           with a member mint in a file of include/, for the
//                           count of the fixtures of the mint
//     mint-not-nodiscard    a mint with no [[nodiscard]]
//     mint-not-noexcept     a mint with no noexcept
//     mint-unconstrained    a mint template with no constraint
//     mint-unfit-context    a mint that takes a context first, and no constraint
//                           of which names that context
//     The rule permission-storage:
//     permission-member     a data member whose type names a Permission, with no
//                           [[no_unique_address]]
//     static-permission     a static data member whose type names a Permission
//     The rule escape-doors:
//     bare-door             a public function that returns a reference or a raw
//                           pointer, and is no accessor, no mint and no hatch
//     hatch                 such a function that is a hatch, such as into_raw
//     public-member         a public data member on the surface of a class
//                           that guards its storage
//     unread-surface        a public base or a using-declaration whose members
//                           the rule cannot read
//     The rule stub-discipline:
//     marker-without-stub   a file with an honesty marker and no deprecation
//                           CRUCIBLE_STUB, at its first marker
//     stub-without-marker   a file with a deprecation CRUCIBLE_STUB and no
//                           honesty marker, at its first deprecation
//     The rule process-wide-state:
//     unmarked-static       an object with static or thread storage duration
//                           that can change, with no CRUCIBLE_PROCESS_WIDE
//     marker-in-template    a marked object of a template
//     marker-internal-linkage
//                           a marked object with internal linkage
//     marker-not-inline     a marked object whose variable or function is not
//                           inline
//     marker-without-object a marked declaration that holds no such object
//     thread-bound-static   an object with static storage duration whose type
//                           holds a class that states thread_bound{}
//                           (declaration.cpp, the thread-bound statics)
//     loan-key-static       an object with static or thread storage duration
//                           whose type reaches a loan key or a keyed owner
//                           through a path that is not const (declaration.cpp,
//                           the loan-key statics), or an owner of the base
//                           with an end, outside the base and with no marker
//                           CRUCIBLE_PROCESS_WIDE (the owner statics)
//     The rule lifetime-twin:
//     missing-twin          a parameter that CRUCIBLE_LIFETIMEBOUND marks, with
//                           no deleted overload that refuses a temporary there
//     missing-mark          a parameter by a const reference that a return
//                           borrows, with no mark and no overload that takes a
//                           temporary there (declaration.cpp, the borrowed
//                           parameters)
//     unmarked-store        a parameter with no mark whose borrow the body of a
//                           function stores in the object of a different
//                           parameter or of this, when a caller can lack the
//                           body (live.cpp, the stores of a borrow)
//     mark-mismatch         a parameter that the mark marks on one declaration of
//                           a function and not on its definition (declaration.cpp,
//                           the rule lifetime-twin)
//     The rule view-escape (escape.cpp, the finding, in each mode):
//     escaped-borrow        a return of a borrow of a local, of a parameter by
//                           value or of a temporary
//     stored-borrow         a store of such a borrow into an object that
//                           outlives the frame: the object of a parameter by
//                           reference, a member of the object of a member
//                           function, or an object of static or thread
//                           storage (the stores)
//     static-borrow         an object of static or thread storage whose type
//                           holds a borrow type of the base with a brand other
//                           than StaticStorageBrand, unless the object is
//                           const and its constant initializer holds only
//                           addresses of objects of static storage (the
//                           statics)
//     stale-borrow          a use of a name that holds a borrow, after an event
//                           that can end the borrowed object: a move, an
//                           assignment, a call or the end of a scope
//                           (live.cpp)
//     two-names             a call whose two arguments name one object of a
//                           linear class or of a unique borrow class, and one
//                           of them can write or move it (live.cpp)
//     number-borrow         a borrow class that names no object: it states
//                           refers{}, refers_unique{} or refers_deep{}, holds
//                           no pointer, and states no refers_by_number{}
//                           (route.cpp, the numbers)
//     moved-use             a use of an object after an event that can leave it
//                           moved from, on a route that the rule use-after-move
//                           does not see: a call whose body moves the object,
//                           a closure that moves a capture, a second name, and
//                           a try_ door by value (live.cpp, the moves)
//     The rule proof-routes (expression.cpp, the proof routes):
//     union                 a union definition
//     pointer-cast          a cast to a pointer or a reference to a proof type
//     allocator             an allocator of the library of a proof type
//     function-specialization
//                           an explicit specialization of a function template
//     member-pointer-specialization
//                           an explicit specialization whose template arguments
//                           hold a pointer to a member
//     friend-template-specialization
//                           a specialization of a class template that a class
//                           of include/ befriends, outside the file that
//                           defines the template
//     explicit-instantiation
//                           an explicit instantiation directive
//     raw-allocation        a call of operator new, malloc, calloc, realloc or
//                           aligned_alloc with the sizeof of a proof type in its
//                           arguments
//     synchronized-friend   a friend function or friend function template of a
//                           class that states synchronized{}, or a friend class
//                           of it that can reach it, which the door check of
//                           foundation/Transfer.h cannot read
//     niche-access          a body outside a class that states its niche, with
//                           no niche key, that writes a field of the class or
//                           calls a constructor or a writing member of it that
//                           is not public (niche.cpp), which the check of the
//                           statement of foundation/core/Choice.h cannot read
//     downcast              a cast in a quarantined file that makes a pointer
//                           or a reference to a class from a pointer or a
//                           reference to one of its base classes, or a
//                           pointer to a member of a base class from a
//                           pointer to a member of a derived class, which a
//                           capture gate of the base cannot read
//     The rule witness-roster:
//     unrostered-witness    a class of a base file with a door shape and no
//                           witness row of the rule table
//     The rule padded-list:
//     padded-alias          an alias with a type that holds a fixed list of
//                           more elements than the argument
//                           padded-list-limit, and the element type has a
//                           padding bit.  The entity ends with the count and
//                           the padding bits of the list
//     padded-member         the same, for a variable or a data member
//     padded-return         the same, for the return type of a function
//     padded-parameter      the same, for a parameter that a function takes by
//                           value
//     The rule refined-pre-subsumption (expression.cpp, the refined parameters):
//     retest                a precondition that tests again the predicate of a
//                           refined parameter
//     The rule syscalls (expression.cpp, the grants):
//     not-granted           a system call that the grant file issues and that
//                           its grant alias does not name
//     not-issued            a system call that the grant alias names and that
//                           the grant file does not issue
//     wrong-helper          a helper NAME_sys whose syscall() number is not
//                           SYS_NAME
//     unread-grant          a grant file whose alias, enumeration, grants or
//                           calls the plugin cannot read
//     compared              no finding: the unit compared the two sets
//     The rule home of the family home (home.cpp, the sites) reads where a
//     definition or a specialization stands.  A finding of the rule is an
//     error only in the mode error, no opt-out region covers it, and the
//     module of the rule judges it against the ledger of the rule
//     (is_family_kind).  The class of a home row selects the sites and the
//     kinds of its entity (home.cpp, the classes):
//     outside-home          a specialization of a template of a trait row, or
//                           a declaration of a namespace of a trait row,
//                           outside its home
//     federation-outside-home
//                           a definition or a specialization of the entity of
//                           a federation row, or a definition of a part of it,
//                           outside the paths of its row
//     owner-outside-home    a definition or a specialization of a class of an
//                           owner row outside the paths of its row
//     combine-outside-home  the definition of the function of a combine row
//                           outside the paths of its row
//     second-body           a function named combine_ids outside the scope of
//                           a combine row, or a function or a lambda with the
//                           body of combine_ids
//     derived-name          a declaration with a name that holds combine_ids
//                           and more
//     away-from-arguments   a specialization of the template of a split row
//                           that is not in the file that defines each of its
//                           arguments, and not in a path of its row
//     open-read             a gate that reads a template that a unit can
//                           specialize
//     at-home               no finding: one site that a path of a home row
//                           admits, so that the module of the rule finds a
//                           home row with no site
//     The rules of the family owner (owner.cpp, the owner rows, the claims and
//     the names of the source) read where the code uses an entity.  A finding
//     of such a rule is an error only in the mode error, no opt-out region
//     covers it, and the module of its rule judges it against the ledger of
//     the rule (is_family_kind).  The rule owners:
//     lifetime-start        a use of an entity of an owner row of the kind
//                           outside the sites of the row
//     door-use              a name, a friend or a declared type of the owner
//                           of the init door or of the background door
//     testing-use           a name, a friend or a declared type of the testing
//                           door
//     detail-use            a name of a detail namespace of a layer, and code
//                           in such a namespace, outside the files of the layer
//     unchecked-use         a use of access_context::unchecked
//     access-alias          a using-declaration, an alias or a typedef of the
//                           class of access_context
//     access-reflection     a reflection of that class or of a namespace that
//                           holds it
//     member-splice         a splice that names a member of an object, or the
//                           address of a member
//     open-static-member    a writable private or protected static data
//                           member of a class of include/
//     walked-return         a function that uses unchecked and returns a member
//                           of a class that a walk found
//     The rule syscalls also has (owner.cpp, the claims and the denied calls):
//     raw-syscall           a call of a system call of a syscall row, or a call
//                           of syscall() with the number of a macro SYS_NAME,
//                           in a file of the claim trees
//     outside-door          a use of an entity of an owner row of the kind
//                           outside the sites of the row
//     denied-syscall        a raw call of a system call that a deny row names
//     The rule must-consume of the family linear (linear.cpp, the kinds):
//     unconsumed            a linear object that leaves its scope at an exit,
//                           and no path to that exit consumes it
//     unconsumed-on-path    a linear object that leaves its scope at an exit,
//                           and only some paths to that exit consume it
//     double-consume        a consume of a linear object that a path consumed
//     use-after-consume     a use of a linear object that a path consumed, as
//                           the object of a member or by a reference
//     assign-over-live      an assignment to a linear object that holds a value
//                           that a path did not consume
//     self-move             a move assignment of an object from itself: the
//                           target and the source name one object.  It is an
//                           error in each mode (is_each_mode_kind)
//     discarded-temporary   a linear temporary that the code discards
//     unanalyzed            a function with a goto or a label
//     door                  no finding: one record of each linear-door row of
//                           the rule table that a unit read, for the module of
//                           the rule, which refuses a row with no record
//     option-unconsumed, option-discarded
//                           a linear sum, such as an Option of a linear
//                           payload, that can end with its payload, and a
//                           temporary of one that the code discards (the sums
//                           of linear.cpp)
//     option-known-full, option-known-empty
//                           a door that needs an empty sum on a sum that each
//                           path shows full, and a door that needs a full sum
//                           on a sum that each path shows empty (the sums of
//                           linear.cpp)
//     option-static         an object of static or thread storage duration
//                           whose type is or holds a linear sum by value (the
//                           sum holders of linear.cpp)
//     static-linear         an object of static or thread storage duration
//                           whose type is or holds a linear value by value and
//                           holds no linear sum, such as a token (the sum
//                           holders of linear.cpp).  Each finding of the five
//                           option kinds and of static-linear is an error in
//                           each mode (is_each_mode_kind)
//     borrow-move-out       a function that moves a linear value out of a
//                           parameter that its caller lends, a reference that
//                           is not const or the object of a plain member
//                           function, and leaves it spent at an exit (the
//                           lent parameters of linear.cpp), and a move of a
//                           linear value out of a place that no frame of the
//                           function owns, such as a reference that a function
//                           gives back or a Ref (the moves through a borrow of
//                           linear.cpp)
//     closure-move-out      a call of a closure whose call operator moves a
//                           linear capture out, outside a once door, so a
//                           second call gives a second value (the closures that
//                           move a capture of linear.cpp)
//     capture-unconsumed    a closure that a call owns, as the once door owns
//                           it, and whose call operator leaves a linear
//                           capture by value live on a path, so the end of
//                           the closure drops it (the closures that a call
//                           owns of linear.cpp)
//     ungated-body          a public function template of the base that calls
//                           a body of its caller, gives it to a function that
//                           calls it, or tests its invocation, and whose
//                           constraints state no gate HoldsNoLinearValue of
//                           include/foundation/Linear.h for it (gate.cpp).
//                           The count ledger counts its lines for each file
//                           (is_file_keyed_kind)
//     The other rules of the family linear (linear.cpp, the shapes):
//     pinned-holder         linear-containment: a class that cannot move,
//                           holds a linear part and has no door at the end of
//                           its scope, where the end of the scope of a linear
//                           part is no door either
//     copyable-holder       linear-containment: a class that holds a linear
//                           part and has a user-provided copy
//     library-holder        linear-containment: a declaration whose type holds
//                           a class of the library with a linear argument
//     reference-capture     linear-capture: a capture by reference of a
//                           linear object that is no loan key, other than a
//                           capture by const reference of a class with no door
//                           that consumes a const object
//     untracked-assignment  drop-door: an assignment over a linear object that
//                           is no tracked local, which drops its old value
//     destroy               drop-door: a delete-expression or a destructor
//                           call of a linear object outside a door
//     sealed-union          linear-forge: a union that holds a sealed type
//     unsealed-lifetime     linear-forge: a linear class that the checked
//                           lifetime start admits
//     escaped-return, escaped-member, escaped-static, escaped-container,
//     escaped-function-pointer, escaped-alias
//                           brand-escape: a fresh brand that leaves its scope
//     scope-static, scope-return
//                           brand-escape: a value of a scope brand that
//                           outlives the call of its mint (the scope brands of
//                           linear.cpp).  Each finding of the two kinds is an
//                           error in each mode (is_each_mode_kind)
//     arena-member          brand-escape: a member arena tag that does not name
//                           exactly one member of the class that nests it
//     epoch-member, epoch-static
//                           brand-escape: an epoch brand in a member of a class
//                           that does not state the brand, and in an object of
//                           static or thread storage duration (the arena brands
//                           of linear.cpp).  Each finding of the three kinds is
//                           an error in each mode
//     reentry               brand-reentry: a branded value in a call that can
//                           reach the function that minted the brand again
//     The rule specialization-home of the family specialization home
//     (specialization.cpp, the kinds).  Each finding of the rule is an error
//     in each mode, and an opt-out region covers it (is_each_mode_kind):
//     specialization        a specialization of a template of the tree outside
//                           the home of the template, when the template has no
//                           open mark
//     orphan                a specialization of a template with the open mark
//                           outside its home, in a file that does not define
//                           each of its arguments
//     forward-declaration   a variable template that a unit declares with
//                           extern before its definition, at that declaration
//     open-extension        no finding: one record of each template with the
//                           open mark, at its home, for the module of the rule,
//                           which refuses a record that no ledger row admits
//     The rule fresh-brand of the family fresh brand (fresh_brand.cpp, the
//     kinds).  Each finding of the rule is an error in each mode, and an
//     opt-out region covers it (is_each_mode_kind):
//     deduced-brand         a template parameter whose default is a closure, a
//                           fresh brand, in a deduced context of the function
//                           type of its template
//     named-brand           such a parameter with no parameter pack before it,
//                           so an explicit template argument reaches it
//     The rule base-namespace of the family base namespace (namespace.cpp, the
//     kinds).  Each finding of the rule is an error in each mode, and an
//     opt-out region covers it (is_each_mode_kind):
//     declaration           a declaration of the namespace foundation or fixy,
//                           or of a namespace inside them, that a file outside
//                           the base spells, also a redeclaration and the
//                           definition of an entity of the base
//     using-directive       a using-directive of such a namespace, and a
//                           using-directive of the global namespace before a
//                           file of the base in the unit
//     The rule definition-home of the family definition home (definition.cpp,
//     the kinds) reads the header of the argument sentinel only.  A finding of
//     the rule is an error only in the mode error, and the module of the rule
//     judges it against the ledger of the rule (is_family_kind):
//     friend                a friend declaration of a class of the header that
//                           names an entity that the header does not define
//     elsewhere             an entity that the header declares, with its
//                           definition in a different file of the unit, and
//                           a definition in the header of a member or a
//                           friend of a class of a different file
//     undefined             an entity that the header declares, with no
//                           definition in the unit, other than a class of a
//                           namespace and an out-of-line entity
//     declared, defined, header, homed, body
//                           no finding: the records of a class that the
//                           header declares and the unit does not define, of
//                           a class that the header or a base source file
//                           defines, of the header of the unit, of a friend
//                           that a home row names, and of an out-of-line
//                           entity that a base source file defines.  The
//                           module of the rule joins them over the build
//                           (definition.cpp, the classes)
//     The records of the library code (body.cpp, the records) come from the
//     instructions of each function that the unit compiles.  They have no
//     rule of the registry.  The tag library-records stands in the place of
//     the rule of each line.  Each line is a record and no finding
//     (is_record_kind), and kRuleKinds does not hold the kinds of the records.
//     inlined               a body of a library function that the code of the
//                           tree inlines, at the call site
//     call                  a call of a library function by the code of the
//                           tree, with the symbol and the name
//     reference             a library variable or the address of a library
//                           function that the code of the tree names
//     symbol                each other symbol that the code of the tree can
//                           import: inside an inlined library body, or one
//                           that the compiler adds
//
// Sentinel
//     The argument sentinel=PATH names a header of include/, relative to the
//     source root.  Only test/layer/CMakeLists.txt gives it, to the one unit
//     of the target all that is the sentinel of that header.  The walks of
//     the declarations and of the bodies read a base file only in the unit
//     whose sentinel names it, or in the base unit whose main file it is
//     (is_walked_file).  They read it as they read a quarantined file, and
//     each family that they drive reads it there: the declaration property,
//     the expression shape and the owner.  The family home reads the gates of
//     a header of include/ only in that unit too (home.cpp, the gates).  Of
//     the rules of the quarantine, only the rule of the library names records
//     a finding of a declaration or an expression of a base file (the base
//     kinds).  A finding of a family rule in a base file counts only in that
//     unit.  So each base file costs one walk in each build.
//     The argument not-standalone=PATH names the list of the headers that
//     cannot compile alone, test/layer/crucible-not-standalone.txt.  Each row
//     is `HEADER | REASON`, with HEADER relative to include/.  No unit is the
//     sentinel of such a header, so the family home reads it in each unit
//     that includes it (home.cpp, the scope).
//
// Base kinds
//     The rule of the library names reads each base file in its sentinel unit
//     as it reads a file of the language: with the admit rows of the
//     language (language_of).  A row with `in` admits only in a file under
//     one of its paths, and a row with `until` admits only with `in`.  In a
//     base file that is no file of the language, a finding of that rule has
//     the base kind of its kind (language_kind): base-std-entity,
//     base-std-object, base-c-library-object or base-c-library-call.  Such a
//     finding is no error in the mode report, and the ledger of the rule
//     quarantine counts it, so its count can only fall.  The other kinds of
//     the quarantine rule do not apply to a base file, because the base holds
//     the raw pointers, the arrays, the allocations and the builtins of its
//     families.  A base file outside its sentinel unit gets no finding of
//     this rule, so each finding counts in one unit only.
//
// Door admission
//     A door row names the one file of the root that can include a system
//     header (rule R4), and decision D12 of misc/01_10_2026_quarantine.md
//     keeps some calls in the C library, each in its door.  So in a source
//     file that a door row names as its owner, a use of a declaration that
//     came into the file through the include of its own door header gives no
//     finding of the kinds c-library-call and c-library-object, or of their
//     base kinds.  A call of such a function is a record symbol of the
//     library code and not a record call, and its inlined body gives no
//     record (body.cpp, the symbols).  The rule artifact-symbols still reads
//     the symbol.  The include closure of the door header counts, because
//     the C library declares a type of a header in a header of bits/, such as
//     struct sigaction of <signal.h>, and POSIX lets <pthread.h> give the
//     declarations of <sched.h>.  The closure is each file that a directive
//     of the door header names, and each file that a directive of such a
//     file names, as the unit read the directives.  A directive that an
//     include guard stopped counts too.  So the order of the includes does
//     not change the closure: a header of libstdc++ that enters <pthread.h>
//     before the door file, or <stdlib.h> that enters the header of
//     pthread_attr_t first, takes no declaration out of it (include.cpp,
//     door_closure).  The closure follows only the directives of the headers
//     of the C library, so the closure of a door header of libstdc++, such as
//     <contracts> of src/foundation/ContractHandler.cpp, is that header
//     alone.  libstdc++ wraps some headers of the C library, such as
//     <stdlib.h>: the directive enters the wrapper, and the wrapper enters
//     the header of the C library through <cstdlib>.  So the closure also
//     starts at the header of the C library that a door row of the file
//     names, when the unit entered it.  A header that a different door row
//     names is not in
//     the closure, and the closure does not go through it: SIGSTKSZ of
//     <signal.h> calls sysconf of <unistd.h>, and that call stays a
//     finding.  The plugin reads the file of the first declaration of a
//     name.  The same use in each other file stays a finding, and so does a
//     use in the door file of a declaration of a file outside the closure.
//     A header that a door row names as its owner admits nothing, because a
//     door is a source file (the rule door-unit).
//
// Section
//     A unit that writes an object puts its report into the section
//     .crucible.quarantine of the object, in each mode (plugin.cpp).  The
//     first line is "# crucible-guard 2 stamp=TEXT", and each other line is
//     "RULE KIND PATH:LINE:COLUMN ENTITY".  utils/assay/readers/sections.py
//     reads the section.  The entity of an object finding holds no printed
//     type, and one declaration then gives one line in each unit
//     (declaration.cpp, the entity of an object).
//
// Collections
//     GCC collects garbage only in ggc_collect: at the end of each function and
//     each function template at the top level, in c_parse_final_cleanups, and
//     in the middle end.  A nested function, a constant evaluation and a nested
//     instantiation raise function_depth, so they collect nothing.  No callback
//     of the plugin calls an instantiation, a constant evaluation or
//     ggc_collect.  So no collection runs inside a callback or a walk, and a
//     container of one call or one walk holds no freed tree.  A collection
//     frees each tree that no root reaches, and a later tree can take its
//     address.  So each record that lives from one callback to a later one
//     holds a tree only in one of these forms:
//       * a cache, which PLUGIN_GGC_START clears before the sweep.  A clear
//         costs only a second computation, and a finding counts one time for
//         each place
//       * a record that PLUGIN_GGC_MARKING drops when its tree has no mark
//         (definition.cpp, the reads, and the waiting checks below)
//       * a key that no collection reuses: a DECL_UID, a TYPE_UID, a location,
//         a text, a FileEntry, or the file name of a line map, which libcpp
//         keeps to the end of the compile.  The facts of the accessors and the
//         summaries of linear.cpp and the findings that wait for the end of
//         the unit hold only such keys
//       * an identifier, which is a root to the end of the parse
//         (ggc_protect_identifiers of toplev.cc), with each reader in the parse
//       * a tree that a root keeps to the end of the parse, with each reader in
//         the parse: a namespace is in the bindings of its parent, a template
//         and a member are in the bindings of their scope, an explicit
//         specialization and an instance are in the specialization tables of
//         pt.cc, a function body keeps the classes and the lambdas that it
//         declares, and the cgraph keeps each function that the unit defines.
//         The comment of each such record names its root
//       * a tree that a root of the plugin holds (plugin.cpp, the kept bodies,
//         and linear.cpp, the folds of a template)
//     The walks of the end of the parse are the last readers of such records
//     (plugin.cpp, parse_and_walk).  The middle end frees the bodies that it
//     emits, and each collection after the parse frees each identifier that no
//     tree names.  Only the pass of body.cpp reads trees there, and it reads the
//     instructions and the declarations of the function that it compiles.
//
// Each source includes this header before any other header, because the
// headers of GCC rename some functions of the C library: the standard headers
// and the system headers that the plugin uses come first, here.

#pragma once

#include <algorithm>
#include <array>
#include <cerrno>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <sys/stat.h>
#include <unistd.h>

#include "gcc-plugin.h"
#include "plugin-version.h"
#include "tree.h"
#include "cp/cp-tree.h"
#include "cp/contracts.h"
#include "c-family/c-pragma.h"
#include "diagnostic-core.h"
#include "diagnostic.h"
#include "diagnostics/file-cache.h"
#include "input.h"
#include "stringpool.h"
#include "attribs.h"
#include "incpath.h"
#include "output.h"
#include "tree-iterator.h"

namespace crucible_plugin {

// ── The files, the places and the findings ──────────────────────────────

// The bound of each walk of a macro expansion, and of each walk of a type or
// of a chain of scopes.  The type walks keep each answer, so they stay linear,
// and the bounds only guard the stack.  The source can nest a type or a macro
// deeper than a small bound, so a bound must not hide a finding.  A type walk
// that reaches its bound fails closed.
inline constexpr int kMacroDepth = 1 << 16;
inline constexpr int kTypeDepth = 4096;

// The number of the parts that the check in progress could not read: an
// incomplete class, or a part behind a bound.  A check that reached one is
// open (the waiting checks).
inline unsigned unread_parts = 0;

// The path of one walk of types, which tells when the answer of a class is
// final.  A walk reads the parts of each class one time.  A type argument can
// name a class of the path, whose answer is open there, so each class of the
// path from that class on waits for it.  The classes that wait for each other
// reach the same classes, so they get one answer, when the walk leaves the
// first of them (the strongly connected components of Tarjan).  An incomplete
// class gets its parts later, so the answer of each class that reaches one
// stays open, and no walk keeps it.  A collection runs inside no walk, so the
// trees of a path stay.  Complexity: linear in the classes and the parts that
// the walk reads.
class TypePath {
public:
    // Puts the class TYPE on the path, and gives true when the walk reads its
    // parts.  The walk reads no part of a class of the path, or of a class that
    // it left with an open answer.  The last class of the path then waits for it.
    bool enter(tree type) {
        auto [place, is_new] = numbers_.emplace(type, next_number_);
        if (!is_new) {
            wait_for(place->second);
            return false;
        }
        frames_.push_back(Frame{type, next_number_, next_number_, waiting_.size()});
        ++next_number_;
        return true;
    }

    // The last class of the path reaches a part that the walk cannot read: an
    // incomplete class, or a part behind a bound.
    void reach_unread_part() {
        ++unread_parts;
        wait_for(kUnread);
    }

    [[nodiscard]] bool has_unread_part() const { return has_unread_part_; }

    // Takes the last class off the path.  Calls SETTLE for each class that has
    // the answer of that class now: the class itself and each class that waited
    // for it.  Calls it for no class while that class waits.
    template <typename Settle>
    void leave(Settle settle) {
        Frame const frame = frames_.back();
        frames_.pop_back();
        waiting_.push_back(frame.type);
        if (frame.low < frame.number) {
            if (frame.low == kUnread) {
                numbers_[frame.type] = kUnread;
            }
            wait_for(frame.low);
            return;
        }
        for (std::size_t at = frame.first_waiting; at < waiting_.size(); ++at) {
            numbers_.erase(waiting_[at]);
            settle(waiting_[at]);
        }
        waiting_.resize(frame.first_waiting);
    }

    // Takes the last class off the path, when its answer is final before the
    // walk read each part.  A class that waited for it can get a question again.
    void drop() {
        Frame const frame = frames_.back();
        frames_.pop_back();
        waiting_.push_back(frame.type);
        for (std::size_t at = frame.first_waiting; at < waiting_.size(); ++at) {
            numbers_.erase(waiting_[at]);
        }
        waiting_.resize(frame.first_waiting);
    }

private:
    static constexpr int kUnread = -1;

    struct Frame {
        tree type = NULL_TREE;
        int number = 0;
        int low = 0;  // the least number that the answer of the class waits for, or kUnread
        std::size_t first_waiting = 0;  // the place in waiting_ of the first class that the walk left after this one
    };

    void wait_for(int number) {
        has_unread_part_ = has_unread_part_ || number == kUnread;
        if (!frames_.empty()) {
            frames_.back().low = std::min(frames_.back().low, number);
        }
    }

    std::vector<Frame> frames_;
    // The classes that the walk left with an open answer, in their order.
    std::vector<tree> waiting_;
    // The number of each class of the path and of waiting_, in the order of the
    // walk, or kUnread for a class of waiting_ that reaches an unread part.
    std::unordered_map<tree, int> numbers_;
    int next_number_ = 0;
    bool has_unread_part_ = false;
};

// The answers of one question of reach for each class, by TYPE_UID, which no
// collection reuses.  A class has the property of such a question when it has
// it by itself, or when a class that it reaches has it: a base, a member or a
// type argument that the question reads.  "The class holds a linear sum" is
// such a question.
using ReachAnswers = std::unordered_map<unsigned, bool>;

// One walk of a question of reach, from one class to each class that it
// reaches.  The walk keeps each "yes" at once, and a "no" only when no class
// that it reads later, and no class that is complete later, can change it
// (TypePath).
class ReachWalk {
public:
    // What the walk does at a class: it gives an answer, or the caller reads
    // the parts of the class and gives the answer to leave().
    enum class Step : std::uint8_t {
        no,
        yes,
        read,
    };

    explicit ReachWalk(ReachAnswers& answers) : answers_(answers) {}

    Step enter(tree type) {
        if (!COMPLETE_TYPE_P(type)) {
            reach_unread_part();
            return Step::no;
        }
        auto found = answers_.find(TYPE_UID(type));
        if (found != answers_.end()) {
            return found->second ? Step::yes : Step::no;
        }
        return path_.enter(type) ? Step::read : Step::no;
    }

    bool leave(tree type, bool has_property) {
        if (has_property) {
            answers_[TYPE_UID(type)] = true;
            path_.drop();
        } else {
            path_.leave([this](tree settled) { answers_.emplace(TYPE_UID(settled), false); });
        }
        return has_property;
    }

    // The walk meets a bound.
    void reach_unread_part() { path_.reach_unread_part(); }

    // True when the "no" of the walk can change, because it read no part of an
    // incomplete class, or of a class behind a bound.
    [[nodiscard]] bool is_open() const { return path_.has_unread_part(); }

private:
    ReachAnswers& answers_;
    TypePath path_;
};

// The class of a file, as the files above gives it.
enum class FileClass : std::uint8_t {
    outside,
    base,
    quarantined,
    unclassified,
    exempt,
};

// The prefix of the path of a file of the build directory.  The rule table
// and each report name such a file by this prefix and its path inside the
// build directory.  Only a quarantine row and an enforce row can hold such a
// path, because the build writes no base file.
inline constexpr const char* kBuildPrefix = "@build/";

struct GrantRow;

struct FileEntry {
    FileClass file_class = FileClass::outside;
    std::string relative;  // empty when the file is outside the root
    std::string real;  // the real path, empty for a scratch buffer
    int layer = -1;  // the index of the layer row of a base file
    bool is_error_mode = false;  // the enforce mode of the kinds of the file is error
    bool is_include_error_mode = false;  // the enforce mode of the include kinds of the file is error
    // The index of the layer of the language row of a base file of the
    // language, whose allowance caps the outside includes, or -1.
    int language_layer = -1;
    // A base file that the argument sentinel names, or the base main file of
    // the unit (the sentinel).
    bool is_sentinel = false;
    // A header of include/ that the list of the argument not-standalone names.
    // It cannot compile alone, so no unit is its sentinel (the sentinel).
    bool cannot_compile_alone = false;
    // The grant row whose grant file this file is, or null, and the grant row
    // whose door file this file is, or null (expression.cpp, the grants).
    const GrantRow* grant = nullptr;
    const GrantRow* grant_door = nullptr;
};

// The files that can own a place.
enum class Scope : std::uint8_t {
    quarantine,  // a base or a quarantined file: the place of a finding of the quarantine rule
    tree,  // each file under the root: the place of a pragma of an opt-out region
};

inline bool owns_place(FileClass file_class, Scope scope) {
    switch (file_class) {
        case FileClass::base:
        case FileClass::quarantined:
            return true;
        case FileClass::unclassified:
        case FileClass::exempt:
            return scope == Scope::tree;
        case FileClass::outside:
            return false;
    }
    return false;
}

// ── The rule table ──────────────────────────────────────────────────────

struct LayerRow {
    std::string name;
    int rank = 0;
    std::vector<std::string> paths;
};

struct DoorRow {
    std::string header;  // the name inside the angle brackets
    std::string owner;
};

// One enforce row.  A row of the scope include sets the mode of the three
// include kinds only (is_include_kind).  A row of the scope all sets the mode
// of each kind.  The longest path decides, and for one path the row of the
// scope include decides the include kinds.
struct EnforceRow {
    std::string path;
    bool is_error = false;
    bool is_include_scope = false;
};

struct LanguageRow {
    int layer = -1;  // the index of the layer whose allowance caps the outside includes
    std::vector<std::string> paths;
};

// One host row or kernel row: the paths of an exempt class (the files).
struct ExemptRow {
    std::string kind;  // host or kernel
    std::vector<std::string> paths;
};

// The classes of the reason of an opt-out region (misc/GUIDE.md section XXII,
// R7), each with its colon.  The reason of a region starts with a class and a
// space (regions.cpp), and a region row names a class (rule_table.cpp).
inline constexpr const char* kRegionClasses[] = {"ABI:", "C-HEADER:", "PROBE:", "ORACLE:", "MEASURE:"};

// One region row: the class of an opt-out region, with its colon, and the
// paths where a region of the class stands (regions.cpp, the places).
struct RegionPlaceRow {
    std::string region_class;  // such as "PROBE:"
    std::vector<std::string> paths;
};

// The kind of a use that a row with `until FAMILY` admits starts with this
// text, and the entry of the row as the table spells it follows.
inline constexpr const char* kPendingKindPrefix = "replace-pending:";

// One admit row and its restrictions, as the head comment of the table gives
// them.  A row with `until FAMILY` admits each use of its entry with a finding
// of its own kind, so the ratchet holds the count of the uses of each such
// entry in each file.
struct AdmitRow {
    std::string entry;  // a qualified name, or the name inside the angle brackets of a header
    bool is_header = false;
    std::string until;  // the family that replaces the entry, or empty
    std::string pending_kind;  // kPendingKindPrefix and the spelled entry, for a row with `until`
    int arity = -1;  // the parameter count of each admitted function, or -1
    bool is_concepts_only = false;
    bool is_parameters_only = false;
    bool is_plain_result = false;  // the result type of the function holds no bool and no enumeration
    bool is_consteval_only = false;  // the entity is a consteval-only class or a member of one
    std::string unless_macro;
    std::vector<std::string> in_paths;
};

// One allow row: a header outside the root that a layer, and each higher
// layer, can include.  A row with `until FAMILY` gives each such include a
// finding of the pending kind of its admit row PENDING, which no enforce mode
// of the scope include makes an error.  The ratchet still counts the include.
struct AllowRow {
    int layer = -1;  // the index of the layer row
    std::string header;  // the name inside the angle brackets
    AdmitRow pending;  // the header and its family for a row with `until`, else an empty until
};

// One seal row: the include closure of ROOT holds no file under a PREFIX, and
// no file of that closure names the namespace of a PREFIX.  The namespace of
// a PREFIX is its path after include/, with "::" for each '/', such as
// crucible::ledger for include/crucible/ledger/.  Each namespace keeps its
// names, outermost first.
struct SealRow {
    std::string root;
    std::vector<std::string> prefixes;
    std::vector<std::vector<std::string>> namespaces;
};

// The cost of a header outside the root, as a heavy or a light row gives it.
enum class HeaderCost : std::uint8_t {
    light,
    heavy,
};

// One cite row: the predicate class of a refinement, and the decide
// procedures that test that predicate (expression.cpp, the refined
// parameters).
struct CiteRow {
    std::string predicate;  // the qualified name of the class, with no template arguments
    std::vector<std::string> procedures;
};

// One grant row: the grant file, the qualified name of its grant alias, the
// qualified name of the enumeration of the system calls, and the door files
// whose functions stand for the system calls of their bodies
// (expression.cpp, the grants).
struct GrantRow {
    std::string file;
    std::string alias;
    std::string enumeration;
    std::vector<std::string> doors;
};

// One witness row: a class that attests to a fact that it cannot see.  The
// rule witness-roster reads the name of the class (declaration.cpp, the rule
// witness-roster), and the rule proof-routes reads it as a proof type
// (expression.cpp, the proof routes).  The writer of the negative fixtures
// reads the header, the refusal and the expression of a forger
// (utils/assay/loop/derive/witness_fixtures.py).
struct WitnessRow {
    std::string header;  // the name inside the angle brackets
    std::string refusal;  // private, deleted or no-match
    std::string type;  // the class as a caller spells it, with its template arguments
    std::string name;  // the full name of the class, with no template arguments
};

// ── The rules and the kinds ─────────────────────────────────────────────

enum class Rule : std::uint8_t {
    quarantine,
    contract_specifier,
    binding_hook,
    borrow_match,
    detsafe_ledger,
    heavy_include,
    layer_boundary,
    door_unit,
    contract_semantic,
    fast_math_override,
    mint,
    permission_storage,
    escape_doors,
    stub_discipline,
    process_wide_state,
    lifetime_twin,
    view_escape,
    witness_roster,
    proof_routes,
    padded_list,
    refined_pre_subsumption,
    syscalls,
    home,
    owners,
    must_consume,
    linear_containment,
    linear_capture,
    drop_door,
    linear_forge,
    brand_escape,
    brand_reentry,
    specialization_home,
    base_namespace,
    fresh_brand,
    definition_home,
    // No rule of the registry: the tag of the records of the library code
    // (the rules and the kinds).
    library_records,
};

// The class of a home row, which selects the sites and the kinds of its entity
// in the rule home (home.cpp, the classes).
enum class HomeClass : std::uint8_t {
    federation,
    owner,
    combine,
    split,
    trait,
};

// The word of each class in a home row, in the order of the enumeration.
inline constexpr HomeClass kHomeClasses[] = {HomeClass::federation, HomeClass::owner, HomeClass::combine,
                                             HomeClass::split, HomeClass::trait};

inline const char* home_class_name(HomeClass home_class) {
    switch (home_class) {
        case HomeClass::federation:
            return "federation";
        case HomeClass::owner:
            return "owner";
        case HomeClass::combine:
            return "combine";
        case HomeClass::split:
            return "split";
        case HomeClass::trait:
            return "trait";
    }
    return "unknown";
}

// One home row or home-args row of the family home (home.cpp, the rows).  The
// entity is a qualified name, or one name for each namespace of that name.
struct HomeRow {
    HomeClass home_class = HomeClass::trait;
    std::string entity;
    bool is_one_name = false;  // the entity names each namespace of that name
    bool is_args = false;  // a home-args row
    std::vector<std::string> paths;
    int line = 0;
};

// The kinds of a finding, which the table below gives.
enum class Kind : std::uint8_t;

// One owner row of the family owner (owner.cpp, the owner rows): a use of
// ENTITY stands only at a site of the row, and each other use is the kind KIND
// of the rule RULE.  The entity is a qualified name, or the name of a function
// of the global namespace.  The entity of a row of the kind detail-use is a
// top namespace, and each namespace named detail inside it is the entity
// (owner.cpp, the names of the source).  The kind of the row selects what the
// family reads, and the rule RULE gives no more selection.
struct OwnerRow {
    Rule rule = Rule::syscalls;
    Kind kind{};
    std::string entity;
    std::vector<std::string> paths;
    std::string function;  // the qualified name of the function of by=, or empty
    int line = 0;
};

// One linear-door row: a function that ends each linear value of its frame.
// The function is a qualified name with no template arguments, and it names
// each overload of that name.
struct LinearDoorRow {
    std::string function;
    int line = 0;
};

// One size-door row: a function that takes a size or an index as the
// argument at the place position, from 0 and with no object of a member
// function.  The function is a qualified name with no template arguments, and
// it names each overload of that name (the raw sizes of expression.cpp).
struct SizeDoorRow {
    std::string function;
    int position = 0;
    int line = 0;
};

// The rows of the rule table, in the order of the file.  A header keeps the
// name inside its angle brackets.
struct RuleTable {
    std::vector<LayerRow> layers;
    std::vector<AllowRow> allows;
    std::vector<DoorRow> doors;
    std::vector<AdmitRow> admits;
    std::vector<std::string> quarantines;
    std::vector<ExemptRow> exempts;
    std::vector<EnforceRow> enforces;
    std::vector<LanguageRow> languages;
    std::vector<SealRow> seals;
    std::unordered_map<std::string, HeaderCost> header_costs;  // by the name inside the angle brackets
    std::vector<CiteRow> cites;
    std::vector<GrantRow> grants;
    std::vector<HomeRow> homes;
    std::vector<WitnessRow> witnesses;
    std::vector<OwnerRow> owners;
    std::vector<std::string> syscalls;  // each name of a syscall row (owner.cpp, the claims)
    std::vector<std::string> primitives;  // the function of each primitive row (owner.cpp, the claims)
    std::vector<std::string> denied_syscalls;  // each name of a deny row (owner.cpp, the denied calls)
    std::vector<LinearDoorRow> linear_doors;  // each linear-door row, in the order of the file
    std::vector<SizeDoorRow> size_doors;  // each size-door row, in the order of the file
    std::vector<RegionPlaceRow> region_places;  // each region row, in the order of the file
};

// The kinds of a finding (the rules and the kinds above).  opted-out and
// region are kinds of the report of a unit, and plugin.cpp writes them.
enum class Kind : std::uint8_t {
    std_entity,
    std_object,
    c_library_object,
    raw_pointer_object,
    raw_function_pointer,
    c_array_object,
    long_double,
    raw_new_delete,
    c_library_call,
    foreign_symbol,
    compiler_builtin,
    inline_asm,
    assert_expansion,
    layer_header,
    door_header,
    upward_include,
    replace_pending,
    base_std_entity,
    base_std_object,
    base_c_library_object,
    base_c_library_call,
    forged_tag,
    enum_cast,
    raw_size_arithmetic,
    contract_specifier,
    binding_hook,
    borrow_match,
    sealed_include,
    sealed_name,
    heavy_include,
    unmeasured_header,
    upward_name,
    header_door,
    mixed_headers,
    contract_semantic,
    fast_math_override,
    mint_record,
    mint_alias,
    mint_not_nodiscard,
    mint_not_noexcept,
    mint_unconstrained,
    mint_unfit_context,
    permission_member,
    static_permission,
    bare_door,
    hatch,
    public_member,
    unread_surface,
    marker_without_stub,
    stub_without_marker,
    unmarked_static,
    marker_in_template,
    marker_internal_linkage,
    marker_not_inline,
    marker_without_object,
    thread_bound_static,
    loan_key_static,
    missing_twin,
    missing_mark,
    unmarked_store,
    mark_mismatch,
    escaped_borrow,
    stored_borrow,
    static_borrow,
    stale_borrow,
    two_names,
    number_borrow,
    moved_use,
    unrostered_witness,
    route_union,
    route_pointer_cast,
    route_allocator,
    route_function_specialization,
    route_member_pointer_specialization,
    route_friend_template_specialization,
    route_explicit_instantiation,
    route_raw_allocation,
    route_synchronized_friend,
    route_niche_access,
    route_downcast,
    padded_alias,
    padded_member,
    padded_return,
    padded_parameter,
    refined_retest,
    grant_not_granted,
    grant_not_issued,
    grant_wrong_helper,
    grant_unread,
    grant_compared,
    // The rule home (home.cpp): the kinds of the sites of each class, and the
    // record of a site that a home row admits.
    federation_outside_home,
    owner_outside_home,
    combine_outside_home,
    combine_second_body,
    combine_derived_name,
    split_away_from_arguments,
    trait_outside_home,
    trait_open_read,
    home_at_home,
    // The family owner (owner.cpp).
    lifetime_start,
    raw_syscall,
    outside_door,
    denied_syscall,
    door_use,
    testing_use,
    detail_use,
    unchecked_use,
    access_alias,
    access_reflection,
    member_splice,
    open_static_member,
    walked_return,
    // The family linear (linear.cpp).
    linear_unconsumed,
    linear_unconsumed_on_path,
    linear_double_consume,
    linear_use_after_consume,
    linear_assign_over_live,
    linear_self_move,
    linear_discarded_temporary,
    linear_unanalyzed,
    linear_door,
    linear_option_unconsumed,
    linear_option_discarded,
    linear_option_known_full,
    linear_option_known_empty,
    linear_option_static,
    linear_static_value,
    linear_borrow_move_out,
    linear_closure_move_out,
    linear_capture_unconsumed,
    linear_ungated_body,
    linear_pinned_holder,
    linear_copyable_holder,
    linear_library_holder,
    linear_reference_capture,
    linear_untracked_assignment,
    linear_destroy,
    linear_sealed_union,
    linear_unsealed_lifetime,
    brand_escaped_return,
    brand_escaped_member,
    brand_escaped_static,
    brand_escaped_container,
    brand_escaped_function_pointer,
    brand_escaped_alias,
    brand_scope_static,
    brand_scope_return,
    brand_arena_member,
    brand_epoch_member,
    brand_epoch_static,
    brand_reentry,
    // The family specialization home (specialization.cpp).
    specialization_outside_home,
    specialization_orphan,
    specialization_forward_declaration,
    specialization_open_extension,
    // The family base namespace (namespace.cpp).
    base_namespace_declaration,
    base_namespace_using_directive,
    // The family fresh brand (fresh_brand.cpp).
    fresh_deduced_brand,
    fresh_named_brand,
    // The family definition home (definition.cpp).
    definition_friend,
    definition_elsewhere,
    definition_undefined,
    definition_declared,
    definition_defined,
    definition_header,
    definition_homed,
    definition_body,
    // The family library code (body.cpp).
    library_inlined,
    library_call,
    library_reference,
    library_symbol,
};

inline const char* rule_name(Rule rule) {
    switch (rule) {
        case Rule::quarantine:
            return "quarantine";
        case Rule::contract_specifier:
            return "contract-specifier";
        case Rule::binding_hook:
            return "binding-hook";
        case Rule::borrow_match:
            return "borrow-match";
        case Rule::detsafe_ledger:
            return "detsafe-ledger";
        case Rule::heavy_include:
            return "heavy-include";
        case Rule::layer_boundary:
            return "layer-boundary";
        case Rule::door_unit:
            return "door-unit";
        case Rule::contract_semantic:
            return "contract-semantic";
        case Rule::fast_math_override:
            return "fast-math-override";
        case Rule::mint:
            return "mint";
        case Rule::permission_storage:
            return "permission-storage";
        case Rule::escape_doors:
            return "escape-doors";
        case Rule::stub_discipline:
            return "stub-discipline";
        case Rule::process_wide_state:
            return "process-wide-state";
        case Rule::lifetime_twin:
            return "lifetime-twin";
        case Rule::view_escape:
            return "view-escape";
        case Rule::witness_roster:
            return "witness-roster";
        case Rule::proof_routes:
            return "proof-routes";
        case Rule::padded_list:
            return "padded-list";
        case Rule::refined_pre_subsumption:
            return "refined-pre-subsumption";
        case Rule::syscalls:
            return "syscalls";
        case Rule::home:
            return "home";
        case Rule::owners:
            return "owners";
        case Rule::must_consume:
            return "must-consume";
        case Rule::linear_containment:
            return "linear-containment";
        case Rule::linear_capture:
            return "linear-capture";
        case Rule::drop_door:
            return "drop-door";
        case Rule::linear_forge:
            return "linear-forge";
        case Rule::brand_escape:
            return "brand-escape";
        case Rule::brand_reentry:
            return "brand-reentry";
        case Rule::specialization_home:
            return "specialization-home";
        case Rule::base_namespace:
            return "base-namespace";
        case Rule::fresh_brand:
            return "fresh-brand";
        case Rule::definition_home:
            return "definition-home";
        case Rule::library_records:
            return "library-records";
    }
    return "unknown";
}

// The rules of the family owner, in the order of the enumeration.
inline constexpr Rule kOwnerRules[] = {Rule::syscalls, Rule::owners};

// The rules whose lines are counted lines (the counted lines of plugin.cpp):
// the rules of the family linear.  A line of such a rule in a file of the
// enforce mode error is an error when the count ledger of the rule has no row
// of its directory and kind.  A rule with a count ledger joins with one row.
// COUNTED_LINE_RULES of utils/assay/loop/stamps.py names the same rules, and
// its self-test compares the two lists.
inline constexpr Rule kCountedLineRules[] = {Rule::must_consume, Rule::linear_containment, Rule::linear_capture,
                                             Rule::drop_door,    Rule::linear_forge,       Rule::brand_escape,
                                             Rule::brand_reentry};

// True when RULE is a rule of kCountedLineRules.
inline bool is_counted_line_rule(Rule rule) {
    for (Rule counted : kCountedLineRules) {
        if (counted == rule) {
            return true;
        }
    }
    return false;
}

// True when the count ledger keys a counted line of KIND on its file, and not
// on its directory: the kind ungated-body (gate.cpp), whose ledger counts the
// doors of each header.  So a header whose count is zero refuses a new line
// at the compile.  FILE_KEYED_KINDS of utils/assay/loop/stamps.py and of
// assay.guard.engines.plugin.linear_family names the same kinds.
inline bool is_file_keyed_kind(Kind kind) { return kind == Kind::linear_ungated_body; }

// True when an owner row of the kind KIND reads the names that the source
// spells, from the events of the parser (owner.cpp, the names of the source).
// A row of each other kind reads the calls of the walk of a body (the owner
// rows).
inline bool reads_spelled_names(Kind kind) {
    return kind == Kind::door_use || kind == Kind::testing_use || kind == Kind::detail_use
        || kind == Kind::unchecked_use;
}

inline const char* kind_name(Kind kind) {
    switch (kind) {
        case Kind::std_entity:
            return "std-entity";
        case Kind::std_object:
            return "std-object";
        case Kind::c_library_object:
            return "c-library-object";
        case Kind::raw_pointer_object:
            return "raw-pointer-object";
        case Kind::raw_function_pointer:
            return "raw-function-pointer";
        case Kind::c_array_object:
            return "c-array-object";
        case Kind::long_double:
            return "long-double";
        case Kind::raw_new_delete:
            return "raw-new-delete";
        case Kind::c_library_call:
            return "c-library-call";
        case Kind::foreign_symbol:
            return "foreign-symbol";
        case Kind::compiler_builtin:
            return "compiler-builtin";
        case Kind::inline_asm:
            return "inline-asm";
        case Kind::assert_expansion:
            return "assert-expansion";
        case Kind::layer_header:
            return "layer-header";
        case Kind::door_header:
            return "door-header";
        case Kind::upward_include:
            return "upward-include";
        case Kind::replace_pending:
            return "replace-pending";
        case Kind::base_std_entity:
            return "base-std-entity";
        case Kind::base_std_object:
            return "base-std-object";
        case Kind::base_c_library_object:
            return "base-c-library-object";
        case Kind::base_c_library_call:
            return "base-c-library-call";
        case Kind::forged_tag:
            return "forged-tag";
        case Kind::enum_cast:
            return "enum-cast";
        case Kind::raw_size_arithmetic:
            return "raw-size-arithmetic";
        case Kind::contract_specifier:
            return "contract-specifier";
        case Kind::binding_hook:
            return "binding-hook";
        case Kind::borrow_match:
            return "borrow-match";
        case Kind::sealed_include:
            return "sealed-include";
        case Kind::sealed_name:
            return "sealed-name";
        case Kind::heavy_include:
            return "heavy-include";
        case Kind::unmeasured_header:
            return "unmeasured-header";
        case Kind::upward_name:
            return "upward-name";
        case Kind::header_door:
            return "header-door";
        case Kind::mixed_headers:
            return "mixed-headers";
        case Kind::contract_semantic:
            return "contract-semantic";
        case Kind::fast_math_override:
            return "fast-math-override";
        case Kind::mint_record:
            return "mint";
        case Kind::mint_alias:
            return "mint-alias";
        case Kind::mint_not_nodiscard:
            return "mint-not-nodiscard";
        case Kind::mint_not_noexcept:
            return "mint-not-noexcept";
        case Kind::mint_unconstrained:
            return "mint-unconstrained";
        case Kind::mint_unfit_context:
            return "mint-unfit-context";
        case Kind::permission_member:
            return "permission-member";
        case Kind::static_permission:
            return "static-permission";
        case Kind::bare_door:
            return "bare-door";
        case Kind::hatch:
            return "hatch";
        case Kind::public_member:
            return "public-member";
        case Kind::unread_surface:
            return "unread-surface";
        case Kind::marker_without_stub:
            return "marker-without-stub";
        case Kind::stub_without_marker:
            return "stub-without-marker";
        case Kind::unmarked_static:
            return "unmarked-static";
        case Kind::marker_in_template:
            return "marker-in-template";
        case Kind::marker_internal_linkage:
            return "marker-internal-linkage";
        case Kind::marker_not_inline:
            return "marker-not-inline";
        case Kind::marker_without_object:
            return "marker-without-object";
        case Kind::thread_bound_static:
            return "thread-bound-static";
        case Kind::loan_key_static:
            return "loan-key-static";
        case Kind::missing_twin:
            return "missing-twin";
        case Kind::missing_mark:
            return "missing-mark";
        case Kind::unmarked_store:
            return "unmarked-store";
        case Kind::mark_mismatch:
            return "mark-mismatch";
        case Kind::escaped_borrow:
            return "escaped-borrow";
        case Kind::stored_borrow:
            return "stored-borrow";
        case Kind::static_borrow:
            return "static-borrow";
        case Kind::stale_borrow:
            return "stale-borrow";
        case Kind::two_names:
            return "two-names";
        case Kind::number_borrow:
            return "number-borrow";
        case Kind::moved_use:
            return "moved-use";
        case Kind::unrostered_witness:
            return "unrostered-witness";
        case Kind::route_union:
            return "union";
        case Kind::route_pointer_cast:
            return "pointer-cast";
        case Kind::route_allocator:
            return "allocator";
        case Kind::route_function_specialization:
            return "function-specialization";
        case Kind::route_member_pointer_specialization:
            return "member-pointer-specialization";
        case Kind::route_friend_template_specialization:
            return "friend-template-specialization";
        case Kind::route_explicit_instantiation:
            return "explicit-instantiation";
        case Kind::route_raw_allocation:
            return "raw-allocation";
        case Kind::route_synchronized_friend:
            return "synchronized-friend";
        case Kind::route_niche_access:
            return "niche-access";
        case Kind::route_downcast:
            return "downcast";
        case Kind::padded_alias:
            return "padded-alias";
        case Kind::padded_member:
            return "padded-member";
        case Kind::padded_return:
            return "padded-return";
        case Kind::padded_parameter:
            return "padded-parameter";
        case Kind::refined_retest:
            return "retest";
        case Kind::grant_not_granted:
            return "not-granted";
        case Kind::grant_not_issued:
            return "not-issued";
        case Kind::grant_wrong_helper:
            return "wrong-helper";
        case Kind::grant_unread:
            return "unread-grant";
        case Kind::grant_compared:
            return "compared";
        case Kind::federation_outside_home:
            return "federation-outside-home";
        case Kind::owner_outside_home:
            return "owner-outside-home";
        case Kind::combine_outside_home:
            return "combine-outside-home";
        case Kind::trait_outside_home:
            return "outside-home";
        case Kind::home_at_home:
            return "at-home";
        case Kind::combine_second_body:
            return "second-body";
        case Kind::combine_derived_name:
            return "derived-name";
        case Kind::split_away_from_arguments:
            return "away-from-arguments";
        case Kind::trait_open_read:
            return "open-read";
        case Kind::lifetime_start:
            return "lifetime-start";
        case Kind::raw_syscall:
            return "raw-syscall";
        case Kind::outside_door:
            return "outside-door";
        case Kind::denied_syscall:
            return "denied-syscall";
        case Kind::door_use:
            return "door-use";
        case Kind::testing_use:
            return "testing-use";
        case Kind::detail_use:
            return "detail-use";
        case Kind::unchecked_use:
            return "unchecked-use";
        case Kind::access_alias:
            return "access-alias";
        case Kind::access_reflection:
            return "access-reflection";
        case Kind::member_splice:
            return "member-splice";
        case Kind::open_static_member:
            return "open-static-member";
        case Kind::walked_return:
            return "walked-return";
        case Kind::linear_unconsumed:
            return "unconsumed";
        case Kind::linear_unconsumed_on_path:
            return "unconsumed-on-path";
        case Kind::linear_double_consume:
            return "double-consume";
        case Kind::linear_use_after_consume:
            return "use-after-consume";
        case Kind::linear_assign_over_live:
            return "assign-over-live";
        case Kind::linear_self_move:
            return "self-move";
        case Kind::linear_discarded_temporary:
            return "discarded-temporary";
        case Kind::linear_unanalyzed:
            return "unanalyzed";
        case Kind::linear_door:
            return "door";
        case Kind::linear_option_unconsumed:
            return "option-unconsumed";
        case Kind::linear_option_discarded:
            return "option-discarded";
        case Kind::linear_option_known_full:
            return "option-known-full";
        case Kind::linear_option_known_empty:
            return "option-known-empty";
        case Kind::linear_option_static:
            return "option-static";
        case Kind::linear_static_value:
            return "static-linear";
        case Kind::linear_borrow_move_out:
            return "borrow-move-out";
        case Kind::linear_closure_move_out:
            return "closure-move-out";
        case Kind::linear_capture_unconsumed:
            return "capture-unconsumed";
        case Kind::linear_ungated_body:
            return "ungated-body";
        case Kind::linear_pinned_holder:
            return "pinned-holder";
        case Kind::linear_copyable_holder:
            return "copyable-holder";
        case Kind::linear_library_holder:
            return "library-holder";
        case Kind::linear_reference_capture:
            return "reference-capture";
        case Kind::linear_untracked_assignment:
            return "untracked-assignment";
        case Kind::linear_destroy:
            return "destroy";
        case Kind::linear_sealed_union:
            return "sealed-union";
        case Kind::linear_unsealed_lifetime:
            return "unsealed-lifetime";
        case Kind::brand_escaped_return:
            return "escaped-return";
        case Kind::brand_escaped_member:
            return "escaped-member";
        case Kind::brand_escaped_static:
            return "escaped-static";
        case Kind::brand_escaped_container:
            return "escaped-container";
        case Kind::brand_escaped_function_pointer:
            return "escaped-function-pointer";
        case Kind::brand_escaped_alias:
            return "escaped-alias";
        case Kind::brand_scope_static:
            return "scope-static";
        case Kind::brand_scope_return:
            return "scope-return";
        case Kind::brand_arena_member:
            return "arena-member";
        case Kind::brand_epoch_member:
            return "epoch-member";
        case Kind::brand_epoch_static:
            return "epoch-static";
        case Kind::brand_reentry:
            return "reentry";
        case Kind::specialization_outside_home:
            return "specialization";
        case Kind::specialization_orphan:
            return "orphan";
        case Kind::specialization_forward_declaration:
            return "forward-declaration";
        case Kind::specialization_open_extension:
            return "open-extension";
        case Kind::base_namespace_declaration:
            return "declaration";
        case Kind::base_namespace_using_directive:
            return "using-directive";
        case Kind::fresh_deduced_brand:
            return "deduced-brand";
        case Kind::fresh_named_brand:
            return "named-brand";
        case Kind::definition_friend:
            return "friend";
        case Kind::definition_elsewhere:
            return "elsewhere";
        case Kind::definition_undefined:
            return "undefined";
        case Kind::definition_declared:
            return "declared";
        case Kind::definition_defined:
            return "defined";
        case Kind::definition_header:
            return "header";
        case Kind::definition_homed:
            return "homed";
        case Kind::definition_body:
            return "body";
        case Kind::library_inlined:
            return "inlined";
        case Kind::library_call:
            return "call";
        case Kind::library_reference:
            return "reference";
        case Kind::library_symbol:
            return "symbol";
    }
    return "unknown";
}

// The rule of each kind: the kinds of the rules and the kinds above that a
// rule other than the quarantine rule lists, and the quarantine rule for each
// other kind.
inline Rule rule_of(Kind kind) {
    switch (kind) {
        case Kind::contract_specifier:
            return Rule::contract_specifier;
        case Kind::binding_hook:
            return Rule::binding_hook;
        case Kind::borrow_match:
            return Rule::borrow_match;
        case Kind::sealed_include:
        case Kind::sealed_name:
            return Rule::detsafe_ledger;
        case Kind::heavy_include:
        case Kind::unmeasured_header:
            return Rule::heavy_include;
        case Kind::upward_name:
            return Rule::layer_boundary;
        case Kind::header_door:
        case Kind::mixed_headers:
            return Rule::door_unit;
        case Kind::contract_semantic:
            return Rule::contract_semantic;
        case Kind::fast_math_override:
            return Rule::fast_math_override;
        case Kind::mint_record:
        case Kind::mint_alias:
        case Kind::mint_not_nodiscard:
        case Kind::mint_not_noexcept:
        case Kind::mint_unconstrained:
        case Kind::mint_unfit_context:
            return Rule::mint;
        case Kind::permission_member:
        case Kind::static_permission:
            return Rule::permission_storage;
        case Kind::bare_door:
        case Kind::hatch:
        case Kind::public_member:
        case Kind::unread_surface:
            return Rule::escape_doors;
        case Kind::marker_without_stub:
        case Kind::stub_without_marker:
            return Rule::stub_discipline;
        case Kind::unmarked_static:
        case Kind::marker_in_template:
        case Kind::marker_internal_linkage:
        case Kind::marker_not_inline:
        case Kind::marker_without_object:
        case Kind::thread_bound_static:
        case Kind::loan_key_static:
            return Rule::process_wide_state;
        case Kind::missing_twin:
        case Kind::missing_mark:
        case Kind::unmarked_store:
        case Kind::mark_mismatch:
            return Rule::lifetime_twin;
        case Kind::escaped_borrow:
        case Kind::stored_borrow:
        case Kind::static_borrow:
        case Kind::stale_borrow:
        case Kind::two_names:
        case Kind::number_borrow:
        case Kind::moved_use:
            return Rule::view_escape;
        case Kind::unrostered_witness:
            return Rule::witness_roster;
        case Kind::route_union:
        case Kind::route_pointer_cast:
        case Kind::route_allocator:
        case Kind::route_function_specialization:
        case Kind::route_member_pointer_specialization:
        case Kind::route_friend_template_specialization:
        case Kind::route_explicit_instantiation:
        case Kind::route_raw_allocation:
        case Kind::route_synchronized_friend:
        case Kind::route_niche_access:
        case Kind::route_downcast:
            return Rule::proof_routes;
        case Kind::padded_alias:
        case Kind::padded_member:
        case Kind::padded_return:
        case Kind::padded_parameter:
            return Rule::padded_list;
        case Kind::refined_retest:
            return Rule::refined_pre_subsumption;
        case Kind::grant_not_granted:
        case Kind::grant_not_issued:
        case Kind::grant_wrong_helper:
        case Kind::grant_unread:
        case Kind::grant_compared:
        case Kind::raw_syscall:
        case Kind::outside_door:
        case Kind::denied_syscall:
            return Rule::syscalls;
        case Kind::federation_outside_home:
        case Kind::owner_outside_home:
        case Kind::combine_outside_home:
        case Kind::combine_second_body:
        case Kind::combine_derived_name:
        case Kind::split_away_from_arguments:
        case Kind::trait_outside_home:
        case Kind::trait_open_read:
        case Kind::home_at_home:
            return Rule::home;
        case Kind::lifetime_start:
        case Kind::door_use:
        case Kind::testing_use:
        case Kind::detail_use:
        case Kind::unchecked_use:
        case Kind::access_alias:
        case Kind::access_reflection:
        case Kind::member_splice:
        case Kind::open_static_member:
        case Kind::walked_return:
            return Rule::owners;
        case Kind::linear_unconsumed:
        case Kind::linear_unconsumed_on_path:
        case Kind::linear_double_consume:
        case Kind::linear_use_after_consume:
        case Kind::linear_assign_over_live:
        case Kind::linear_self_move:
        case Kind::linear_discarded_temporary:
        case Kind::linear_unanalyzed:
        case Kind::linear_door:
        case Kind::linear_option_unconsumed:
        case Kind::linear_option_discarded:
        case Kind::linear_option_known_full:
        case Kind::linear_option_known_empty:
        case Kind::linear_option_static:
        case Kind::linear_static_value:
        case Kind::linear_borrow_move_out:
        case Kind::linear_closure_move_out:
        case Kind::linear_capture_unconsumed:
        case Kind::linear_ungated_body:
            return Rule::must_consume;
        case Kind::linear_pinned_holder:
        case Kind::linear_copyable_holder:
        case Kind::linear_library_holder:
            return Rule::linear_containment;
        case Kind::linear_reference_capture:
            return Rule::linear_capture;
        case Kind::linear_untracked_assignment:
        case Kind::linear_destroy:
            return Rule::drop_door;
        case Kind::linear_sealed_union:
        case Kind::linear_unsealed_lifetime:
            return Rule::linear_forge;
        case Kind::brand_escaped_return:
        case Kind::brand_escaped_member:
        case Kind::brand_escaped_static:
        case Kind::brand_escaped_container:
        case Kind::brand_escaped_function_pointer:
        case Kind::brand_escaped_alias:
        case Kind::brand_scope_static:
        case Kind::brand_scope_return:
        case Kind::brand_arena_member:
        case Kind::brand_epoch_member:
        case Kind::brand_epoch_static:
            return Rule::brand_escape;
        case Kind::brand_reentry:
            return Rule::brand_reentry;
        case Kind::specialization_outside_home:
        case Kind::specialization_orphan:
        case Kind::specialization_forward_declaration:
        case Kind::specialization_open_extension:
            return Rule::specialization_home;
        case Kind::base_namespace_declaration:
        case Kind::base_namespace_using_directive:
            return Rule::base_namespace;
        case Kind::fresh_deduced_brand:
        case Kind::fresh_named_brand:
            return Rule::fresh_brand;
        case Kind::definition_friend:
        case Kind::definition_elsewhere:
        case Kind::definition_undefined:
        case Kind::definition_declared:
        case Kind::definition_defined:
        case Kind::definition_header:
        case Kind::definition_homed:
        case Kind::definition_body:
            return Rule::definition_home;
        case Kind::library_inlined:
        case Kind::library_call:
        case Kind::library_reference:
        case Kind::library_symbol:
            return Rule::library_records;
        default:
            return Rule::quarantine;
    }
}

// True for a kind whose finding is an error in each mode: the contract rule,
// the rules binding-hook and borrow-match, the unit facts, the findings of the
// rules specialization-home, base-namespace and fresh-brand, the escapes of a
// scope brand of the rule brand-escape (the scope brands of linear.cpp), the
// end of a linear sum with a payload and a static linear value of the rule
// must-consume (the sums and the sum holders of linear.cpp), a bit copy into
// the tag of a sum (the closed tags of
// library.cpp), and each finding of the rule view-escape: a return or a store
// of a borrow of an object that ends with the frame (escape.cpp), and a use of
// a stale borrow (live.cpp), and the kind downcast of the rule proof-routes, a
// cast from a base class to a derived class outside the base (expression.cpp).
// No enforce mode changes such a finding, and an opt-out region covers it.
inline bool is_each_mode_kind(Kind kind) {
    switch (kind) {
        case Kind::forged_tag:
        case Kind::contract_specifier:
        case Kind::binding_hook:
        case Kind::borrow_match:
        case Kind::contract_semantic:
        case Kind::fast_math_override:
        case Kind::brand_scope_static:
        case Kind::brand_scope_return:
        case Kind::brand_arena_member:
        case Kind::brand_epoch_member:
        case Kind::brand_epoch_static:
        case Kind::linear_option_unconsumed:
        case Kind::linear_option_discarded:
        case Kind::linear_option_known_full:
        case Kind::linear_option_known_empty:
        case Kind::linear_option_static:
        case Kind::linear_static_value:
        case Kind::specialization_outside_home:
        case Kind::specialization_orphan:
        case Kind::specialization_forward_declaration:
        case Kind::base_namespace_declaration:
        case Kind::base_namespace_using_directive:
        case Kind::fresh_deduced_brand:
        case Kind::fresh_named_brand:
        case Kind::linear_self_move:
        case Kind::thread_bound_static:
        case Kind::loan_key_static:
        case Kind::escaped_borrow:
        case Kind::stored_borrow:
        case Kind::static_borrow:
        case Kind::stale_borrow:
        case Kind::two_names:
        case Kind::number_borrow:
        case Kind::moved_use:
        case Kind::route_downcast:
            return true;
        default:
            return false;
    }
}

// True when a rule of the families declaration property (declaration.cpp),
// expression shape (expression.cpp), owner (owner.cpp), home (home.cpp),
// specialization home (specialization.cpp), definition home (definition.cpp)
// and linear (linear.cpp) gives the kind, or the rule door-unit (include.cpp).  Such a finding is an
// error only in the mode error, no opt-out region covers it, and no enforce
// mode changes it.  The module of its rule judges it against the ledger of the
// rule.  plugin.cpp reports each such line in one way (report_family).  A
// kind of the rule specialization-home that is an error in each mode
// (is_each_mode_kind) is no family kind, and only its record is.
inline bool is_family_kind(Kind kind) {
    if (is_each_mode_kind(kind)) {
        return false;
    }
    switch (rule_of(kind)) {
        case Rule::door_unit:
        case Rule::mint:
        case Rule::permission_storage:
        case Rule::escape_doors:
        case Rule::stub_discipline:
        case Rule::process_wide_state:
        case Rule::lifetime_twin:
        case Rule::witness_roster:
        case Rule::proof_routes:
        case Rule::padded_list:
        case Rule::refined_pre_subsumption:
        case Rule::syscalls:
        case Rule::home:
        case Rule::owners:
        case Rule::must_consume:
        case Rule::linear_containment:
        case Rule::linear_capture:
        case Rule::drop_door:
        case Rule::linear_forge:
        case Rule::brand_escape:
        case Rule::brand_reentry:
        case Rule::specialization_home:
        case Rule::definition_home:
        case Rule::library_records:
            return true;
        default:
            return false;
    }
}

// True when a line of a family kind is a record: a fact for a reader of the
// records, and no finding of its rule.  The record of a mint, the record of an
// alias of a class with a member mint, the line of a grant set that the unit
// compared, a site that a home row admits (at-home), a linear-door row that
// the unit read (door), a template with the open mark (open-extension), the
// five records of the rule definition-home, and each record of the library
// code.
inline bool is_record_kind(Kind kind) {
    switch (kind) {
        case Kind::mint_record:
        case Kind::mint_alias:
        case Kind::grant_compared:
        case Kind::home_at_home:
        case Kind::linear_door:
        case Kind::specialization_open_extension:
        case Kind::definition_declared:
        case Kind::definition_defined:
        case Kind::definition_header:
        case Kind::definition_homed:
        case Kind::definition_body:
        case Kind::library_inlined:
        case Kind::library_call:
        case Kind::library_reference:
        case Kind::library_symbol:
            return true;
        default:
            return false;
    }
}

// The two kinds of a line of the report that the rule quarantine gives for
// each rule: a finding inside an opt-out region, and the region itself.
inline constexpr const char* kOptedOutKind = "opted-out";
inline constexpr const char* kRegionKind = "region";

// One kind of one rule, for the table that plugin.cpp writes for the
// argument kinds=PATH.
struct RuleKind {
    const char* rule;
    const char* kind;
};

// Each kind that the plugin can give, with its rule.  A finding of the kind
// replace-pending has the entry of its admit row after the kind and a colon.
// The records of the library code have no rule, and the table does not hold
// their kinds (the rules and the kinds).
inline constexpr RuleKind kRuleKinds[] = {
    {"quarantine", "std-entity"},
    {"quarantine", "std-object"},
    {"quarantine", "c-library-object"},
    {"quarantine", "raw-pointer-object"},
    {"quarantine", "raw-function-pointer"},
    {"quarantine", "c-array-object"},
    {"quarantine", "long-double"},
    {"quarantine", "raw-new-delete"},
    {"quarantine", "c-library-call"},
    {"quarantine", "foreign-symbol"},
    {"quarantine", "compiler-builtin"},
    {"quarantine", "inline-asm"},
    {"quarantine", "assert-expansion"},
    {"quarantine", "layer-header"},
    {"quarantine", "door-header"},
    {"quarantine", "upward-include"},
    {"quarantine", "replace-pending"},
    {"quarantine", "base-std-entity"},
    {"quarantine", "base-std-object"},
    {"quarantine", "base-c-library-object"},
    {"quarantine", "base-c-library-call"},
    {"quarantine", "forged-tag"},
    {"quarantine", "enum-cast"},
    {"quarantine", "raw-size-arithmetic"},
    {"quarantine", "opted-out"},
    {"quarantine", "region"},
    {"contract-specifier", "contract-specifier"},
    {"binding-hook", "binding-hook"},
    {"borrow-match", "borrow-match"},
    {"detsafe-ledger", "sealed-include"},
    {"detsafe-ledger", "sealed-name"},
    {"heavy-include", "heavy-include"},
    {"heavy-include", "unmeasured-header"},
    {"layer-boundary", "upward-name"},
    {"door-unit", "header-door"},
    {"door-unit", "mixed-headers"},
    {"contract-semantic", "contract-semantic"},
    {"fast-math-override", "fast-math-override"},
    {"mint", "mint"},
    {"mint", "mint-alias"},
    {"mint", "mint-not-nodiscard"},
    {"mint", "mint-not-noexcept"},
    {"mint", "mint-unconstrained"},
    {"mint", "mint-unfit-context"},
    {"permission-storage", "permission-member"},
    {"permission-storage", "static-permission"},
    {"escape-doors", "bare-door"},
    {"escape-doors", "hatch"},
    {"escape-doors", "public-member"},
    {"escape-doors", "unread-surface"},
    {"stub-discipline", "marker-without-stub"},
    {"stub-discipline", "stub-without-marker"},
    {"process-wide-state", "unmarked-static"},
    {"process-wide-state", "marker-in-template"},
    {"process-wide-state", "marker-internal-linkage"},
    {"process-wide-state", "marker-not-inline"},
    {"process-wide-state", "marker-without-object"},
    {"process-wide-state", "thread-bound-static"},
    {"process-wide-state", "loan-key-static"},
    {"lifetime-twin", "missing-twin"},
    {"lifetime-twin", "missing-mark"},
    {"lifetime-twin", "unmarked-store"},
    {"lifetime-twin", "mark-mismatch"},
    {"view-escape", "escaped-borrow"},
    {"view-escape", "stored-borrow"},
    {"view-escape", "static-borrow"},
    {"view-escape", "stale-borrow"},
    {"view-escape", "two-names"},
    {"view-escape", "number-borrow"},
    {"view-escape", "moved-use"},
    {"witness-roster", "unrostered-witness"},
    {"proof-routes", "union"},
    {"proof-routes", "pointer-cast"},
    {"proof-routes", "allocator"},
    {"proof-routes", "function-specialization"},
    {"proof-routes", "member-pointer-specialization"},
    {"proof-routes", "friend-template-specialization"},
    {"proof-routes", "explicit-instantiation"},
    {"proof-routes", "raw-allocation"},
    {"proof-routes", "synchronized-friend"},
    {"proof-routes", "niche-access"},
    {"proof-routes", "downcast"},
    {"padded-list", "padded-alias"},
    {"padded-list", "padded-member"},
    {"padded-list", "padded-return"},
    {"padded-list", "padded-parameter"},
    {"refined-pre-subsumption", "retest"},
    {"syscalls", "not-granted"},
    {"syscalls", "not-issued"},
    {"syscalls", "wrong-helper"},
    {"syscalls", "unread-grant"},
    {"syscalls", "compared"},
    {"syscalls", "raw-syscall"},
    {"syscalls", "outside-door"},
    {"syscalls", "denied-syscall"},
    {"home", "outside-home"},
    {"home", "federation-outside-home"},
    {"home", "owner-outside-home"},
    {"home", "combine-outside-home"},
    {"home", "second-body"},
    {"home", "derived-name"},
    {"home", "away-from-arguments"},
    {"home", "open-read"},
    {"home", "at-home"},
    {"owners", "lifetime-start"},
    {"owners", "door-use"},
    {"owners", "testing-use"},
    {"owners", "detail-use"},
    {"owners", "unchecked-use"},
    {"owners", "access-alias"},
    {"owners", "access-reflection"},
    {"owners", "member-splice"},
    {"owners", "open-static-member"},
    {"owners", "walked-return"},
    {"must-consume", "unconsumed"},
    {"must-consume", "unconsumed-on-path"},
    {"must-consume", "double-consume"},
    {"must-consume", "use-after-consume"},
    {"must-consume", "assign-over-live"},
    {"must-consume", "self-move"},
    {"must-consume", "discarded-temporary"},
    {"must-consume", "unanalyzed"},
    {"must-consume", "door"},
    {"must-consume", "option-unconsumed"},
    {"must-consume", "option-discarded"},
    {"must-consume", "option-known-full"},
    {"must-consume", "option-known-empty"},
    {"must-consume", "option-static"},
    {"must-consume", "static-linear"},
    {"must-consume", "borrow-move-out"},
    {"must-consume", "closure-move-out"},
    {"must-consume", "capture-unconsumed"},
    {"must-consume", "ungated-body"},
    {"linear-containment", "pinned-holder"},
    {"linear-containment", "copyable-holder"},
    {"linear-containment", "library-holder"},
    {"linear-capture", "reference-capture"},
    {"drop-door", "untracked-assignment"},
    {"drop-door", "destroy"},
    {"linear-forge", "sealed-union"},
    {"linear-forge", "unsealed-lifetime"},
    {"brand-escape", "escaped-return"},
    {"brand-escape", "escaped-member"},
    {"brand-escape", "escaped-static"},
    {"brand-escape", "escaped-container"},
    {"brand-escape", "escaped-function-pointer"},
    {"brand-escape", "escaped-alias"},
    {"brand-escape", "scope-static"},
    {"brand-escape", "scope-return"},
    {"brand-escape", "arena-member"},
    {"brand-escape", "epoch-member"},
    {"brand-escape", "epoch-static"},
    {"brand-reentry", "reentry"},
    {"specialization-home", "specialization"},
    {"specialization-home", "orphan"},
    {"specialization-home", "forward-declaration"},
    {"specialization-home", "open-extension"},
    {"base-namespace", "declaration"},
    {"base-namespace", "using-directive"},
    {"fresh-brand", "deduced-brand"},
    {"fresh-brand", "named-brand"},
    {"definition-home", "friend"},
    {"definition-home", "elsewhere"},
    {"definition-home", "undefined"},
};

// True when the entity is part of the key of a finding: two findings of such
// a kind at one place, with different entities, are two findings.  Each other
// kind has one finding for each place.
inline bool is_name_kind(Kind kind) {
    switch (kind) {
        case Kind::std_entity:
        case Kind::c_library_call:
        case Kind::base_std_entity:
        case Kind::base_c_library_call:
        case Kind::foreign_symbol:
        case Kind::compiler_builtin:
        case Kind::layer_header:
        case Kind::door_header:
        case Kind::upward_include:
        case Kind::replace_pending:
        case Kind::sealed_include:
        case Kind::sealed_name:
        case Kind::heavy_include:
        case Kind::unmeasured_header:
        case Kind::upward_name:
        case Kind::contract_semantic:
        case Kind::fast_math_override:
        case Kind::specialization_outside_home:
        case Kind::specialization_orphan:
        case Kind::specialization_forward_declaration:
        case Kind::base_namespace_declaration:
        case Kind::base_namespace_using_directive:
        case Kind::brand_scope_static:
        case Kind::brand_scope_return:
        case Kind::brand_arena_member:
        case Kind::brand_epoch_member:
        case Kind::brand_epoch_static:
        case Kind::linear_option_unconsumed:
        case Kind::linear_option_discarded:
        case Kind::linear_option_known_full:
        case Kind::linear_option_known_empty:
        case Kind::linear_option_static:
        case Kind::linear_static_value:
        case Kind::fresh_deduced_brand:
        case Kind::fresh_named_brand:
            return true;
        default:
            return is_family_kind(kind);
    }
}

inline bool is_include_kind(Kind kind) {
    return kind == Kind::layer_header || kind == Kind::door_header || kind == Kind::upward_include;
}

struct Place {
    FileClass file_class = FileClass::outside;
    const FileEntry* file = nullptr;
    int line = 0;
    int column = 0;
    location_t spelling = UNKNOWN_LOCATION;
};

struct Finding {
    Kind kind = Kind::contract_specifier;
    // The admit row of a finding of the kind replace-pending, or null.
    const AdmitRow* pending = nullptr;
    const FileEntry* file = nullptr;
    int line = 0;
    int column = 0;
    // The spelling location, or for a contract specifier the location of the
    // tree, so that a diagnostic also names the macro expansion.
    location_t spelling = UNKNOWN_LOCATION;
    std::string entity;
};

// A finding that a check holds until its answer is final (the waiting checks).
struct HeldFinding {
    Kind kind = Kind::contract_specifier;
    const AdmitRow* pending = nullptr;
    Place place;
    std::string entity;
};

// The kind of a finding as the report spells it: the name of its kind, and
// for the kind replace-pending also the entry of its admit row.
inline std::string kind_text(const Finding& finding) {
    return finding.pending != nullptr ? finding.pending->pending_kind : std::string(kind_name(finding.kind));
}

struct Region {
    const FileEntry* file = nullptr;
    int begin_line = 0;
    int end_line = 0;  // zero while the region is open
    location_t begin = UNKNOWN_LOCATION;
    location_t use = UNKNOWN_LOCATION;  // the use of the begin macro in the file, at begin_line
    std::string reason;
};

// ── The state of one unit ───────────────────────────────────────────────

// An #include directive of a base or a quarantined file whose target the
// plugin does not know yet.
struct PendingInclude {
    bool is_set = false;
    Place place;  // the directive
    std::string spelled;  // the name inside the delimiters
    bool is_angle = false;
    bool is_next = false;  // an #include_next directive
    // The directory of the search chain after the one where libcpp found the
    // includer, where an #include_next starts (search_path_head of libcpp), and
    // whether libcpp found the includer in a directory of a chain at all.  The
    // directory is null when the chain has no directory after it.
    cpp_dir* next_directory = nullptr;
    bool has_next_directory = false;
};

// An #include directive of a header of the C library in a door unit, and its
// target when the door admission resolved it (the door admission).
struct LibraryInclude {
    PendingInclude directive;  // place.file is the includer
    const FileEntry* target = nullptr;
    bool is_resolved = false;
};

// The include closure of the door headers of one door file, and the count of
// the library directives that it read.
struct DoorClosure {
    std::unordered_set<const FileEntry*> files;
    std::size_t include_count = 0;
    bool is_built = false;
};

// The library classes and enumerations that a type holds: the first one that
// no admit row admits, and the first one that a row with `until` admits, with
// that row.
struct LibraryClasses {
    tree refused = NULL_TREE;
    tree pending = NULL_TREE;
    const AdmitRow* pending_row = nullptr;
    // The refused class sits in a function type, which makes no object, so
    // the declaration names the class and holds no object of it.
    bool is_refused_name = false;

    // Keeps the first refused and the first pending class of the two.
    void add(const LibraryClasses& other) {
        if (refused == NULL_TREE) {
            refused = other.refused;
            is_refused_name = other.is_refused_name;
        }
        if (pending == NULL_TREE) {
            pending = other.pending;
            pending_row = other.pending_row;
        }
    }
    [[nodiscard]] bool is_full() const { return refused != NULL_TREE && pending != NULL_TREE; }
};

// One #include directive of a base or a quarantined file whose target the
// plugin knows: the file of the directive, its target and its place.
struct IncludeEdge {
    const FileEntry* from = nullptr;
    const FileEntry* to = nullptr;
    Place directive;
};

// A reference of the code to a declaration of a namespace of a seal row, at
// a place in a base or a quarantined file.  The report judges it when it
// knows the include closure of each seal root (include.cpp, the seals).
struct SealedReference {
    Place place;
    std::string scope;  // the namespace of the declaration, such as crucible::ledger
    std::string entity;
};

// The facts of a namespace at the top of the global namespace, for each
// reference to a declaration in it (include.cpp, facts_of_top): the rank of
// its project root or -1, and whether a seal row names a namespace in it.
struct TopFacts {
    int rank = -1;
    bool is_sealed_root = false;
};

// A use of a function or a variable of C language linkage that a file of the
// root declares, at a place in a quarantined file.  The DECL_UID names the
// declaration, because a garbage collection can free a tree before the report.
struct ForeignUse {
    unsigned uid = 0;
    Place place;
    std::string entity;
};

using IncludeCallback = void (*)(cpp_reader*, location_t, const unsigned char*, const char*, int, const cpp_token**);
using MacroCallback = void (*)(cpp_reader*, location_t, cpp_hashnode*);
using FileChangeCallback = void (*)(cpp_reader*, const line_map_ordinary*);

// The library classes of a type for each use: the type of a parameter, or
// each other use.  An admit row with the restriction `parameters` admits its
// class only as the type of a parameter.
enum class Use : std::uint8_t {
    other,
    parameter,
};

// The state of one translation unit.
struct State {
    std::string plugin_name;
    std::string root;  // the real path of the source root, without a final '/'
    std::string build;  // the real path of the build directory, or empty
    // The header of include/ of the argument sentinel, relative to the root,
    // or empty, and the real path of the main file of the unit (the sentinel).
    std::string sentinel;
    std::string main_real;
    // Each header of include/ that the list of the argument not-standalone
    // names, relative to the root, such as include/crucible/ledger/ProbeSupport.h
    // (the sentinel).
    std::unordered_set<std::string> not_standalone_headers;
    // Each count row above zero of the ledger of each rule of
    // kCountedLineRules under the root, as "RULE KIND DIRECTORY" (the counted
    // lines of plugin.cpp).
    std::unordered_set<std::string> counted_rows;
    bool was_reported = false;
    RuleTable table;

    std::string out_dir;
    std::string stamps_dir;
    std::string stamp;
    bool is_error_mode = false;
    // The threshold of the rule padded-list (the argument padded-list-limit of
    // plugin.cpp): a list of more elements than it gives a line, and a list of
    // fewer or the same number gives none (declaration.cpp, the rule
    // padded-list).
    std::uint64_t padded_list_limit = 0;

    // One entry for each real path.  The empty path holds the entry of each
    // scratch buffer.  A node of an unordered map keeps its address, so the
    // pointers of `files` and `unclassified` stay valid.
    std::unordered_map<std::string, FileEntry> entries;
    std::unordered_map<const char*, const FileEntry*> files;  // by the file name of a line map
    std::vector<const FileEntry*> unclassified;
    std::vector<Finding> findings;
    std::unordered_set<std::string> finding_keys;
    std::vector<Region> regions;

    // The waiting checks: the findings of the check in progress, or null, and
    // whether the front end parsed the unit.
    std::vector<HeldFinding>* held_findings = nullptr;
    bool is_unit_parsed = false;

    // The admit row of each name entry, and of each header entry by its name.
    std::unordered_map<std::string, const AdmitRow*> admitted_names;
    std::unordered_map<std::string, const AdmitRow*> admitted_headers;
    // The admit row of each file that an #include of an admitted header
    // entered, by its real path, and the row of the last directive when it
    // names an admitted header.
    std::unordered_map<std::string, const AdmitRow*> admitted_header_paths;
    const AdmitRow* admitted_header_pending = nullptr;

    // The include rules.
    IncludeCallback previous_include = nullptr;
    PendingInclude pending;
    // The include closure (include.cpp, the seals): each directive whose
    // target the plugin knows, and each reference to a declaration of a
    // sealed namespace.
    std::vector<IncludeEdge> include_edges;
    std::vector<SealedReference> sealed_references;
    // The door admission (the door admission): for each source file of the
    // unit that a door row names as its owner, the target of each include of
    // its own door header.  In a unit whose main file is such a door, each
    // directive of a header of the C library by its includer, and the
    // closure of the door headers of each door file.
    std::unordered_map<const FileEntry*, std::vector<const FileEntry*>> door_entries;
    std::unordered_map<const FileEntry*, std::vector<LibraryInclude>> library_includes;
    std::size_t library_include_count = 0;
    std::unordered_map<const FileEntry*, DoorClosure> door_closures;
    bool is_door_unit_known = false;
    bool is_door_unit = false;
    // The facts of each top namespace that a reference named.  The key is a
    // tree, so the collection hook clears the cache.
    std::unordered_map<tree, TopFacts> top_facts;

    // The unit facts (unit.cpp): the command line defines
    // CRUCIBLE_CONTRACT_SEMANTIC_IGNORE, and the DECL_UID of each function
    // whose optimize options the plugin read.
    bool is_ignore_defined = false;
    std::unordered_set<unsigned> optimized_functions;

    // The foreign symbols: the DECL_UID of each function and variable of C
    // language linkage that the unit defines, and each use in a quarantined
    // file of such a symbol that a file of the root declares.  The report
    // judges each use when it knows each definition of the unit.
    std::unordered_set<unsigned> defined_c_symbols;
    std::vector<ForeignUse> foreign_uses;

    // The provenance: the callback of the front end, the start of the main
    // file, and the location of the last #include directive, which the entry
    // of its target follows.
    FileChangeCallback previous_file_change = nullptr;
    bool is_main_started = false;
    location_t include_directive = UNKNOWN_LOCATION;

    // The expansions of assert.
    MacroCallback previous_used = nullptr;

    // The family declaration property (declaration.cpp, the family).
    // DECL_UID keys the facts of a body that PLUGIN_PRE_GENERICIZE reads,
    // because a garbage collection can free a tree before the walk.
    std::unordered_set<unsigned> defined_functions;  // each mint that the unit defines
    std::unordered_set<unsigned> projection_bodies;  // each mint whose body is a borrow projection

    // Caches keyed by tree.  A garbage collection can free a tree and reuse
    // its address, so each collection clears them.  Nothing depends on them
    // for correctness: a finding is recorded one time for each place.
    // The first three hold one map for each Use.  A type walk visits each
    // type one time with these maps, also when a type tree shares its
    // subtrees, so a walk stays linear in the distinct types.
    std::unordered_map<tree, LibraryClasses> library_class_of[2];
    // The answers in a file of the language, which has admit rows of its own.
    std::unordered_map<const FileEntry*, std::unordered_map<tree, LibraryClasses>> language_class_of[2];
    std::unordered_map<tree, const AdmitRow*> admitting_row_of[2];
    // The answer of unnamed_bit_parts (library.cpp) for each class and union.
    std::unordered_map<tree, std::uint8_t> unnamed_bit_parts_of;
    // The locations of the local variables that a placeholder declares in
    // each function pattern (declaration.cpp, placeholder_locals_of).
    std::unordered_map<tree, std::unordered_set<location_t>> placeholder_locals;
    std::unordered_map<tree, bool> default_argument_of;
    // The declarations that a walk read.  After a clear, a later walk reads a
    // declaration again and gives the same findings.  Only the event of a body
    // keeps the facts of a door (expression.cpp, the grants), and each body
    // has one such event, so a second walk adds no fact.
    std::unordered_set<tree> walked;
    // The trees that the walk of the contract rule visited.
    std::unordered_set<tree> contract_walked;
};

inline State state;

// ── Paths and places ────────────────────────────────────────────────────

inline bool has_prefix(const std::string& text, const std::string& prefix) {
    return text.size() >= prefix.size() && text.compare(0, prefix.size(), prefix) == 0;
}

inline std::string real_path(const char* path) {
    std::string resolved(PATH_MAX + 1, '\0');
    if (::realpath(path, resolved.data()) == nullptr) {
        return {};
    }
    resolved.resize(std::strlen(resolved.c_str()));
    return resolved;
}

// A path of a row holds a file: a directory holds each file under it, and a
// file path holds that file only.
inline bool row_holds(const std::string& path, const std::string& relative) {
    return !path.empty() && path.back() == '/' ? has_prefix(relative, path) : relative == path;
}

// The class, the layer and the enforce mode of a file of the root or of the
// build directory.  The longest path decides.  Complexity: O(rows).
inline void classify_by_table(FileEntry& entry) {
    std::size_t best_length = 0;
    bool is_found = false;
    for (std::size_t index = 0; index < state.table.layers.size(); ++index) {
        for (const std::string& path : state.table.layers[index].paths) {
            if (row_holds(path, entry.relative) && (!is_found || path.size() > best_length)) {
                entry.file_class = FileClass::base;
                entry.layer = static_cast<int>(index);
                best_length = path.size();
                is_found = true;
            }
        }
    }
    for (const std::string& path : state.table.quarantines) {
        if (row_holds(path, entry.relative) && (!is_found || path.size() > best_length)) {
            entry.file_class = FileClass::quarantined;
            entry.layer = -1;
            best_length = path.size();
            is_found = true;
        }
    }
    for (const ExemptRow& row : state.table.exempts) {
        for (const std::string& path : row.paths) {
            if (row_holds(path, entry.relative) && (!is_found || path.size() > best_length)) {
                entry.file_class = FileClass::exempt;
                entry.layer = -1;
                best_length = path.size();
                is_found = true;
            }
        }
    }
    if (!is_found) {
        entry.file_class = FileClass::unclassified;
    }
    std::size_t language_length = 0;
    for (const LanguageRow& row : state.table.languages) {
        for (const std::string& path : row.paths) {
            if (entry.file_class == FileClass::base && row_holds(path, entry.relative)
                && path.size() > language_length) {
                entry.language_layer = row.layer;
                language_length = path.size();
            }
        }
    }
    // The longest path decides each mode.  For the include kinds, a row of the
    // scope include of the same path decides before a row of the scope all.
    std::size_t mode_length = 0;
    bool has_mode = false;
    std::size_t include_length = 0;
    bool has_include_mode = false;
    bool is_include_row_decided = false;
    for (const EnforceRow& row : state.table.enforces) {
        if (!row_holds(row.path, entry.relative)) {
            continue;
        }
        if (!row.is_include_scope && (!has_mode || row.path.size() > mode_length)) {
            entry.is_error_mode = row.is_error;
            mode_length = row.path.size();
            has_mode = true;
        }
        bool is_longer = !has_include_mode || row.path.size() > include_length;
        bool is_same_and_narrower =
            has_include_mode && row.path.size() == include_length && row.is_include_scope && !is_include_row_decided;
        if (is_longer || is_same_and_narrower) {
            entry.is_include_error_mode = row.is_error;
            include_length = row.path.size();
            has_include_mode = true;
            is_include_row_decided = row.is_include_scope;
        }
    }
    for (const GrantRow& grant : state.table.grants) {
        if (grant.file == entry.relative) {
            entry.grant = &grant;
        }
        for (const std::string& door : grant.doors) {
            if (door == entry.relative) {
                entry.grant_door = &grant;
            }
        }
    }
    entry.is_sentinel =
        entry.file_class == FileClass::base
        && ((!state.sentinel.empty() && entry.relative == state.sentinel) || entry.real == state.main_real);
    entry.cannot_compile_alone = state.not_standalone_headers.count(entry.relative) != 0;
}

// True when RESOLVED is a file of the build directory.  A build directory that
// holds the source root, or is the root, names no generated file, because
// each file of the root would be one.
inline bool is_build_file(const std::string& resolved) {
    return !state.build.empty() && !resolved.empty() && has_prefix(resolved, state.build + "/")
        && !has_prefix(state.root + "/", state.build + "/");
}

// The entry of one real path, made and kept on the first request.  The first
// request also resolves the main file of the unit, so classify_by_table knows
// the base main file (the sentinel).
inline const FileEntry& entry_of_real_path(const std::string& resolved) {
    auto found = state.entries.find(resolved);
    if (found != state.entries.end()) {
        return found->second;
    }
    if (state.main_real.empty() && main_input_filename != nullptr) {
        state.main_real = real_path(main_input_filename);
    }
    FileEntry entry;
    entry.real = resolved;
    if (is_build_file(resolved)) {
        entry.relative = std::string(kBuildPrefix) + resolved.substr(state.build.size() + 1);
        classify_by_table(entry);
    } else if (!resolved.empty() && has_prefix(resolved, state.root + "/")) {
        entry.relative = resolved.substr(state.root.size() + 1);
        classify_by_table(entry);
    }
    const FileEntry& stored = state.entries.emplace(resolved, std::move(entry)).first->second;
    if (stored.file_class == FileClass::unclassified) {
        state.unclassified.push_back(&stored);
    }
    return stored;
}

// The entry of the file name FILE.  The line map keeps one name string for
// each file, and successive calls usually ask one file, so the last name and
// its entry answer most calls before the map does.  An entry stays in
// state.entries to the end of the unit, so the last entry stays valid.
inline const FileEntry& classify_file(const char* file) {
    static const char* last_name = nullptr;
    static const FileEntry* last_entry = nullptr;
    if (file != nullptr && file == last_name) {
        return *last_entry;
    }
    const FileEntry* entry = nullptr;
    auto found = state.files.find(file);
    if (found != state.files.end()) {
        entry = found->second;
    } else {
        std::string resolved = file != nullptr ? real_path(file) : std::string{};
        entry = &entry_of_real_path(resolved);
        state.files.emplace(file, entry);
    }
    if (file != nullptr) {
        last_name = file;
        last_entry = entry;
    }
    return *entry;
}

// True when the token at LOCATION is spelled in a library file: a file outside
// the source root, also a header that -I names and no system flag marks, such
// as the header of a third-party library.  A file under the root is never a
// library file: -isystem and #pragma GCC system_header do not make it one, so
// the rules and the walks read it as each other file of the tree.  A scratch
// buffer, <built-in> and <command-line> have no real path, and they are
// library files only in a system header, so a token that a macro of the tree
// pastes stays a token of the tree.
inline bool in_library_file_at(location_t location) {
    const line_map_ordinary* map = nullptr;
    linemap_resolve_location(line_table, location, LRK_SPELLING_LOCATION, &map);
    const char* file = map != nullptr ? ORDINARY_MAP_FILE_NAME(map) : nullptr;
    const FileEntry* entry = file != nullptr ? &classify_file(file) : nullptr;
    if (entry != nullptr && entry->file_class == FileClass::outside && !entry->real.empty()) {
        return true;
    }
    return (entry == nullptr || entry->file_class == FileClass::outside) && in_system_header_at(location);
}

// The place of a location is its spelling location.  When the file that
// spells it owns no place in SCOPE, as a system header owns none, the place is
// the expansion point of that macro, one level at a time.  A macro of fixy
// therefore owns what it spells, and a quarantined file owns each system macro
// that it uses.  An unclassified file owns a place only in the scope of the
// tree.
inline Place place_of(location_t location, Scope scope) {
    Place place;
    if (location == UNKNOWN_LOCATION || location <= BUILTINS_LOCATION) {
        return place;
    }
    location_t current = location;
    for (int depth = 0; depth < kMacroDepth; ++depth) {
        location_t spelled = linemap_resolve_location(line_table, current, LRK_SPELLING_LOCATION, nullptr);
        expanded_location where = expand_location(spelled);
        if (where.file != nullptr) {
            const FileEntry& entry = classify_file(where.file);
            if (owns_place(entry.file_class, scope)) {
                place.file_class = entry.file_class;
                place.file = &entry;
                place.line = where.line;
                place.column = where.column;
                place.spelling = spelled;
                return place;
            }
        }
        if (!linemap_location_from_macro_expansion_p(line_table, current)) {
            return place;
        }
        const line_map* map = linemap_lookup(line_table, current);
        current = linemap_unwind_toward_expansion(line_table, current, &map);
    }
    return place;
}

// True when the use at LOCATION is a use of DECL that its door admits (the
// door admission): the use is in a door file, and the file of DECL is in the
// include closure of a door header that the file owns (include.cpp).
bool is_door_admitted(location_t location, tree decl);

// True when the front end gave DECL no type after an error.  The walks of the
// end of a unit also run after a compile error (the hooks of the unit of
// plugin.cpp), and they skip such a declaration.
inline bool is_erroneous_decl(tree decl) {
    return decl == error_mark_node || (DECL_P(decl) && TREE_TYPE(decl) == error_mark_node);
}

inline bool is_quarantined(location_t location) {
    return place_of(location, Scope::quarantine).file_class == FileClass::quarantined;
}

// True when the rule of the library names reads ENTRY with the admit rows of
// the language: a file of the language, and a base file in its sentinel unit
// (the base kinds).  is_sentinel holds only for a base file.
inline bool is_read_as_language(const FileEntry& entry) { return entry.language_layer >= 0 || entry.is_sentinel; }

// The file that holds PLACE when the rule of the library names reads it with
// the admit rows of the language (is_read_as_language), or null.
inline const FileEntry* language_of(const Place& place) {
    return place.file != nullptr && is_read_as_language(*place.file) ? place.file : nullptr;
}

// The file of language_of that holds the place of LOCATION, or null.
inline const FileEntry* language_file_of(location_t location) {
    return language_of(place_of(location, Scope::quarantine));
}

// The kind of a finding of the rule of the library names at PLACE: KIND in a
// file of the language and in a quarantined file, and its base kind in each
// other base file (the base kinds).
inline Kind language_kind(Kind kind, const Place& place) {
    if (place.file == nullptr || place.file->file_class != FileClass::base || place.file->language_layer >= 0) {
        return kind;
    }
    switch (kind) {
        case Kind::std_entity:
            return Kind::base_std_entity;
        case Kind::std_object:
            return Kind::base_std_object;
        case Kind::c_library_object:
            return Kind::base_c_library_object;
        case Kind::c_library_call:
            return Kind::base_c_library_call;
        default:
            return kind;
    }
}

// True when the walks of the declarations and of the bodies read the file of
// PLACE in this unit: a quarantined file, a file of the language, and a base
// file in its sentinel unit (the sentinel).
inline bool is_walked_file(const Place& place) {
    return place.file_class == FileClass::quarantined || language_of(place) != nullptr;
}

// A walked file gets a walk.  A declaration that a macro expansion makes can
// hold tokens that a quarantined file spells, even when the name token is
// spelled elsewhere.  PLACE is the place of LOCATION in the scope quarantine.
inline bool is_worth_a_walk_at(const Place& place, location_t location) {
    return is_walked_file(place)
        || (location > BUILTINS_LOCATION && !in_library_file_at(location)
            && linemap_location_from_macro_expansion_p(line_table, location));
}

inline bool is_worth_a_walk(location_t location) {
    return is_worth_a_walk_at(place_of(location, Scope::quarantine), location);
}

// True when a finding of a rule with a base scope counts at PLACE in this
// unit: in a quarantined file, and in a base file only in its sentinel unit
// (the sentinel).
inline bool counts_in_unit(const Place& place) {
    return place.file_class == FileClass::quarantined
        || (place.file_class == FileClass::base && place.file != nullptr && place.file->is_sentinel);
}

// ── The record of a finding ─────────────────────────────────────────────

// One finding for each kind and place.  Two names at one place, such as a type
// and its member function in one expression, are two findings, and so are two
// headers that one place includes (is_name_kind).  PENDING is the admit row of
// a finding of the kind replace-pending, or null.  The finding of a check in
// progress waits for the end of that check (the waiting checks).  A place that
// no file of the scope owns has no line in a report, so it gives no finding.
inline void add_finding(Kind kind, const AdmitRow* pending, const Place& place, const std::string& entity) {
    if (place.file == nullptr) {
        return;
    }
    if (state.held_findings != nullptr) {
        state.held_findings->push_back(HeldFinding{kind, pending, place, entity});
        return;
    }
    std::string kind_spelling = pending != nullptr ? pending->pending_kind : std::string(kind_name(kind));
    std::string key = kind_spelling + ' ' + place.file->relative + ':' + std::to_string(place.line) + ':'
                    + std::to_string(place.column) + (is_name_kind(kind) ? ' ' + entity : std::string{});
    if (!state.finding_keys.insert(key).second) {
        return;
    }
    Finding finding;
    finding.kind = kind;
    finding.pending = pending;
    finding.file = place.file;
    finding.line = place.line;
    finding.column = place.column;
    finding.spelling = place.spelling;
    finding.entity = entity;
    state.findings.push_back(std::move(finding));
}

// ── The waiting checks ──────────────────────────────────────────────────

// A check of a class, of an object or of a type of a body reads the classes that
// a type reaches.  A class behind a pointer or in a type argument can be
// incomplete at that time, and the unit can complete it later.  Such a check is
// open, and it waits: it holds its findings, and the end of the unit runs it
// again, where each class that the unit completes is complete (plugin.cpp,
// run_waiting_checks).  Only the last run gives the findings.

// The trees that a check reads: a class, a declaration or a type, and the
// function that holds it, or null.  A check holds each other tree that it reads
// through them.
struct CheckSubject {
    tree subject = NULL_TREE;
    tree function = NULL_TREE;
};

// Runs CHECK about SUBJECT, and runs it again at the end of the unit when it is
// open.  CHECK holds its facts by value.  A check that runs inside another check
// waits by itself.
void check_or_wait(CheckSubject subject, const std::function<void()>& check);

// Calls ASK, and returns true when ASK reached a part that it cannot read.  The
// check in progress does not wait for that part.
template <typename Ask>
bool is_open_question(Ask ask) {
    unsigned const outer_parts = std::exchange(unread_parts, 0U);
    ask();
    return std::exchange(unread_parts, outer_parts) != 0;
}

// Runs CHECK about SUBJECT at the end of the unit.
void check_at_end(CheckSubject subject, std::function<void()> check);

// The copy of a body that waits, for a family whose tables hold trees of the
// body (the kept bodies of plugin.cpp).
struct BodyCopy {
    // Adds the nodes of the body to the twins.
    std::function<void()> add_body;
    // Each node of the body, after add_body, and of each expression that copy_of
    // copied, with its twin in the copy.  A node that the body holds at two places
    // has two twins.
    std::vector<std::pair<tree, tree>> twins;
    // The copy of an expression that is no part of the body, or of a local or a
    // parameter, with the locals and the parameters of the copy.  The plugin
    // holds it to the end of the unit.
    std::function<tree(tree)> copy_of;
};

// How a family reads a body.
struct BodyReader {
    // The reading.
    void (*read)(tree function) = nullptr;
    // A reading that takes an open question as each of its answers at once, or
    // null.  It returns true when an answer can give a fact.  A wide reading with
    // no finding and no fact shows that no answer gives one.
    bool (*read_wide)(tree function) = nullptr;
    // Keeps the facts of the body that the family holds in tables of its own
    // with the copy, or null.
    void (*keep_facts)(tree function, BodyCopy& copy) = nullptr;
};

// Reads the body of FUNCTION with READER, at PLUGIN_PRE_GENERICIZE.  An open
// reading waits too, unless a wide reading shows that no answer matters.  The
// front end changes the body in place after that event, so the plugin keeps a
// copy of the body as it is there.  The end of the unit gives the copy to
// FUNCTION and reads it again (plugin.cpp, the kept bodies).  Returns true when
// the reading waits.
bool read_or_keep_body(tree function, const BodyReader& reader);

// True in a check or a reading that the end of the unit runs again.  A check
// that records a fact in a table of its own records none then.  The count of
// the unread parts rises at each part that the run cannot read, so the answer
// can change from false to true in the middle of a run, and it is final only
// after the last question of the run.  So a caller asks at the end of its run,
// after each question: read_body of escape.cpp after the walk of the
// parameters, and read_body of live.cpp after read_live.
inline bool is_run_again() { return unread_parts != 0 && !state.is_unit_parsed; }

// The macro assert of a system header outside the root.  A file under the
// root that marks itself as a system header and defines assert does not hide
// the tokens of its definition.
inline bool is_system_assert(cpp_hashnode* node) {
    if (node == nullptr || !cpp_user_macro_p(node) || node->value.macro == nullptr || !node->value.macro->syshdr
        || std::strcmp(reinterpret_cast<const char*>(NODE_NAME(node)), "assert") != 0) {
        return false;
    }
    expanded_location definition = expand_location(cpp_macro_definition_location(node));
    return definition.file == nullptr || classify_file(definition.file).file_class == FileClass::outside;
}

// True when a macro of a system header spells the token at LOCATION inside an
// expansion of the macro assert of a system header.  The finding
// assert-expansion stands for each such token, such as __assert_fail or
// __builtin_FILE.  A token of the condition is spelled where assert is used,
// so it stays a finding.  Complexity: O(depth of the macro expansion).
inline bool is_inside_system_assert(location_t location) {
    if (!linemap_location_from_macro_expansion_p(line_table, location)
        || !in_library_file_at(linemap_resolve_location(line_table, location, LRK_SPELLING_LOCATION, nullptr))) {
        return false;
    }
    location_t current = location;
    for (int depth = 0; depth < kMacroDepth && linemap_location_from_macro_expansion_p(line_table, current); ++depth) {
        const line_map* map = linemap_lookup(line_table, current);
        if (is_system_assert(MACRO_MAP_MACRO(linemap_check_macro(map)))) {
            return true;
        }
        current = linemap_unwind_toward_expansion(line_table, current, &map);
    }
    return false;
}

// The place where a different quarantined file expands a macro whose body
// spells the token at LOCATION, when PLACE, the place of the token, is in a
// quarantined file.  A finding in the body of a macro of a quarantined file
// also counts at each place that expands the macro in another quarantined
// file, so a new expansion in a new file is a new finding.  A token of a macro
// argument stands in the file that expands the macro, and it gets no second
// place.  The result has no file when there is no such place.
inline Place expansion_place_of(location_t location, const Place& place) {
    if (place.file_class != FileClass::quarantined || !linemap_location_from_macro_expansion_p(line_table, location)) {
        return Place{};
    }
    Place expansion =
        place_of(linemap_resolve_location(line_table, location, LRK_MACRO_EXPANSION_POINT, nullptr), Scope::quarantine);
    if (expansion.file_class != FileClass::quarantined || expansion.file == place.file) {
        return Place{};
    }
    return expansion;
}

// True when TYPE is long double or a complex long double, with each
// cv-qualifier (the kind long-double).
inline bool is_long_double(tree type) {
    if (type != NULL_TREE && TREE_CODE(type) == COMPLEX_TYPE) {
        type = TREE_TYPE(type);
    }
    return type != NULL_TREE && TREE_CODE(type) == REAL_TYPE && TYPE_MAIN_VARIANT(type) == long_double_type_node;
}

// True when TYPE is long double, also through a pointer, a reference and an
// array (the kind long-double).  Complexity: one step for each level of the
// type, at most kTypeDepth.
inline bool holds_long_double(tree type) {
    for (int depth = 0; depth < kTypeDepth && type != NULL_TREE; ++depth) {
        if (TREE_CODE(type) != POINTER_TYPE && TREE_CODE(type) != REFERENCE_TYPE && TREE_CODE(type) != ARRAY_TYPE) {
            return is_long_double(type);
        }
        type = TREE_TYPE(type);
    }
    return false;
}

// A finding of the quarantine rule, at a place in a quarantined file, and at
// each place that expands the macro of the place in another quarantined file
// (expansion_place_of).
inline void record(Kind kind, location_t location, const std::string& entity) {
    if (is_inside_system_assert(location)) {
        return;
    }
    Place place = place_of(location, Scope::quarantine);
    if (place.file_class == FileClass::quarantined) {
        add_finding(kind, nullptr, place, entity);
        if (Place expansion = expansion_place_of(location, place); expansion.file != nullptr) {
            add_finding(kind, nullptr, expansion, entity);
        }
    }
}

// A finding of the rule of the library names: a use of a library entity that
// no admit row admits, or that a row with `until` admits.  It counts in a
// quarantined file and in each file of language_of, with the base kind in a
// base file that is no file of the language (the base kinds).  Each other kind
// is no finding in a base file, because the base holds the raw pointers, the
// arrays and the builtins of its families.  The caller decides the admission
// with the admit rows of the file that holds LOCATION, and a finding of a
// quarantined file also counts at each place of expansion_place_of.  PENDING
// is the admit row of a finding of the kind replace-pending, or null.
inline void record_library_kind(Kind kind, const AdmitRow* pending, location_t location, const std::string& entity) {
    if (is_inside_system_assert(location)) {
        return;
    }
    Place place = place_of(location, Scope::quarantine);
    if (place.file_class == FileClass::quarantined || language_of(place) != nullptr) {
        add_finding(language_kind(kind, place), pending, place, entity);
        if (Place expansion = expansion_place_of(location, place); expansion.file != nullptr) {
            add_finding(kind, pending, expansion, entity);
        }
    }
}

inline void record_library(Kind kind, location_t location, const std::string& entity) {
    record_library_kind(kind, nullptr, location, entity);
}

// A use of ENTITY that ROW admits with `until FAMILY`.
inline void record_pending(const AdmitRow& row, location_t location, const std::string& entity) {
    record_library_kind(Kind::replace_pending, &row, location, entity);
}

// A finding of the rule for the type of a declaration.  LANGUAGE is null in a
// quarantined file, and names the file of language_of that holds the
// declaration otherwise.
inline void record_declared(Kind kind, location_t location, const std::string& entity, const FileEntry* language) {
    if (language == nullptr) {
        record(kind, location, entity);
        return;
    }
    if (is_inside_system_assert(location)) {
        return;
    }
    Place place = place_of(location, Scope::quarantine);
    if (place.file == language) {
        add_finding(language_kind(kind, place), nullptr, place, entity);
    }
}

// ── The macros ──────────────────────────────────────────────────────────

// The value of the object-like macro NAME, through each macro that its one
// token names, as libcpp holds it.  The families expression shape and owner
// read the number of a system call from its macro SYS_NAME this way.
// Complexity: O(depth of the chain), at most 8 macros.
inline bool macro_number(const std::string& name, int depth, long long& number) {
    if (depth > 8
        || !cpp_defined(parse_in, reinterpret_cast<const unsigned char*>(name.c_str()),
                        static_cast<int>(name.size()))) {
        return false;
    }
    cpp_hashnode* node =
        cpp_lookup(parse_in, reinterpret_cast<const unsigned char*>(name.c_str()), static_cast<unsigned>(name.size()));
    if (node == nullptr || !cpp_user_macro_p(node) || node->value.macro == nullptr) {
        return false;
    }
    const cpp_macro* macro = node->value.macro;
    if (macro->fun_like || macro->kind != cmk_macro || macro->count != 1) {
        return false;
    }
    const cpp_token& token = macro->exp.tokens[0];
    if (token.type == CPP_NAME) {
        return macro_number(reinterpret_cast<const char*>(NODE_NAME(token.val.node.node)), depth + 1, number);
    }
    if (token.type != CPP_NUMBER || token.val.str.len == 0) {
        return false;
    }
    long long value = 0;
    for (unsigned index = 0; index < token.val.str.len; ++index) {
        unsigned char digit = token.val.str.text[index];
        if (digit < '0' || digit > '9' || value > (LLONG_MAX - 9) / 10) {
            return false;
        }
        value = value * 10 + (digit - '0');
    }
    number = value;
    return true;
}

// ── The interface of each source ────────────────────────────────────────

// rule_table.cpp: reads the rule table at PATH into state.table.  Returns
// false after an error.
bool load_rule_table(const std::string& path);
// rule_table.cpp: reads the list of the headers that cannot compile alone at
// PATH into state.not_standalone_headers (the sentinel).  Returns false after
// an error.
bool load_not_standalone(const std::string& path);
// rule_table.cpp: reads the count rows of the ledger of each rule of
// kCountedLineRules under the source root into state.counted_rows (the
// counted lines of plugin.cpp).  A tree with no such ledger has no row.
// Returns false after an error.
bool load_counted_rows();

// regions.cpp: the opt-out regions.
inline constexpr char kBeginMacro[] = "CRUCIBLE_I_KNOW_WHAT_IM_DOING";
inline constexpr char kEndMacro[] = "CRUCIBLE_END_I_KNOW_WHAT_IM_DOING";
void register_regions(const char* plugin_name);
bool is_opted_out(const Finding& finding);
void report_open_regions();

// plugin.cpp: the vocabulary of the base that each rule reads.
// annotation_class() gives the class of the P3394 annotation ATTRIBUTE, or
// null when ATTRIBUTE is no annotation.  GCC keeps an annotation as an
// attribute that annotation_p() accepts, and the value of the attribute has
// the type of the annotation, with a const qualifier.
// carries_base_annotation() is true when ATTRIBUTES hold an annotation of the
// class foundation::SPACE::NAME, or of foundation::NAME when SPACE is null.
// function_carries_base_annotation() is true when FUNCTION carries such an
// annotation, or the pattern of its template or of its most general template
// does, as the pattern of a member template of a class template does.  Each
// is linear in the attributes.  is_std_move_cast() is true for std::move,
// std::forward, std::move_if_noexcept and std::forward_like, and
// is_std_as_const() for std::as_const.
tree annotation_class(tree attribute);
bool carries_base_annotation(tree attributes, tree name, tree space);
// borrow_target() gives the target of a borrow class: the type that the
// statement of its refers, refers_unique or refers_deep mark of
// foundation/Transfer.h names, as refers_deep{^^T} names T, or else its first type
// argument, or null for a class with no refers mark.  The target keeps its
// qualifiers, so a walk of the paths that are not const stops at a Ref of a const
// object.  A statement that names no type, or the unknown type of an unresolved
// overloaded function, gives the first type argument too.  Complexity: linear in
// the attributes of the class.
tree borrow_target(tree type);

// The type arguments that a class owns, from its annotation by_arguments of
// include/foundation/Transfer.h: each type argument when the annotation names
// no position, or one bit for each named position.  A position is the index
// in the flat list of the type and value arguments, where each argument of a
// pack counts as one, and a template argument that is a template counts as
// none, as in the header.  owned_positions() reads the positions from the
// template arguments of the class of the annotation, so it reads no evaluated
// value, and it trusts the mark of each class.  A rule that reads no member of an
// owner asks is_of_base_namespace() first.  visit_owned_arguments() calls
// VISIT with each type argument of TYPE that OWNED names.  Each is linear in
// the attributes or the template arguments.
struct OwnedPositions {
    bool is_stated = false;
    bool is_each = false;
    std::uint64_t positions = 0;

    // True when the class owns the argument at POSITION.
    bool owns(int position) const {
        return is_stated && (is_each || (position >= 0 && position < 64 && ((positions >> position) & 1U) != 0));
    }

    // The owner of its first type argument, as a cell of a payload is.
    static OwnedPositions first() { return OwnedPositions{true, false, 1}; }
    // The owner of each type argument, as an owner on OwnerCore is.
    static OwnedPositions each() { return OwnedPositions{true, true, 0}; }
};
OwnedPositions owned_positions(tree type);

template <typename Visit>
void visit_owned_arguments(tree type, OwnedPositions owned, Visit visit) {
    tree info = owned.is_stated && CLASS_TYPE_P(type) ? CLASSTYPE_TEMPLATE_INFO(type) : NULL_TREE;
    tree arguments = info != NULL_TREE ? INNERMOST_TEMPLATE_ARGS(TI_ARGS(info)) : NULL_TREE;
    int position = 0;
    for (int index = 0; arguments != NULL_TREE && index < TREE_VEC_LENGTH(arguments); ++index) {
        tree argument = TREE_VEC_ELT(arguments, index);
        tree pack = argument != NULL_TREE && ARGUMENT_PACK_P(argument) ? ARGUMENT_PACK_ARGS(argument) : NULL_TREE;
        int const count = pack != NULL_TREE ? TREE_VEC_LENGTH(pack) : 1;
        for (int element = 0; element < count; ++element) {
            tree each = pack != NULL_TREE ? TREE_VEC_ELT(pack, element) : argument;
            // A template argument that is a template has no position.
            if (each == NULL_TREE || TREE_CODE(each) == TEMPLATE_DECL || TREE_CODE(each) == TEMPLATE_TEMPLATE_PARM) {
                continue;
            }
            if (TYPE_P(each) && owned.owns(position)) {
                visit(each);
            }
            ++position;
        }
    }
}

// Calls VISIT with each type argument of the class TYPE, also each type of a
// pack.  A pack is a type node of its own (TYPE_ARGUMENT_PACK), and it is no
// class, so a walk that reads it as one type reads none of its types.
// Complexity: linear in the template arguments.
template <typename Visit>
void visit_type_arguments(tree type, Visit visit) {
    tree info = CLASSTYPE_TEMPLATE_INFO(type);
    tree arguments = info != NULL_TREE ? INNERMOST_TEMPLATE_ARGS(TI_ARGS(info)) : NULL_TREE;
    for (int index = 0; arguments != NULL_TREE && index < TREE_VEC_LENGTH(arguments); ++index) {
        tree argument = TREE_VEC_ELT(arguments, index);
        if (argument == NULL_TREE) {
            continue;
        }
        if (TYPE_P(argument) && TREE_CODE(argument) != TYPE_ARGUMENT_PACK) {
            visit(argument);
        } else if (TREE_CODE(argument) == TYPE_ARGUMENT_PACK) {
            tree pack = ARGUMENT_PACK_ARGS(argument);
            for (int item = 0; item < TREE_VEC_LENGTH(pack); ++item) {
                if (TREE_VEC_ELT(pack, item) != NULL_TREE && TYPE_P(TREE_VEC_ELT(pack, item))) {
                    visit(TREE_VEC_ELT(pack, item));
                }
            }
        }
    }
}
bool function_carries_base_annotation(tree function, tree name, tree space);
bool is_std_move_cast(tree function);
bool is_std_as_const(tree function);

// True when DECL stands at the scope of the namespace std or of a namespace
// inside it, such as an inline namespace of a version (the names of the
// standard library).  A member of a class stands at no namespace scope.
// Complexity: linear in the depth of the namespaces.
inline bool is_std_scope(tree decl) {
    for (tree scope = CP_DECL_CONTEXT(decl);
         scope != NULL_TREE && scope != global_namespace && TREE_CODE(scope) == NAMESPACE_DECL;
         scope = CP_DECL_CONTEXT(scope)) {
        if (DECL_NAMESPACE_STD_P(scope)) {
            return true;
        }
    }
    return false;
}

// library.cpp: the names, the library and the admitted list.
enum class Library : std::uint8_t {
    none,
    standard,
    c_library
};
std::string identifier_text(tree identifier);
std::string simple_name(tree decl);
std::string qualified_name(tree decl);
// The text of a type or of a declaration, with each template argument and
// with the name T<DEPTH>_<POSITION> for each template parameter (library.cpp,
// the text of a key).  Each unit prints one text for one type.  The plugin
// prints each type and each declaration of an entity with these two
// functions only.
std::string type_text(tree type);
std::string declaration_text(tree decl);
tree top_namespace(tree decl);
Library library_of(tree decl);
const AdmitRow* admitting_row_of_name(const std::string& name, const FileEntry* language = nullptr);
const AdmitRow* admitting_row(tree decl, Use use = Use::other, tree result = NULL_TREE,
                              const FileEntry* language = nullptr);
bool is_plainly_admitted(const AdmitRow* row);
tree result_of_explicit_arguments(tree function, tree arguments);
bool record_standard_use(tree decl, location_t location, const std::string& entity, Use use = Use::other,
                         tree result = NULL_TREE, const FileEntry* language = nullptr);
LibraryClasses library_class_in(tree type, int depth, Use use = Use::other, const FileEntry* language = nullptr);
LibraryClasses library_class_in_argument(tree argument, int depth, const FileEntry* language = nullptr);
tree library_type_name_in(tree type, int depth, const FileEntry* language = nullptr);
bool is_standard_class(tree type);
void record_pending_class(const LibraryClasses& classes, location_t location, const std::string& suffix = {});
LibraryClasses library_classes_at(tree type, location_t location, Use use, const FileEntry*& language);
void record_named_entities(tree type, location_t location, const FileEntry* language = nullptr);
// Closed tags (library.cpp): register_closed_tags() reads each body for a
// bit copy into a type that holds the tag of a sum, and report_forged_tag()
// gives the error of one such finding that no region opts out.
void register_closed_tags(const char* plugin_name);
void report_forged_tag(const Finding& finding);

// owner.cpp: the family owner, each named reference of the code.
std::string identifier_spelled_at(location_t location);
bool spells_class_at(location_t location, tree class_type);
bool check_builtin_use(tree function, location_t location);
std::string foreign_binding_of(tree decl);
bool has_c_linkage(tree decl);
void check_named(tree named, location_t location, int arguments = -1, tree explicit_arguments = NULL_TREE);
void record_namespace_name(tree ns, const std::string& member, location_t location);
void check_scope_use(tree scope_ref, location_t location);
void check_type_use(tree type, location_t location);
void check_using(tree decl);
// The owner rules (owner.cpp, the owner rows and the claims): each use of an
// entity of an owner row at NODE, and each call of a system call, in the walk
// of a body of FUNCTION, or of an initializer when FUNCTION is null.
void check_owned_node(tree node, location_t location, tree function);
// The declarations of the names of the source (owner.cpp), from the walk of
// the family declaration property (declaration.cpp, the walk): a class, a
// variable or a static data member, a function, and an alias or a typedef.
void check_named_class(tree type);
void check_named_variable(tree decl);
void check_named_function(tree function);
void check_named_alias(tree decl);
void register_owner(const char* plugin_name);
void walk_owner();
// The folded names (owner.cpp): a library name that a walk reads at LOCATION,
// the library names that TYPE spells, and the judgment of each name of the
// parser that no walked name claims, at the end of the walks of the parse
// (the collections).  IS_DECLARATION is
// true for the declared type of a declaration.
void note_walked_decl(tree named, location_t location);
void note_walked_type(tree type, location_t location, bool is_declaration);
void note_walked_identifier(tree identifier, location_t location);
void judge_folded_names();

// declaration.cpp: the family declaration property, the walk of the
// declarations.
enum class Role : std::uint8_t {
    variable,
    member,
    parameter,
    return_value
};
void walk_decltype(tree type, location_t location);
void check_object(tree decl, Role role);
void check_alias(tree decl);
void check_foreign_declaration(tree decl);
void check_signature(tree function, bool is_pattern);
void walk_constraints(tree decl);
void walk_class(tree type, bool is_pattern);
bool is_in_instantiation(tree decl);
void check_instantiation(tree function);
void walk_declarations();
void register_declarations(const char* plugin_name);
std::string function_signature(tree function);
// The error of one finding of the kind thread-bound-static or loan-key-static
// that no region opts out (declaration.cpp, the thread-bound statics and the
// loan-key statics).
void report_static_reach(const Finding& finding);

// True when a rule of each body reads the code of FUNCTION in this unit: an
// instance of a template of a base or a quarantined file in each unit that
// makes it, and each other body of a walked file (is_walked_file).  FUNCTION
// is null at namespace scope, where the place LOCATION decides.  The rules
// binding-hook (binding.cpp), borrow-match (borrow.cpp) and the rules of
// linear.cpp, and the closed tags (library.cpp), read these bodies.  It is the
// one test of a body for each of them.
inline bool is_body_read_here(tree function, location_t location) {
    if (function != NULL_TREE && is_in_instantiation(function)) {
        Place place = place_of(DECL_SOURCE_LOCATION(function), Scope::quarantine);
        return place.file_class == FileClass::base || place.file_class == FileClass::quarantined;
    }
    Place place = place_of(function != NULL_TREE ? DECL_SOURCE_LOCATION(function) : location, Scope::quarantine);
    return place.file != nullptr && is_walked_file(place);
}

// expression.cpp: the family expression shape, the walk of a body, and the
// rules proof-routes and refined-pre-subsumption, and the grants of the rule
// syscalls.
void walk_root(tree* root, location_t location, bool is_pattern);
void walk_body(tree function, bool is_pattern);
void check_route_alias(tree decl);
void register_expressions(const char* plugin_name);
void finish_expression_rules();

// niche.cpp: the kind niche-access of the rule proof-routes, the bodies
// outside a class that states its niche that build or write the class
// through a member that is not public.
void register_niche_access(const char* plugin_name);
void finish_niche_access();

// include.cpp: the family include closure, the include rules, the door units,
// the seals, the heavy headers, the names of a higher root and the provenance.
void register_includes(const char* plugin_name);
void finish_pending_include(const FileEntry* entered);
void note_project_reference(tree named, location_t location);
void report_include_closure();
void report_door_units();

// unit.cpp: the family unit fact.
void register_unit_facts(const char* plugin_name);
void note_main_started();
void report_unit_facts();

// contract.cpp: the contract rule.
void register_contract_rule(const char* plugin_name);
void walk_contract_namespace(tree ns);
void report_contract(const Finding& finding);

// binding.cpp: the family binding hook, the rule binding-hook.
// report_binding_hook() gives the error of one finding of the rule that no
// region opts out (the errors of binding.cpp).
void register_binding_hook(const char* plugin_name);
void report_binding_hook(const Finding& finding);

// borrow.cpp: the family borrow match, the rule borrow-match.
// finish_borrow_matches() joins the writes of the arms and the calls after
// the parse (the join of borrow.cpp), and report_borrow_match() gives the
// error of one finding that no region opts out.
void register_borrow_match(const char* plugin_name);
void finish_borrow_matches();
void report_borrow_match(const Finding& finding);

// escape.cpp: the family view escape, the rule view-escape.  It records a
// return or a store of a borrow of an object that ends with the frame (the
// finding and the stores of escape.cpp), and report_view_escape() gives the
// error of one finding that no region opts out.
void register_view_escape(const char* plugin_name);
void report_view_escape(const Finding& finding);

// escape.cpp: the facts of a type that the rule reads (the borrow), for the
// families borrow route and live borrow.  holds_borrow() is true when a value of
// TYPE can hold a borrow.  held_owner_arguments() gives the positions of the type
// arguments that the values of an owner of the base hold, with no statement for
// a class that is no such owner.  It trusts by_arguments{} only in a class of the
// base.  is_borrow_class() is true for a class that states refers{},
// refers_unique{} or refers_deep{}, is_unique_borrow_class() for a class that
// states refers_unique{}, is_storage_owner() for a class of the base that states
// owns_its_storage{}, is_block_keeper() for a class of the base that states
// owns_its_storage{} or keeps_its_blocks{}, and is_outside_owner() for an owner
// of the base that releases nothing at its end (the runs outside).  In a wide
// reading an incomplete class can hold a borrow (set_wide_borrows).
// is_number_owner_class() is true for a class that states owns_by_number{}, and
// is_number_borrow_class() for a class that states refers_by_number{}: an owner
// and a borrow of a resource by its number, whose first type argument names the
// resource (the numbers of route.cpp).  The two take a null type too.
// names_static_storage() is true for a class of the base that states
// refers_static{}: each pointer that it holds names static storage, so it holds
// no borrow and names no object of the program (the static texts).
bool holds_borrow(tree type);
OwnedPositions held_owner_arguments(tree type);
bool is_borrow_class(tree type);
bool is_unique_borrow_class(tree type);
bool is_number_owner_class(tree type);
bool is_number_borrow_class(tree type);
bool names_static_storage(tree type);
bool is_storage_owner(tree type);
bool is_block_keeper(tree type);
bool is_outside_owner(tree type);
void set_wide_borrows(bool is_wide);

// route.cpp: the family borrow route, how a borrow of one type reaches an object
// of another type.

// The TYPE_UID of each type of a set, in their order.
using TypeSet = std::vector<unsigned>;

// How a result reaches an argument (the reach).
enum class Reach : std::uint8_t {
    none,  // the result cannot name an object of the argument
    through,  // the result names what the argument borrows
    into,  // the result names the argument, a part of it or an object that it owns
};

// The reach of a result into an argument, the owners of the argument that have a
// target behind them, the owners of those whose own pointers name a target, and the
// targets with an end.
struct BorrowRoute {
    Reach reach = Reach::none;
    bool is_erased = false;  // the result can name each object
    TypeSet route;
    TypeSet direct;
    TypeSet targets;
};

// An owner, the types behind its pointers, and the types behind the pointers that no
// owner inside it has.  For an owner that keeps each block until its own end: the parts
// that hold its pointers, whether a block can hold an object of each type, and whether
// no call can end the owner, because no code can move or assign it and no pointer names
// it.  Each set lives until the next begin_route_reading().
struct OwnerClass {
    unsigned id = 0;
    const TypeSet* behind = nullptr;
    const TypeSet* own_behind = nullptr;
    const TypeSet* state = nullptr;
    bool has_raw_blocks = false;
    bool is_fixed = false;
};

// Starts the reading of one body, which is wide or not.  A reference to an answer
// of an earlier reading ends here.
void begin_route_reading(bool is_wide);
bool have_common_type(const TypeSet& first, const TypeSet& second);
void add_types(TypeSet& set, const TypeSet& added);
// Adds each type of CONTENTS to SET, apart from the mark of an erased type, which
// meets each set (can_name_one_object).
void add_typed_contents(TypeSet& set, const TypeSet& contents);
// The type TYPE with no array and no qualifier.
tree element_class(tree type);
// True for a pointer and for a reference.
bool is_indirect_type(tree type);
const BorrowRoute& borrow_route(tree result, tree held);
// The targets of TYPE (route.cpp): each type that its pointers name, also in its
// fields and in the arguments of an owner.  The set holds ~0U for a target that can
// name each object.
const TypeSet& types_named_by(tree type);
// True when a borrow of the types NAMED and a borrow of the types LENT can name one
// object.  A set that holds ~0U meets each set that is not empty.
bool can_name_one_object(const TypeSet& named, const TypeSet& lent);
// The class TYPE and each part of it by value that has an end.
const TypeSet& ended_parts(tree type);
// Each class with an end that an object of TYPE holds in a member of a union.
const TypeSet& ended_cells(tree type);
// The types in the own bytes of an object of TYPE: TYPE, each class of a member by
// value, and the element type of each array, at each depth.  An element of one
// byte gives ~0U.  A move changes the address of each of them.
const TypeSet& inline_types(tree type);
// True when a value of TYPE can hold an object of HELD: TYPE itself, a part by
// value or a type argument, at each depth.
bool can_hold_object(tree type, tree held);
// True when a value of TYPE is or can hold an object of one class of OWNERS, and of
// each class of OWNERS.
bool can_hold_owner(tree type, const TypeSet& owners);
bool can_hold_each_owner(tree type, const TypeSet& owners);
// True for a class of the base that states owns_its_storage{} or
// keeps_its_blocks{}: each member that is not const keeps the objects of its
// blocks.
bool keeps_its_blocks(tree type);
// Each owner that an object of TYPE is or owns.
const std::vector<OwnerClass>& owner_classes(tree type);

// live.cpp: the family live borrow, the kind stale-borrow of the rule view-escape.
// finish_live_borrows() judges each use of a borrow after a call that can end it,
// after the parse, and report_stale_borrow() gives the error of one finding that
// no region opts out.
void register_live_borrows(const char* plugin_name);
void finish_live_borrows();
void report_stale_borrow(const Finding& finding);
// live.cpp: the error of one finding of the kind moved-use of the rule view-escape.
void report_moved_use(const Finding& finding);
// live.cpp: the error of one finding of the kind two-names of the rule view-escape.
void report_two_names(const Finding& finding);

// live.cpp: the effects of the calls, which the family borrow match reads too.

// The key of a type that owns nothing.  No TYPE_UID has this value.
constexpr unsigned kOwnsNothing = ~0U;

// A call that takes an object: the parameter or the capture that it gives, and the
// key of the owners that a call with no body can end (owner_key).
struct Taking {
    std::uint64_t key = 0;
    unsigned callee = 0;  // the DECL_UID of the function, or 0 for a closure or an unknown function
    bool is_capture = false;
    bool is_inner = false;  // the result of the call gets an owner inside the object
    unsigned owners = kOwnsNothing;

    bool operator<(const Taking& other) const {
        return std::tie(key, callee, is_capture, is_inner, owners)
             < std::tie(other.key, other.callee, other.is_capture, other.is_inner, other.owners);
    }
};

// How a call ends an object.
enum class CallEnd : std::uint8_t {
    none,
    body,  // a body that the call reaches ends the object
    unseen,  // the call reaches a function with no body in the unit, which can end it
};

// The key of the owners that an object of TYPE is or owns and that a call can end.
// The owners are right after the parse.
unsigned owner_key(tree type);
// The call of CALLEE that gives an object of HELD to the parameter INDEX.  CALLEE is
// null for an unknown function.
Taking taking_of_parameter(tree callee, std::size_t index, tree held);
// The call of a closure that captures an object in FIELD.
Taking taking_of_capture(unsigned closure, unsigned field);
// How the call of TAKING ends an owner of TYPES, or of the key OWNERS, after the
// parse and before finish_live_borrows().
CallEnd call_end(const Taking& taking, const TypeSet& types);
CallEnd call_end(const Taking& taking, unsigned owners);

// declaration.cpp: the walk of the returns of escape.cpp gives each parameter
// by a const reference that a return borrows, and the end of the parse judges
// it (the borrowed parameters of declaration.cpp).
void note_borrowed_parameter(tree function, tree parameter, int index);

// declaration.cpp: true when CRUCIBLE_LIFETIMEBOUND marks the parameter, by its
// own attribute or by the noted place of a marked parameter (the rule
// lifetime-twin of declaration.cpp).  The walk of the origins of escape.cpp
// reads it (the marked owners of escape.cpp).
bool is_lifetime_bound_parameter(tree parameter);

// home.cpp: the family home, where a definition or a specialization stands.
// The place helpers of the place and the sites of home.cpp, which the family
// specialization home reads too.
void register_home(const char* plugin_name);
void walk_home();
Place site_place(location_t location);
const FileEntry* file_at(location_t location);
std::string read_as(const std::string& relative);
location_t defining_location(tree template_decl);

// specialization.cpp: the family specialization home, the rule
// specialization-home.  The family home gives it each template that no home
// row governs (home.cpp, the sites).  read_template_home() is true when the
// rule seals the template, reads_template_sites() is true when the rule
// reads its sites, also of a template with the open mark, and
// note_template_site() judges one site with its template arguments.
// report_specialization() gives the error of one finding of the rule that no
// region opts out (the errors).
void register_specialization_home(const char* plugin_name);
bool is_specialization_home_active();
bool read_template_home(tree template_decl);
bool reads_template_sites(tree template_decl);
void note_template_site(tree template_decl, tree arguments, location_t location);
void report_specialization(const Finding& finding);

// fresh_brand.cpp: the family fresh brand, the rule fresh-brand.
// walk_fresh_brands() reads each template of the unit at its end, and
// report_fresh_brand() gives the error of one finding of the rule that no
// region opts out (the errors).
void register_fresh_brand(const char* plugin_name);
void walk_fresh_brands();
void report_fresh_brand(const Finding& finding);

// gate.cpp: the family door gate, the kind ungated-body of the rule
// must-consume.  finish_door_gates() reads each door that the sentinel unit
// parsed, at the end of the unit.
void register_door_gate(const char* plugin_name);
void finish_door_gates();

// namespace.cpp: the family base namespace, the rule base-namespace.
// finish_base_namespace() walks the namespaces of the base after the parse,
// and judges each using-directive of the global namespace (the reads).
// report_base_namespace() gives the error of one finding that no region opts
// out (the errors).  is_base_namespace_active() is true when the compile runs
// the rule.
void register_base_namespace(const char* plugin_name);
bool is_base_namespace_active();
void finish_base_namespace();
void report_base_namespace(const Finding& finding);
// namespace.cpp: in_base_namespace() is true for the namespace foundation or
// fixy of the global namespace and each namespace inside it (the namespaces of
// namespace.cpp).  enclosing_namespace_of() gives the namespace that holds
// DECL through each class, or NULL_TREE for a declaration of a function scope,
// and CLASS_SCOPE gets the outermost class that holds DECL, or NULL_TREE.
bool in_base_namespace(tree ns);
tree enclosing_namespace_of(tree decl, tree& class_scope);

// definition.cpp: the family definition home, the rule definition-home.
// finish_definition_home() walks the header of the argument sentinel after
// the parse, or the classes of a base source file (the reads, the classes of
// definition.cpp).
void register_definition_home(const char* plugin_name);
void finish_definition_home();

// body.cpp: the family library code, the pass that reads the instructions of
// each function.
void register_library_code(const char* plugin_name);

// linear.cpp: the family linear.  CHECKS_MUST_CONSUME runs the rule
// must-consume, and CHECKS_SHAPES runs the rules of the shapes.
void register_linear(const char* plugin_name, bool checks_must_consume, bool checks_shapes);
// linear.cpp: the rule brand-escape at an alias of namespace scope, which the
// walk of the declarations of declaration.cpp gives.
void check_linear_alias(tree decl);
// linear.cpp: the rule brand-reentry at the end of the unit, from the walks of
// plugin.cpp after the parse.
void finish_linear_rules();
// linear.cpp: the kinds option-static and static-linear of the rule
// must-consume at the variable DECL of static or thread storage duration and
// of a type that no template parameter names, which the static walks of
// declaration.cpp give with its name ENTITY (the sum holders).  The first
// names a linear sum, and the second a linear value with no sum.
void check_static_linear_sum(tree decl, const std::string& entity);
void check_static_linear_value(tree decl, const std::string& entity);
// linear.cpp: true for a linear class, which states linear{} or holds a linear
// value, and true for a function of a base file with the annotation
// two_names_door of foundation/Linear.h.  The kind two-names of live.cpp reads
// them.  states_linear() is true only for a class that states linear{} itself and
// is no sum, such as a handle, whose moved-from object only ends.  A class that
// only holds a linear value, and a sum such as an Option, stay usable objects
// after a move of the payload.
bool is_linear_class(tree type);
bool states_linear(tree type);
bool is_two_names_door(tree function);
// True for a member of a binding class of the base that empties the binding, such
// as unbind() of ChannelBinding (the kind moved-use of live.cpp).
bool is_unbind_door(tree function);
// True for a state test of the base, a member with the annotation tests_full or
// tests_empty, as is_bound() of ChannelBinding (the kind moved-use of live.cpp).
bool is_state_test(tree function);

// An object of static or thread storage duration DECL that holds a borrow
// type of the base: the kind static-borrow of the rule view-escape (the
// statics of escape.cpp).  ENTITY names it.
void check_static_borrow(tree decl, const std::string& entity);
// linear.cpp: the error of one finding of the kind self-move of the rule
// must-consume, in each mode (the self-moves).  Its text names the move, so a
// fixture reads it as an error of the compile and not as a finding.
void report_self_move(const Finding& finding);
// linear.cpp: the error of one finding of the kinds scope-static,
// scope-return, arena-member, epoch-member and epoch-static of the rule
// brand-escape that no region opts out (the scope brands and the arena brands
// of linear.cpp).
void report_scope_escape(const Finding& finding);
// linear.cpp: the error of one finding of the option kinds and of the kind
// borrow-move-out of the rule must-consume that no region opts out (the sums
// and the sum holders of linear.cpp).
void report_option_end(const Finding& finding);

// plugin.cpp: the report of the unit.
void report(bool can_add_dependencies);

// ── The fresh brands ────────────────────────────────────────────────────

// True when ARGUMENT, the default argument of a template parameter, is the
// closure type of a lambda or a value of a closure type: the fresh brand of a
// mint, as CRUCIBLE_FRESH_BRAND and CRUCIBLE_SCOPE_BRAND of
// include/foundation/Brand.h write it.  In a template, the default of a type
// parameter can be a decltype of the lambda expression, and each use of the
// default makes a closure of its own.
inline bool is_closure_default(tree argument) {
    if (argument == NULL_TREE || argument == error_mark_node) {
        return false;
    }
    if (TYPE_P(argument)) {
        if (TREE_CODE(argument) == DECLTYPE_TYPE) {
            tree expression = DECLTYPE_TYPE_EXPR(argument);
            return expression != NULL_TREE && TREE_CODE(expression) == LAMBDA_EXPR;
        }
        return LAMBDA_TYPE_P(TYPE_MAIN_VARIANT(argument));
    }
    tree value = tree_strip_any_location_wrapper(argument);
    if (TREE_CODE(value) == LAMBDA_EXPR) {
        return true;
    }
    tree type = TREE_TYPE(value);
    return type != NULL_TREE && TYPE_P(type) && LAMBDA_TYPE_P(TYPE_MAIN_VARIANT(type));
}

// The innermost template parameter list of the most general template of
// TEMPLATE_DECL, which holds each default argument, or null.
inline tree innermost_parameters_of(tree template_decl) {
    tree general = most_general_template(template_decl);
    if (general == NULL_TREE) {
        general = template_decl;
    }
    tree levels = DECL_TEMPLATE_PARMS(general);
    return levels != NULL_TREE ? INNERMOST_TEMPLATE_PARMS(levels) : NULL_TREE;
}

// ── The callees of a call ───────────────────────────────────────────────

// Calls VISIT for each function that the callee CALLEE of a call can name:
// the function itself, each candidate of an overload set and the function of
// a template.  A template keeps the set of a dependent call.  The families
// expression shape and owner read a call this way.
template <typename Visit>
void for_each_function(tree callee, Visit&& visit, int depth = 0) {
    if (callee == NULL_TREE || depth > 8) {
        return;
    }
    switch (TREE_CODE(callee)) {
        case FUNCTION_DECL:
            visit(callee);
            return;
        case TEMPLATE_DECL:
            if (tree result = DECL_TEMPLATE_RESULT(callee); result != NULL_TREE && TREE_CODE(result) == FUNCTION_DECL) {
                visit(result);
            }
            return;
        case ADDR_EXPR:
        case TEMPLATE_ID_EXPR:
            for_each_function(TREE_OPERAND(callee, 0), visit, depth + 1);
            return;
        case COMPONENT_REF:
            for_each_function(TREE_OPERAND(callee, 1), visit, depth + 1);
            return;
        case BASELINK:
            for_each_function(BASELINK_FUNCTIONS(callee), visit, depth + 1);
            return;
        case OVERLOAD:
            for (ovl_iterator candidate(callee, true); candidate; ++candidate) {
                for_each_function(*candidate, visit, depth + 1);
            }
            return;
        default:
            return;
    }
}

// True when NODE is a call: a CALL_EXPR, or the AGGR_INIT_EXPR of a call
// that builds a class result in place.
inline bool is_call_tree(tree node) { return TREE_CODE(node) == CALL_EXPR || TREE_CODE(node) == AGGR_INIT_EXPR; }

// The callee tree of a call: the function of a CALL_EXPR or of an
// AGGR_INIT_EXPR.
inline tree callee_of(tree call) {
    return TREE_CODE(call) == AGGR_INIT_EXPR ? AGGR_INIT_EXPR_FN(call) : CALL_EXPR_FN(call);
}

inline int argument_count(tree call) {
    return TREE_CODE(call) == AGGR_INIT_EXPR ? aggr_init_expr_nargs(call) : call_expr_nargs(call);
}

inline tree argument_at(tree call, int index) {
    return TREE_CODE(call) == AGGR_INIT_EXPR ? AGGR_INIT_EXPR_ARG(call, index) : CALL_EXPR_ARG(call, index);
}

// True when the argument at INDEX of a call of CALLEE is the object that a
// constructor builds.  Each form of the call holds that object first, as the
// parameter list of the constructor does, so argument k meets parameter k.  In
// an AGGR_INIT_EXPR the operands after the slot are the arguments of the call
// (cp-tree.def), build_aggr_init_expr of gcc/cp/tree.cc copies each argument
// of the CALL_EXPR, and simplify_aggr_init_expr of gcc/cp/semantics.cc puts
// the address of the slot at argument 0.
inline bool is_built_object_argument(tree callee, int index) {
    return index == 0 && callee != NULL_TREE && TREE_CODE(callee) == FUNCTION_DECL && DECL_CONSTRUCTOR_P(callee);
}

// True when FUNCTION is a function of the global namespace of a library
// header named NAME.
inline bool is_library_function(tree function, tree name) {
    return DECL_NAME(function) == name && library_of(function) == Library::c_library;
}

// The number of the first argument of a call of syscall(), through its
// location wrappers and conversions.
inline bool syscall_number_of(tree call, long long& number) {
    if (argument_count(call) == 0) {
        return false;
    }
    tree argument = argument_at(call, 0);
    for (int depth = 0; argument != NULL_TREE && depth < kTypeDepth; ++depth) {
        argument = tree_strip_any_location_wrapper(argument);
        if (TREE_CODE(argument) != NOP_EXPR && TREE_CODE(argument) != CONVERT_EXPR
            && TREE_CODE(argument) != NON_LVALUE_EXPR) {
            break;
        }
        argument = TREE_OPERAND(argument, 0);
    }
    if (argument == NULL_TREE || TREE_CODE(argument) != INTEGER_CST || !tree_fits_shwi_p(argument)) {
        return false;
    }
    number = tree_to_shwi(argument);
    return true;
}

}  // namespace crucible_plugin
