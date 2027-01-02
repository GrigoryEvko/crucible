// The family live borrow: the kind stale-borrow of the rule view-escape.  A name
// of a function holds a borrow, such as the View of a HeapArray.  Then a move, an
// assignment, a call or the end of a scope ends the borrowed object, and a later
// use of the name reads dead storage.  The rule refuses that use.
//
// Live borrows
//     A value holds a borrow by the facts of its type (escape.cpp, the borrow).
//     The walk gives each such value a set of loans.  A loan has a place, a route
//     and targets.  The place is the borrowed object.  The route is the owners
//     that have the borrowed object behind them, and the targets are the borrowed
//     classes with an end (route.cpp).  The address of an object and the initializer
//     of a reference give a loan with no route.  A call gives its result a loan of
//     each argument that the result reaches into, and the loans that the argument
//     holds.  So no list names the doors: the type of the result and the type of
//     the parameter give the loan.  An argument of a class that derives from the
//     class of its parameter lends by its own class, because a mixin can cast
//     *this to the derived class, and an empty base class reaches nothing.  A
//     closure holds a loan of each object that it captures by reference, and the
//     loans of each captured value.  The result of a call of a closure takes a
//     loan of a captured object by the route of the result into that object, as
//     a call that takes the object by a reference gives (add_capture_loans).  A
//     class that states calls_erased{} of foundation/core/TypeParts.h, such as a
//     CallRef, holds the loans of the closure behind it, and each call that gets it
//     can run the closure.  A function that a door binds to an object is such a
//     closure too (the bound calls).
//
// Places
//     A place is a root and a path.  The root is a local, a parameter or the slot
//     of a temporary.  A step is a field, a dereference or an element, and each
//     element of an array is one place.  A base class is the same object.  Two
//     places overlap when one path starts with the other one.  A reference local
//     and a pointer local name the place of their initializer, until a different
//     store.  std::move, std::forward, std::as_const and __builtin_launder give
//     their argument back.
//     The placement operator new gives its pointer argument back, so a build
//     through its result is a store into the place of that argument: the slot of
//     an Option builds a payload whose move runs code that way (identity_position).
//     The slot of a temporary pointer names the place of its initializer, as a
//     pointer local does, because the front end keeps the address and the result
//     of a placement new in such slots, and a temporary pointer as a value names
//     what its slot names.  A pointer that a call gives back names the object that
//     the call lends to it: the one place of the loans of the result, as the
//     object of a call through such a pointer takes them.  An element of a run is
//     one place, so the slot of the run of a FixedList, the first slot of a
//     SmallList and the slot that build_at of a FixedArray launders name their
//     list, and an append into such a list stores into it.  Loans of two places
//     name no place (fail open).  Such a slot that names an object behind a
//     pointer of a local names the one place of the loans of that local, the
//     object that its pointers reach: the slot that free_slot_() or a claim of a
//     SegmentList gives names the list.  A pointer local itself names no such
//     place, so a read or a move through it stays as it is.  A comma names the
//     place of its last operand, so the range reference of a range loop names the
//     temporary that the front end binds to it through a comma, and that lives to
//     the end of the loop.  A constructor whose object comes through a pointer
//     that names a place stores into that place, and so does a store through such
//     a pointer: the local at the root gets the loans of the value, and the effect
//     on a parameter, such as this, keeps the store (the stores of a borrow).
//     A door of a borrow class that gives a reference or a pointer to its target,
//     as operator* and operator-> of a Ref, names the dereference of the place of
//     the borrow, so a body that writes through a Ref parameter ends its target.
//     A borrow class that a base file declares with the mark names_one_object of
//     foundation/Transfer.h, as a Ref, names one object, so that dereference is
//     one object with the type of the target (names_one_object).  A View has no
//     such mark, because its doors give the elements of a run.
//
// Parts
//     A door of a part gives a reference to one part of a product type at the
//     constant index of its first template argument: std::get of a std::tuple, a
//     std::pair and a std::array (kPartClasses), and a member function that a
//     base file declares with the mark gives_indexed_part of
//     foundation/Transfer.h, as Record::at carries it (states_indexed_part).  The
//     mark states no part on a class with the mark sum of foundation/Linear.h,
//     and a door whose first template argument is no constant index gives a
//     loan of its whole object.  FixedArray::at gives only a const reference,
//     and each change of an element goes through a door of the whole array,
//     so a part of it would change no finding.  The loan
//     of a door of a part, and its name as an argument, is the part at that
//     index, a step with the index.  Two parts of different indices are two
//     objects.  A part overlaps an element of no index and each field of its
//     object, because the walk does not map an index to a field.  So a move of
//     one of them gives the loans of the other one to the new owner too, and the
//     loans also stay on their place (fail closed).  A sum type, such
//     as a std::variant or a OneOf, states no part: its alternatives share
//     storage.  Each other door gives a loan of its whole object.  An element of an array at
//     a constant index that is not negative is the part at that index too, so two
//     constant indices name two objects, and an index that the unit does not know
//     matches each of them (fail closed).  A name of a structured binding names the part
//     that its door gives (name_bound_part), of the object behind a reference or of the
//     hidden object of a binding by value.  That object ends with the scope of the binding.
//     A door gives a part by an index, and a loan can stand at a field.  So a door of a named
//     object matches each field, and when one part leaves that object, a loan of the whole
//     object stays there and ends with it (fail closed).  The hidden object of a binding has no
//     other name.  When it has one owner that the part can be, the part is that field, so the
//     owner leaves by the name.  When it has two, the name gives the loan no place (fail open).
//     The units bound_parts of the plant plant-stale-borrows and of the control
//     control-live-borrows pin these forms.
//     A member of a std::pair whose class has a move is the part at its index, so
//     pair.first and std::get<0> name one object (pair_part_of).
//     The operator* and the operator-> of an owner class, as a Box, give the one object
//     of the owner, and that object is a part with an index of its own
//     (is_owned_object_door, kOwnedIndex).
//     So a move out of *box and a use of box->member meet, also through a callee, and two
//     members behind one Box are two objects.  When the owner has the object behind a
//     pointer (owner_route), a move of the owner keeps the object.  A borrow of the object
//     then goes to the new owner, and a name of the object stays good.
//     Limits: a name of the object of a Box stays on the first Box, so after a move of
//     the Box a move through the name is no event for the new Box (fail open).  An owner
//     whose operator* gives a different object after a step reads as one object (fail
//     closed).
//
// Loans of a parameter
//     A parameter of a borrow class, as a Ref or a ViewMut, names an object of the
//     caller that has no name in the body.  A value that the body copies or derives
//     from the parameter holds a loan of that object, at the place behind the
//     parameter (loans_of_name).  So two references out of one ViewMut name one run,
//     and a copy of a Ref names the object of the Ref.
//     A parameter of a class that holds a borrow class in a member, as a handle with a
//     Ref, gives a copy of itself or of the member the same loan, also when the body gets
//     the handle by a reference or as its own object (loans_of_copy).  So a handle that
//     moves itself into a local still changes the object of its caller.  After a store
//     into the member, a copy of it holds no loan (fail open).
//     The name of the parameter itself holds no loan, as the name of a parameter by a
//     reference holds none.  So a store through a Ref after a move builds the object
//     again, and it is no use of the moved object.
//     After the body gives the parameter a different borrow, a value of the name holds
//     only the loans of that store.  A path that does so counts for the joined path
//     too (fail open).  A borrow class that states no target, as a ViewCursor, gives
//     no loan (fail open).  The unit parameter_loans of the control
//     control-live-borrows pins the correct forms.
//
// Ends
//     These events end a loan:
//       the end of the scope of its root
//       the end of the full expression of a temporary, for a loan of its storage (the
//           temporaries)
//       an assignment of an object that has an owner of the route in its bytes, or
//           a target in a member of a union
//       a move of an object that has a target in its bytes, and a move of an
//           object of a class that states linear{} for a loan of its own bytes
//       a move of an object for a borrow of its own bytes that a door gave, and
//           an assignment or a consume of an object for such a borrow of a part
//           of it (the own bytes)
//       a call that takes such an object by a move, when its result cannot hold
//           the owner and its body ends it
//       a call that takes the place by a reference that is not const, when its
//           body ends an owner of the route or a target
//       a call that takes an object by a reference to const, when the object holds a
//           mutable member and a body of the unit ends an owner in it
//       the end of a local that holds a borrow of the place, when its destructor in the
//           unit, or the one of a base or a member, ends an owner there, as a guard
//           does.  The end of a temporary, of a parameter by value and of an object
//           behind a Box counts as no such end (fail open)
//       a call that consumes an owner and takes a closure with a loan of it
//       a door of an owner of a resource by its number that takes the owner by
//           an rvalue reference (the numbers)
//       a door of a container that ends an element or moves one, for a borrow of
//           elements (the displaced elements)
//     A write through a borrow does not end that borrow.  A call through a
//     reference does not end the object itself, and a target is no such object.
//
// Temporaries
//     An initializer builds the members of its object, and an initializer inside of it
//     builds a member or a base part of the same object (built_part_).  So an owner that
//     moves into a Record, whose elements stand in base parts, ends with that Record.
//     A temporary ends with its full expression, unless a name keeps it alive.  So a
//     name that keeps a View of make().view() reads ended storage, and a read of that
//     View in the same expression is correct.  Two facts must hold for the end of a loan
//     that no move gave the temporary (ends_with_temporary).
//     First, the call proves that its result names storage of its argument (is_lent):
//     CRUCIBLE_LIFETIMEBOUND marks the parameter, or the call is a door of an object
//     whose own borrows can name no target of the result (names_argument).  A value that
//     a call takes proves nothing: a run can have the element type of the value that
//     fills it, and an arena builds its own object from a value.  A door and a constructor
//     carry the fact on, when the borrow can name a target of the next result
//     (passed_loans).  Each other call drops it.
//     Second, the storage ends with the temporary.  It is the own bytes of the
//     temporary, or the storage of an owner in it.  A facade that holds only a borrow, as
//     a CText or a View of a View, ends no storage.
//     Limit: a function with no mark that is no member gives no proof, so a View that it
//     takes from a temporary stays (fail open).  The rule lifetime-twin asks for the mark
//     on such a parameter by a const reference.
//     A member of a temporary that holds a borrow gives its borrow on, because no name
//     holds it (add_loans_of_temporary).  So the View of Holder{view}.words stays a borrow
//     of the object that the View names.  A member of an initializer has the borrows of its
//     own value.  A member of the result of a call has the borrows of the whole result,
//     unless the result has two parts that hold a borrow and the borrows name two objects.
//     Then no fact tells which part has which borrow, so the member gets none (fail open).
//     The unit temporaries of the control control-live-borrows pins the correct forms.
//     An object behind a temporary borrow, as to(object)->member, borrows what the temporary
//     borrows (borrow_temporary).  So a View of that member ends with the owner behind the
//     Ref, as it does through a named Ref.  A call that writes or lends the object through the
//     temporary records no effect on it, as in to(object)->run(job) (fail open).  The units
//     temporary_borrows of the plant plant-stale-borrows and of the control
//     control-live-borrows pin the Views.
//
// Loans of a member
//     An object with two members that hold a borrow, as Two{one.view(), other.view()}, has the
//     loans of both, and each loan has the member that holds it (Loan::member).  So a read of
//     two.first is a use of the loans of this member alone, and a store into it replaces them.
//     A copy of the whole object keeps the members.  A loan that a call gave has no member, so
//     each member can have it (fail closed).  A member of an inner object counts as the member
//     of the outer object that holds it, and a member of a base tells nothing about the object
//     (fail closed).
//     Only an object with one name tells its members (tells_members).  A second name, such as a
//     reference, a pointer, a capture or an argument that a callee can write or keep, can move a
//     borrow from one member to the other one.  So the walk looks at each address that the whole
//     body takes, and it lets only a closed list pass: a read through a const parameter of a call
//     that can not keep the address (only_reads), and a store that the compiler wrote
//     (note_plain_store).  A union, and a class with a written constructor or assignment, tell no
//     member either.  In each such object, each member has each loan (fail closed).
//     A door that gives a reference to a borrow, as lender.look() and the hook of a structured
//     binding, gives the borrows that its object holds (loans_behind_door, give_bound_loans).
//     A Record with two borrows of different objects gives none, because the index of the door
//     tells no field (fail open).
//     The units two_members of the plant plant-stale-borrows and of the control
//     control-live-borrows pin these forms.
//
// Right to write
//     A linear owner of a run in storage that it does not own, as an OwnedRegion of an
//     arena, gives no storage back at its end.  But it is the one holder of the right to
//     write that run, so an older View reads beside no writer only while the caller keeps
//     the owner.  Such an owner has an end, as an owner of storage (holds_write_right).
//     So a call that takes the region by a value and does not give it back ends each
//     borrow of the run, also when the callee has no body in the unit.  A move to a new
//     name, a callee that can give the region back in its result, and a frame door that does
//     so keep the right with the caller, and the borrows go to the new owner.  A write in such
//     a frame door is no end: the same thread reads the new values after it, as with a
//     HeapArray.
//     A callee with no body in the unit that gets the region, or an object with a region in
//     it, by an lvalue reference ends no borrow: a region has no assignment, and the kind
//     hidden-move refuses a body that moves an object of its caller away.
//     The run is a part of an arena, and the region held it no longer than the arena.  So a
//     region that leaves for no known place keeps its loans on its old place, and the end of
//     that place ends them at the latest (transfer_loans).
//     A class with no destructor can hold a region in its bytes, as a job, a Record or an
//     Option does.  Such a holder has an end too, because the right ends with it
//     (right_owners_in), and its trivial move tells where the region went (end_trivial_move).
//     Limit: release() itself ends no borrow, because the token of the region stays with the
//     caller (fail open).
//     The units handed_regions of the plant plant-stale-borrows and of the control
//     control-live-borrows pin these forms.
//
// Displaced elements
//     A FixedList and a FixedText keep their elements in their own bytes.  A door such
//     as take_last(), remove(), insert() or clear() ends an element or moves one, and it
//     gives no storage back.  So a View that is older than the call has a wrong count or
//     reads a different element, also when an element is a number and has no end.  The
//     door says so with the annotation displaces_elements of foundation/Linear.h, and no
//     name of a door stands here.  The call ends each borrow of an element of the
//     container.  A body that calls such a door on an object of its caller gives its
//     effect the types of the elements.  So a member function that clears a list of its
//     object ends a View of that list, and a View of the same element type in a different
//     list of the object (fail closed).  A Ref of the whole container reads its new
//     state, and set() of one element displaces none.  The units displaced of the plant
//     plant-stale-borrows and of the control control-live-borrows pin these forms.
//
// Numbers
//     A class that states owns_by_number{} of foundation/Transfer.h, such as a
//     Handle, owns a resource of the kernel by its number, and a class that states
//     refers_by_number{}, such as a HandleRef, refers to it.  The first type
//     argument of each names the resource, so the borrow has it as a target and the
//     owner has it behind itself (route.cpp, the numbers).  The doors of the owner
//     that take it by an rvalue reference end the number: a member of the owner,
//     such as depart(), and a function whose parameter names the owner by an
//     rvalue reference in its general declaration, such as with_stream_halves.  A
//     constructor and an assignment of the owner keep the number, so the loans of
//     a plain move stay with the source.  A generic function that forwards a T&&
//     moves the value, so the loans follow it, and the call ends them only by its
//     body, as for each other owner.
//     Each class that the source defines with a borrow mark gets the answer of its
//     targets at its definition, so a borrow class with no target is a finding of
//     the kind number-borrow also when no call names it (route.cpp, the numbers).
//     An instance of a class template gets the answer only when a body asks for
//     it, and a class whose targets meet a class that the unit never completes
//     gets no closed answer.  Such a class gives no finding of the kind (fail open).
//
// Ends beside a borrow
//     One argument of a call can give a borrow, as a View or the capture of a
//     closure, and a different argument can give its object by a reference that is
//     not const, by a move, or by a closure that captures it so.  The callee can end
//     the object through the second argument and then read the borrow, so the call is
//     a use of the borrow after that end.  The effects of the body judge the end, as
//     they judge a later use.  One closure that captures the object by a reference
//     that is not const and holds a borrow of it is both arguments, because its body
//     can end the object through the capture and then read the borrow.  A closure that
//     holds an owner by value and a borrow of its storage is both arguments too, when its
//     body reads the borrow after the end of the owner (the order in a body).  A borrow class
//     counts also when its argument can write, as a walk that a fold takes by an rvalue
//     reference and as a View of the payload of a Box that is not const.  Two borrow
//     classes that can both write the same types at one place name two parts of one run,
//     as the halves of a ViewMut, so they judge no pair.  A Ref of the owner is no such
//     part, and it ends the borrow.
//     A plain reference or a pointer that can write is a second name of its object, and no
//     borrow.  But a reference to an object that an owner keeps behind its own pointer, as the
//     object of a Box or a member of it, borrows this owner (is_behind_owner).  So such a
//     reference counts in an argument and in a capture, beside an argument, a closure or a
//     capture of the same closure that can end the owner.  The units captured_references of
//     the plant plant-stale-borrows and of the control control-live-borrows pin these forms.
//     A member function of a container of the standard library that takes a position of its own
//     element by a value, as erase(), reads the position before it ends the element, by the
//     contract of the container.  So such a call is no use.
//
// Order in a body
//     A function can get a borrow in one parameter and its owner in a different one, and a
//     closure can hold both as captures by value.  The body can read the borrow first and then
//     end the owner, or move the owner into a home that lives on.  The effect of a body has no
//     such order.  So the walk of the body assumes a loan from each parameter or capture that
//     holds a borrow to each owner whose types agree (assume_parameter_loans,
//     assume_capture_loans).  It moves that loan with the owner and ends it with the owner, as
//     for a local.  A read of the borrow after that end is a fact of the body and no finding,
//     because the body does not see if the borrow names the owner (StaleUse::pair).
//     Such a fact only adds a finding.  A call that gives the borrow and its owner to such a pair
//     is the finding when the body has the fact (StaleUse::needs): a call that gets the owner by
//     a value (note_end_beside), a call of the closure (check_owned_capture), and a call that ends
//     the captured owner through an object with the closure in it (check_inner_captures).  Such a
//     call with an assumed loan is a fact of the body around it, so the facts close over the
//     calls of the unit (close_orders).
//     A callee that gets the owner by a reference and ends it needs no fact: the call counts, also
//     when the body reads the borrow first (fail closed).  The walk can miss a read, as the one of
//     a copy or of a destructor, so no fact is no proof of the order.
//     An assumed loan judges no store and no other pair of arguments.  A late read that the walk
//     of the callee does not see gives no finding for an owner by a value (fail open).
//     The units orders of the plant plant-stale-borrows and of the control control-live-borrows
//     pin the order of parameters, and the units closure_orders the one of captures.
//
// Borrows through a capture
//     A closure argument also holds each loan that its captures hold: the loans of a
//     captured local, such as a View that the closure captures by reference, and a
//     copy of a borrow.  Its own captures are no such loan, so a capture of the
//     object itself stays with the ends beside a borrow.  Beside an argument that
//     gives the object of such a loan, the call is a use of the loan.  The callee
//     changes the object when it ends an owner of the route or a target, and also
//     when it moves such an owner out of the object, into a call or into a local.  A
//     move counts also when the body gives the owner back: while the owner is away,
//     the callee can lend its storage under a unique borrow and run the closure,
//     which reads the same bytes.  A frame door changes the object too, when it
//     lends the object in place to the call operator of a closure: under a unique
//     borrow, or by a reference to a member or an element of it, and the lent types
//     meet the types that the loan names.  A lent owner lends the objects behind its
//     pointers too, so a View of an array meets a lend of the array.  A frame
//     door that gives its body a unique borrow by a reference that writes the
//     borrow, as the rvalue reference of a forwarding parameter, lends the object
//     of the borrow too.  The lent types hold the class of the borrowed object and
//     the typed objects behind the pointers of its owners, so a unique Ref of an
//     array lends its elements.  A reference to the object itself is a
//     second name of it, as a capture of the object itself is.  Each use of the loan
//     counts, also a read of its size.  A function with no body in the unit that
//     gets the object and the closure can lend the one to the other, so it changes
//     the object too.  Such a use comes after each other use at the end of the unit,
//     so a finding of a different form at the same place keeps its text.
//
// Transfer
//     A move of an owner keeps the storage behind it, so each loan whose route has
//     a class in the bytes of the moved object goes to the new object.  A call
//     whose result can hold the owner gives the loan to the object of the result.
//     When different arguments can keep the owner too, the body of the callee tells the home
//     (the homes of an owner).
//     An owner that keeps the object behind its pointer, as a Box, comes on the way of the loan
//     (add_keepers), so the end of the Box ends the loan.  When the object leaves the Box again,
//     the Box goes out of the way (loan_without_keepers).
//     An owner can also leave its wrapper, as the array leaves in take() of a class
//     that holds it.  Then the result cannot hold the wrapper, but it can hold each
//     owner of the route whose own pointers name a target.  The loan goes to the
//     result, unless the body of the call ends such an owner.  When the result holds
//     no owner of the object, and one different argument by a pointer or a reference
//     that is not const can hold the object, as the pointer of std::construct_at
//     does, the loan goes to the object of that argument.  A call that takes the
//     object by a reference that writes it can move a member out into its result,
//     as take() of a keyed holder gives its array out (the homes of an owner).  An object
//     behind a pointer is no local of the body, so a body that moves an owner into it ends
//     nothing.
//     The front end gives a trivial assignment of a class from a temporary as a read
//     of the temporary through its address, so the store gets the loans of the
//     temporary, as an assignment through operator= does.
//
// Homes of an owner
//     A call can give an owner more than one home, by the types alone: run_step(workspace,
//     std::move(items)) gives it back, trade(slot, std::move(items)) keeps it in the slot,
//     and list.take_last() gives one of the elements out.  So each loan of the owner gets one
//     form for each home, with a question to the body of the callee (HomeCall).  The forms of
//     one owner have one split.  An event ends only the form at its place.
//     The walk of each body answers for its own parameters (Homes): the result or the object
//     of a parameter that gets the owner, and an exit that leaves the owner where it was.  A
//     body that gives its parameter on to a different callee has a step, and the end of the
//     unit closes the steps (close_homes).
//     A use is stale when each home that counts has an end there (stale_text).  The homes that
//     count are the ones whose questions all have the answer yes.  When no home has, the
//     owner is in one of them all the same, so each one counts.  Two forms with the same
//     questions are one home on two paths, and one of them is enough.  The two homes at a door
//     that gives an owner out of its object are two paths too: take() of a holder either gives
//     its array out or it does not.  But when a call carried the borrow into a list, the
//     walk only guesses its home, so both homes must have an end (has_paths).
//     A callee with an answer that the walk knows at once, as std::exchange, needs no split
//     (one_home).  A loan with kMostHomes questions gets no further home (fail open).
//     A body can also end an owner in its new home.  So the walk of the body keeps the owner of
//     one parameter as a guest in the object of the other one (take_guests).  An end of the
//     place of a guest is an end of its parameter, and a call that gets the object counts for
//     the guest when the object has one owner of its class.  With two such owners, only an end
//     in the body itself tells which one ends (fail open).
//     A call can also take one owner out of an object by value, and the other owners end with the
//     parameter.  So the body tells the path of each part that stays (note_left_parts), and a
//     borrow of such a part ends with the call.  A body that gives the whole object on to a
//     second callee tells no path (fail open).
//     Two forms can also stand on two paths that join, as after a loop with one pass or with two.
//     An end in one of them is enough there (are_of_two_paths).
//     The units owner_homes of the plant plant-stale-borrows and of the control
//     control-live-borrows pin these forms.
//
// Turn of a body
//     A call that gets an owner by a reference and moves it ends each borrow of the owner, because
//     the record of a body has no order and no path (fail closed).  One form of a body has a proof:
//     swap() and its kind only turn the owners of their parameters.  Each parameter is a reference
//     to an owner, and the body is a row of whole moves between their objects and its locals, each
//     one into an object with no owner.  So there is no branch and no other call, the body ends no
//     owner, and each owner has one new home (turn_of_body, turned_homes).
//     The caller can come before the body.  Then each loan of the owner gets a form at each object
//     that can be the new home, with the ends from before the call, and one form in the old place,
//     with the ends of the call (Exchange).  The answer of the body picks one of them at the end of
//     the unit (HomeCall::is_turn), and with no answer it is the old place.  The forms multiply
//     with each such call.  So a loan with kMostTurnForms forms asks no more, and each later call
//     judges it in its place (fail closed).
//     The units owner_swaps and split_homes of the plant plant-stale-borrows, and the units
//     owner_swaps and many_owners of the control control-live-borrows, pin these forms.
//
// Bound calls
//     A door can hide a function with its object: bind<&Member>(object) of a CallRef, of<&run>(frame)
//     of an ErasedCall, and a CallRef of an object with one call operator.  Such a call is a closure
//     that captures the object by a reference and gives its arguments to the function.  So the result
//     of the door has the loan of that capture (add_bound_loan), and each call that gets the result can
//     run the function.  The record of parameter 0 of the function tells what the body does to the
//     object, and at the end of the unit it is the record of the capture (adopt_bound_calls).
//     A door counts by its form and by no name: it gives a class with the mark calls_erased{}, it takes
//     one reference, and one of its template arguments is a function.
//     A borrow that only such a call brings has no other finding.  So a chain of stores gives one only
//     when each call of the chain is known to store the borrow (reaches_holder).
//     Limits (fail open): a function with no body in the unit, an object whose call operator is a
//     template or has overloads, and a call out of an array of calls.
//
// Counted lists
//     take_last() gives one owner out of a list, and no type tells which one.  The count of the
//     elements tells it.  The walk counts a list that is a whole local of the body, whose elements
//     have an end, and that starts with no element.  Its address goes only to the doors with the
//     annotations adds_last_element, takes_last_element and empties_holder of foundation/Linear.h,
//     to its destructor, and to calls that only read it (count_at).  So nothing else changes it.
//     While the list has room, append() gives each loan of the owner the next position, and the list
//     is its one home.  In a full list, the owner ends with the argument.  But when the result can store
//     it, as the Full of a linear value does, the body tells the home.  take_last() takes each loan
//     at the last position into the result, and it ends none of the others.  When the result cannot
//     hold the owner of a loan at the last position, the body of take_last() tells the end of it.
//     Two paths with a different count join to no known count.  The same holds for two doors of the
//     list in two arguments of one call, which the language does not order (forget_unordered).  Then
//     the doors judge the list as each other object.
//     The units taken_elements of the plant plant-stale-borrows and of the control
//     control-live-borrows pin these forms.
//
// Limits of the homes
//     With no known count, as for a list behind a reference, no fact tells which element a door gives
//     out.  So after take_last() the end of the list and the end of the element both have to come
//     before the use (fail open).  The unit uncounted_lists of the control control-live-limits pins
//     this limit.  A body that keeps the owner on one path and ends it on a path that the program
//     never takes, as append() of a full list before an expect(), ends the borrow (fail
//     closed).
//     The test borrow_programs of the guard compares random programs with their runs under
//     AddressSanitizer.
//
// Own bytes
//     An object that holds its elements in its own bytes, as a FixedArray or a
//     FixedText, keeps them at the old address when it moves, and a View of them
//     then reads the moved-from source.  A borrow class that a door gave, as a
//     View, a TextView or a Ref, is a loan of the bytes.  An address, a reference
//     local and a reference result name the object, and the rule use-after-move
//     judges a use of a moved object by a name.  A whole move, by a move
//     constructor, a move assignment or a trivial move of std::move(name), ends
//     each such loan.  A consume, as an rvalue member or a call that takes the
//     object by an rvalue reference, and an assignment of the object itself leave
//     a usable object in place.  So a borrow of the whole object reads its new
//     state, and only a borrow of a part ends, as a View keeps the count of the
//     old elements.  An assignment of an element through a door of a borrow names
//     the whole object as its place, and it ends nothing.
//
// Stores of a borrow
//     A call can store a borrow of one argument in the object of a different
//     argument: a setter of a holder, or an out argument.  The walk of each body
//     records the effect: for a parameter by a reference or a pointer, this too, and for
//     a parameter of a borrow class, as a Ref or a View,
//     the parameters whose borrows the body stores in its object, and the steps,
//     the calls that pass the two on.  A stored value names the parameters that the
//     loans of a result name: a call carries a borrow of each argument that the
//     route of its result reaches, with a mark or with none (lent_class).  So the
//     effect follows a getter, a plain function, a closure of the caller, and a
//     chain of them.  A value that holds no borrow carries none, and a value given
//     to a pack names no parameter, as make() of an arena builds a copy.  At a call,
//     each argument that writes an object of a class that holds a borrow is a
//     holder.  Its local gets a loan of each other argument that its class can
//     borrow, with the call as the condition of the loan, and no loan of itself.
//     The end of the unit joins the steps to their least fixed point, with no
//     bound, and it keeps a use of such a loan only when the callee stores that
//     argument there.  A later call can carry the stored borrow on into one more holder.
//     Then the loan of that holder has the two calls as its conditions, and a use counts
//     only when each of them can store (Loan::carriers).  The fixed point answers for the
//     first call.  For a later call, carry.cpp must prove that its body stores nothing, so
//     a body that it cannot classify is a store, and so is each call past kMostCarriers
//     (fail closed).  A later call only takes a finding away, and only with a proof for the
//     whole chain.  The units carried_stores, far_chains and chain_numbers of the plant
//     plant-stale-borrows and carried_stores of the control control-live-borrows pin these forms.
//     A store can go into an object that a borrow names: an element of a View, the target
//     of a Ref, or the object of a name that comes out of one of them, as the element of a
//     range loop.  Then each local that this borrow can name holds the stored borrow too
//     (lenders_behind), and an object of the caller gives the effect of its parameter.  The
//     walk does not know which element gets the value, so the local keeps its other loans
//     until it gets a new value as a whole (fail closed).  An object behind const is a holder
//     when a mutable member of it can keep a borrow (holder_class), also when a closure
//     captures the object (can_keep_borrow).
//     The units element_stores of the plant plant-stale-borrows and of the control
//     control-live-borrows pin these forms.
//     A local that a call fills counts as a holder of the parameters too, because
//     the body can store that local in the object of its caller.  In
//         Keeper local{}; local.keep(block); inner_ = local;
//     no assignment gives the local a borrow of block, and the store of inner_
//     names only the local.  So the local keeps the step of the call keep, and the
//     store of inner_ passes the step on with the call as its condition.  With no
//     such step the caller ends block and reads inner_ with no finding.  The unit
//     stored_results of the plant plant-stale-borrows pins this form, and the same
//     unit of the control control-live-borrows has a call that stores nothing.
//     A member with the annotation empties_holder of foundation/Linear.h, as
//     clear() of a FixedList, ends each element of its object.  So its call
//     leaves the local of its object with no loan, as a store of an empty value
//     does, after the call reads the loans as a use.  The rule trusts the
//     annotation only in a base file, so a class outside the base with its own
//     clear() keeps its loans, and so does a local whose part the call takes
//     (fail closed).  The units empties of the plant plant-stale-borrows and of
//     the control control-live-borrows pin these forms.
//     A copy or a move of its class gives a whole local a new value, so the local
//     drops its old loans.  An assignment operator of a different class, and a
//     compound operator such as +=, can write one member and leave a View in a
//     second one, so the local keeps its loans at such a call (fail closed).  The
//     units part_assigns of the plant and of the control pin these forms.
//     The borrow checker of Rust draws the same line.  It accepts a new value of the
//     whole holder before the next store, and a new value of a local slice.  It refuses a
//     second keep(block) and a second assignment of one member after block changed.
//
// Stores of a closure
//     The body of a closure can store a borrow in an object that it captures, as an
//     arm of match does that keeps its payload.  The walk of the body gives the effect
//     on that capture the source of the borrow: an argument of the closure, a capture
//     by value, or a second captured object.  A call that gets the closure can run it.
//     So at the call each captured object that the closure can write is a holder of the
//     other captures and of the other arguments, with the store of the body as the
//     condition of the loan.  A captured local gets the loans.  A captured object of the
//     caller, as this is, gives the effect of the body a step, so the caller of a member
//     function sees the store of an arm.  A closure inside a closure gives its step to
//     the capture of the outer one.  The end of the unit judges the condition, because
//     the unit can read the body of a generic closure after the call.  A call that only
//     keeps the closure counts as one that runs it (fail closed).
//     A closure can write a const object too, through a mutable member that keeps a borrow
//     (can_keep_borrow).  When it captures the name of an element, each object that the name
//     can stand for is a holder (keeping_captures).
//     The units closure_stores and captured_members of the plant plant-stale-borrows and of
//     the control control-live-borrows pin these forms.
//
// Borrows of a local
//     A call can store a borrow of a local in an object of the caller, as a setter of a
//     holder does.  The local ends with the frame, and the caller then reads dead
//     storage.  When CRUCIBLE_LIFETIMEBOUND marks the parameter, escape.cpp refuses the
//     call (the stores into a holder).  When a body of the unit makes the store, the
//     effect of the body gives the same kind stored-borrow, with a mark or with none.
//     The walk keeps each such call with its loans, and the end of the unit judges it by
//     the fixed point of the stores.
//     The body itself can make the store through a name that it takes out of a borrow, such as
//     the element of a range loop over an Option of Refs.  The walk knows no name of the object
//     then, but it knows each object that the borrow can name (lenders_behind).  When each of
//     them belongs to the caller, the store is a finding.  When one of them is a local, or the
//     body only assumes a loan, the walk does not know the object, and the store gives no
//     finding (fail open).  The units lent_names of plant-stored-borrows and of
//     control-stored-borrows pin these forms.
//     A local lends two things: a borrow of itself, and each borrow that it holds.  A
//     body that copies a View out of a table of the caller stores no borrow of the table.
//     So the effect tells for each source whether the body borrows the object of the
//     parameter (Stores::objects), and a step tells how its argument names that object
//     (Lending).  A local that holds a borrow is a finding only when the body borrows
//     the local itself.  Each borrow of a second local that it holds is one too.
//     An object that the call takes by an rvalue reference moves to its new owner with
//     its storage, so only the borrows that it holds count.
//     The kind takes no guess.  The types say that a result can borrow each argument whose
//     bytes it could name, and a body that returns a count or a moved element borrows none
//     of them.  So each call between the local and the object must prove its borrow
//     (is_sure_borrow): by a mark, by a door of an object that can hold no borrow, by a door
//     of a View or a Ref, by a constructor that makes a View or a Ref from another one, or by
//     a value that goes into the result.  Each other chain gives no
//     finding, as a free function with no mark that returns a View of its argument, or a
//     constructor with no mark (fail open).  A borrow that such a constructor changed gives
//     none for an object that a call got only for reading, as the key of
//     `table.for_key(key).set(run)` (loans_into).  The kind stale-borrow keeps its reading of
//     the types for a holder that is a local.
//     The walk does not read whether the local moves into the object of the caller after
//     the store, so such a call is a finding (fail closed), as a marked one is.  A callee
//     with no body in the unit tells nothing with no mark (fail open).  The units
//     frame_stores of plant-stored-borrows and of control-stored-borrows pin these forms.
//
// Verified mark
//     A callee with no body in the unit stores a borrow only of a parameter that
//     CRUCIBLE_LIFETIMEBOUND marks.  The unit of the body proves the mark: a
//     function that a caller can lack (external linkage, no inline body, no
//     instance of a template, no constructor and no copy or move of its class) whose
//     body stores a borrow of a parameter with no mark gives the kind
//     unmarked-store of the rule lifetime-twin, for this at the function.  The
//     kind mark-mismatch of declaration.cpp refuses a definition whose marks
//     differ from its declaration.
//     A body can keep a borrow in a way that the walk does not read, as publish() of a
//     PublishOnce does with the exchange of an atomic word.  When the result of such a
//     function holds no borrow, a mark on a parameter can only tell a store.  So the mark
//     counts there too, for each holder that the call gets (fail closed).
//     A body can also keep the address of a parameter in static storage.  Then the
//     function needs the mark too, and the mark must state only this store (the static
//     stores of keep.cpp).
//
// Guessed stores
//     A class can stay incomplete in the whole unit, as the class State of a member
//     Option<Box<State>> does.  A wide reading then takes each value of the outer class
//     as a borrow of each argument that the call of its maker gets, because the walk
//     cannot see what State holds.  No body of the unit can put a borrow into such an
//     object, so the store of the value is a guess.  A guess counts for a use of the
//     borrow in the unit, and a store of the body itself asks for the mark (fail closed).
//     A guess that a closure stores asks for no mark, because the code could answer only
//     with a mark that is not true.  So one form is open: a closure stores such an object,
//     and its maker has no body in the unit, no mark, and a parameter whose type holds a
//     borrow that the object keeps (fail open).  A mark on the parameter of the maker is
//     no guess.  An argument that holds such a class itself passes its borrow on, so it is
//     no guess either.  The units unread_stores of the plant plant-borrows and of the
//     control control-borrows-guarded of utils/plants/lifetime-twin/ pin these forms.
//
// Effects
//     The effect of a body on a parameter is the set of the classes with an end
//     that the body assigns, destroys, moves away or replaces by a store to a
//     pointer of their state, and the calls that take an object of the parameter.
//     A capture of a closure has an effect too.  A body that moves an owner of its
//     caller to a local, and then back, ends nothing, but the effect keeps the moved
//     classes for the borrows through a capture.  Between the two moves the local
//     holds the owner, so each effect on the local is an effect on the parameter: a
//     body that gives the local new storage, or that lends it to a callee that does,
//     ends the borrows of the caller.  The effect on an owner inside
//     the object has the ends of a path that come before the owner leaves the object,
//     and the end of a local that still holds it.  So expect() of an Option moves the
//     payload out, clears the Option, and ends no owner inside it.  The walk of each
//     body gives its effects, and the end of the unit joins them along the calls.  A
//     function with no body in the unit can end each owner that the type of its
//     parameter owns, apart from a class that keeps its blocks and that no code can
//     move or assign (route.cpp, the owners and ends).  The front end declares an
//     implicit assignment of a class only when a lookup needs it, so the owners of
//     a class with such a lazy member wait for the end of the unit, as the owners
//     of an incomplete class do (keep_taken_owners).  Then a lookup in a later body
//     counts for each body.  A member that no lookup of the unit declares reads as
//     one that can assign the class, because the walk declares no member (fail
//     closed).  The unit kept of the control control-live-borrows and the unit
//     lazy of the plant plant-stale-borrows pin the two forms.  The effect names
//     classes and not parts, so a call that ends an owner in one member of its
//     object ends a borrow of the same class in a different member too (fail
//     closed, the unit member_moves of the plant).
//
// Order
//     The walk reads the statements in their order.  A condition joins the state
//     of its branches, and a loop gets two passes, with the states of each break
//     and each continue.  A do-while loop with a false condition, as the body of a
//     macro, gets one pass, and so does a range loop over an Option (is_last_step).
//     A new pass over the site of a loan gives the new value a
//     loan of its own, so a local that keeps the borrow of the pass before keeps
//     its ends.  A copy of a name is a use of it, so a chain of copies across the
//     passes gives its finding at the first copy in the second pass.  A loan ends
//     when it ends on one path.  An end counts only from a path on which a name still
//     holds the loan, when a name of the other path holds it.  So a cursor can end its old
//     value and give the next one in one call, and the loop assigns that value to the same
//     name: on the way back no name holds the old value.  A local reads as
//     moved, an owner as given back, and an owner as taken out of its object, when
//     that is so on each path.
//
// Use
//     A use is each evaluation of the name, apart from a store to it and a cast to
//     void.  The hidden cursor of a range loop is a use where the loop copies an
//     element.  The finding has the place of the use, and its entity names the
//     place, the name and the end.
//
// Moves
//     The kind moved-use refuses a use of an object after an event that can leave
//     it moved from, on a route that the rule use-after-move does not see.  That
//     rule reads one body and no type, and it judges a use by the name after a move
//     of the name.  The events are these:
//       a move constructor or a move assignment of the class of the object, from the
//           object (a move)
//       a call that takes the object by a reference that writes it, or as the object
//           of a member function, of a class whose move constructor is not trivial
//           (a call: its body judges the move)
//       a call of a closure that captures the object by a reference (a call of the
//           capture)
//     A call that takes the object by an rvalue reference counts only for the effect
//     of the body, because a try_ door keeps the object when it fails.  Such a call
//     of a callee that is no try_ door counts for a use when its body unbinds the
//     object (the unbinds), or when the unit has no body of it (the hidden moves).
//     Each moved
//     place has a history: an append-only list of its events, of the later calls
//     that can build it again, and of the joins of the paths, in one arena of the
//     unit (history_nodes).  A path keeps only the newest node of each history, its
//     head, so a use and an effect cost one index each.  An assignment, a
//     declaration and a refill door (reset, clear, emplace and assign, the names that
//     the rule use-after-move reads) build the object again, and the history of the
//     place ends.  A use is a read of the name of the object, of a reference or a
//     pointer local that names it, of a part of it, and of a borrow of its own bytes
//     after a call (ends_own_borrow), as the Ref that to() gives.  The object behind
//     the door of a borrow that names one object is a named object too: a move
//     through *ref moves it, and *ref as a whole and ref->member read it
//     (read_door_object).  The object that a store writes through such a door is
//     the target of the store and no use.  A capture by a
//     reference reads nothing, but a call of the closure is a use of each part that its
//     body reads (the reads of a capture).  The object of a refill door is no use.  The
//     address of a placement new is no use either, and the clobber before its
//     constructor builds nothing: the constructor builds the object.  A use by
//     the name after a move of that name into a named object stays with the rule
//     use-after-move, and so does a use of *box after a move of *box, because that rule
//     has a key for each of the two.  The result of a conditional operator is each of
//     its two objects (add_arm_places).  A move into a parameter by value of a try_
//     door stays with this kind, because that rule reads such a door as one that keeps
//     its argument.  At each exit of a body, the head of the history of the whole object
//     of a parameter by a reference or by a pointer, of this and of a capture by a
//     reference goes into the effect (moving), and so does the head of each part of
//     that object, by the path of its fields from the whole object (moving_parts).
//     A pointer parameter names the object at the place that the argument of the
//     caller names, as a reference does, so *p is that whole object, and p plus an
//     offset names an element of a run at it, which is no such object
//     (pointer_parameter_plus).
//     A call that takes the object by a reference that writes it, or a call of a
//     closure that captures it so, builds it again when each exit of the body that
//     the call reaches follows a store of the whole object (has_built_exit and no
//     unbuilt exit).  Such a call ends each earlier path of the history, and its
//     argument is no use.  The end of the unit judges each use with one memoized
//     pass over the nodes (holding_event): an event holds when it is a move, or a
//     call whose body leaves the whole object moved from on one path, and no later
//     call of the path builds it again.  A join holds when one of its paths holds, so
//     a cancel holds only when each path makes the call.  The calls join to their
//     least fixed point.  Complexity: linear in the events, the calls and the uses.
//     A use of a part reads the path of the fields from the moved place to the
//     part, up to the first step that is no field, so a use of an element reads
//     the member that holds it.  For such a use, a call holds also when its body
//     leaves that part, or a part that holds it, moved from or unbound (moves_part,
//     memoized for each taking and path).  A use through a borrow of the moved
//     place, as the arrow of a Ref, reads the part that the borrow names and the
//     fields below its dereference.  A store of a part ends the events of the
//     place for a use of that part or of a part in it (a part_built node), so a
//     store of a member after a move of the whole object builds that member again.
//     The name of the object of a member access reads no more than the access,
//     which reads each history that the name reads.
//     Limits: a function with no body in the unit moves nothing through a
//     reference that writes the object, and the unit of its body proves it (the
//     hidden moves).  The kind hidden-move refuses no body that moves a private member of a
//     parameter, so a function with no body in the unit moves such a part with no finding.
//     A use of the whole object after a move of one part of it, local or
//     through a callee, is no use, because each part stays a valid object (fail
//     open).  A move of a base moves only that part of the object, the
//     walk does not track an object behind a pointer local, behind a pointer
//     parameter plus an offset or behind a borrow of a run, because a run of the
//     walk is one place, two Refs of one object are two places, and a move of the
//     whole object of a member function counts only for
//     the effect, because such a body builds its own object again through its
//     members (fail open).  A move of one member of that object counts in the same body.
//     The order of two calls of member functions is a state of the object, so a move in the
//     first call and a use in the second one is no finding.  A body that
//     stores the object through a second callee builds nothing, and a move of an
//     object into itself through two names, as move_into(held, held), leaves it
//     moved from (fail closed).  A guard that keeps a borrow of the object reads it at
//     each use of the guard, also in a member that only disarms it (fail closed).  The
//     plant plant-stale-borrows and the control control-live-borrows of
//     utils/plants/view-escape/ pin these forms (the units
//     moves, member_moves, ref_moves and pointer_moves), and the control
//     control-live-limits pins the two Refs of one object and the pointer plus an
//     offset.
//
// Reads of a capture
//     A closure that captures an object by a reference reads it at each call, and the
//     object can move between the capture and the call.  So the body of a closure starts
//     with an entry event on each captured object of a class with a move.  A read that the
//     entry reaches goes into the effect of the capture, with the path to the part that it
//     reads (CapturedRead).  A store of the object, or a call that builds it again, ends the
//     entry, as it ends each other event of a history.  A call that can run the closure is a
//     use of each such part (read_by_closure), also when the call only takes the closure as
//     an argument (fail closed).  A call of a second closure in the body adds the parts that
//     the second closure reads (captured_paths).  When one call takes two closures, also
//     inside of one argument, a move by one of them counts for a read by the other one only
//     when a path of the callee runs the reader after the mover (runs_after).  So the two
//     arms of a match are two paths.  The order has the class of each closure (RunNode),
//     so a copy, an alias, a member and a closure around the two keep it.  A CallRef counts
//     as one closure, and a closure that a body puts into a CallRef has no order there, so
//     each order counts (fail closed).
//     The end of a guard in a callee is a run of the closure that the guard keeps
//     (run_by_destructor).
//     Limits: a closure behind a pointer in a class behind a pointer, and a closure behind a
//     CallRef in a member of an argument, give no use (fail open).  Two closures of
//     one class are one closure for the order (fail closed).  A constructor that only keeps
//     a closure counts as a call of it (fail closed).  The units moves of the plant
//     plant-stale-borrows and of the control control-live-borrows pin these forms.
//
// Refused calls
//     The result of a call can tell whether the call moved an object, as in a loop with
//     if (hold(turn)) { return; }.  So a condition that is a call with the result bool, or
//     a !, a && or a || of such calls, splits the path (assume).  Where the call gave false,
//     its move counts only at an exit of the body that can give false (refused_heads).  An
//     exit that gives true counts for no such path, and an exit that gives the result of a
//     second call asks that call.  A try_ door keeps an argument by an rvalue reference when
//     it gives false, as the rule use-after-move reads it.
//     Limits: a result that a local keeps, a result of a different type, such as an Option,
//     and a call that keeps the object when it gives true count as a move (fail closed).  The
//     units moves of the plant plant-stale-borrows and of the control control-live-borrows
//     pin these forms.
//
// Uses of a destructor
//     The end of a scope runs the destructor of each local, in the reverse order of the
//     declarations.  A guard borrows an object before its move and uses it there.  So the end
//     of the scope is a use of each object that the destructor reads (use_by_destructor), and
//     the finding has the place of the guard.  The body of a destructor starts with an entry
//     on each object behind a member of its own object (enter_members), as the body of a
//     closure does.  A closure in the bytes of the guard counts when the destructor can run it
//     (runs_closure).  A destructor that moves or stores such an object is an event of it, as
//     a call that takes a holder is (take_behind).  The destructor of a member runs after the
//     one of its object (add_ended_parts).  Limits: the destructor of a temporary, and a
//     member function that is not const and that the destructor calls, give no use (fail
//     open).
//     The destructor can also read a borrow that the object holds, and its owner ended before
//     (read_by_destructor).  The body tells which members it reads (note_destructor_reads), so a
//     claim that only gives its gate back is no use of a View beside it.  A test of the own
//     state of a member, as is_bound() of the binding of a channel end, reads no channel
//     (tests_own_state).  The pointers of an owner of the base name its own storage and count as
//     no borrow, and a Ref of the pool that gets a share back is one (add_read_types).  A member
//     that names the owner itself reads the owner as it is then, so a guard can fill an array
//     that a move left empty (keep_read_ends).  A destructor with no body in the unit reads each
//     borrow (fail closed).  A container of the base or of the standard library runs the
//     destructor of each element, which its type names (add_element_ends).  An iterator has no
//     such work and ends nothing (reading_destructor).  A class outside the base that writes its
//     copy counts its owners, so its pointers name objects that it keeps alive
//     (copies_as_owner).  The program end_witness of test_borrow_programs.py pins the two.  A
//     class with such a copy that only borrows gives no use (fail open).  A move, a consuming
//     call and a door that states empties{} leave the object empty on that path, so it reads
//     none of the borrows that it held (note_emptied).  A borrow that only the types of a call
//     tell, through a pointer to bytes, gives no use (fail open).  The units late_reads pin
//     these forms.
//
// Unbinds
//     A consuming member that empties the binding of a handle, as close() && of the
//     producer end of a channel, moves no whole object, and the handle stays
//     nameable.  The kind moved-use reads such a call as an event too.  An unbind
//     door is a member with the annotation unbinds_holder of foundation/Linear.h, as
//     unbind() of a ChannelBinding.  The rule trusts the annotation only in a base
//     file.  The events are these:
//       a call of an unbind door, on the whole object that holds the binding: the
//           place of the binding with each field step taken off (an unbind)
//       a call that consumes the object, by an rvalue reference or as the object of
//           an rvalue member, of a callee that is no try_ door (a consuming call: it
//           counts for a use when its body unbinds the whole object)
//       a consuming call of a part of the object, a field or a base part, on the
//           whole object (a lifted event: it counts only for the read of the unbinds)
//     A body unbinds the whole object of a parameter when the history of that object
//     at an exit holds an unbind, or a call whose body unbinds it, and no later call
//     of the path builds the object again (unbinds_whole, a read of the effect that
//     counts only these events).  So the close() of a handle that forwards to the
//     close() of the end that it derives from, or of an end that it holds as a
//     member, unbinds the handle.  A lifted event counts for no other read, so a
//     consuming member that moves one part of its object leaves each other part in
//     use.  A use by the name that a consuming call moves stays with the rule
//     use-after-move, as a use by the name after a move into a named object does.
//     The object of a state test is no use, because the test reads only the state.
//     A state test is a member with the annotation tests_full or tests_empty in a
//     base file, as is_bound() of a ChannelBinding and is_some() of an Option.  The
//     annotations are names of the family linear, so the kind reads them only with
//     must-consume=on or linear-shapes=on, which each build of the tree gives.
//     Limits: a function with no body in the unit unbinds nothing through a
//     reference that writes the object, and the unit of its body proves it (the
//     hidden moves).  A callee that takes the object by an lvalue reference and
//     closes one part of it leaves that part unbound for a use of the part
//     (moves_part).  The units unbinds and member_moves of the same plant and
//     control pin these forms.
//
// Hidden moves
//     A caller reads a call of a function with no body in the unit as no move and
//     no unbind of an object that the call takes by a reference that writes it.
//     The unit of the body proves that reading: a function that a caller in a
//     different unit can lack (external linkage, no inline body, no instance of a
//     template, no destructor and no closure, and a constructor or an assignment
//     operator too) gives the kind hidden-move when its body can leave the whole
//     object of a parameter by a reference or by a pointer to an object that is
//     not const moved from or unbound, or its own object through a member with no
//     && qualifier
//     (moves_whole and unbinds_whole of the effect).  The finding of this has the
//     place of the function.  The fix states the move in the signature: a
//     parameter by an rvalue reference or by value, or a member with the &&
//     qualifier.  Then C++ carries the fact: the rule use-after-move reads the
//     name, and this kind reads each consuming call.  A move of one part of the
//     object gives the kind when a caller can use that part: each member on the way is
//     public, and the object is no object of a member function (is_open_part).  A move of
//     a different part, a store of the whole object again on each path, and a move through
//     a pointer parameter plus an offset give no finding.  So a consuming call of a
//     callee with no body in the
//     unit, or of a function pointer, by an rvalue reference and of a callee that is
//     no try_ door, counts as a move for each use through a second name (fail
//     closed, is_unseen_consuming), and its finding names the call with no body.  A
//     try_ door with no body keeps its rule.  The units hidden of the plant
//     plant-stale-borrows and of the control control-live-borrows pin these forms.
//     A body that can leave an object behind a member of a parameter moved from
//     gives the kind too, also for a parameter by value or to a const object (the
//     members).  The object behind an owner counts for a parameter by a reference when a
//     caller can use that owner (is_open_part).
//     A call through a function pointer shows no body.  So each function that the code
//     takes as a value (function_value) gives the kind too, also a static function, an
//     instance of a template and a closure.  A body that the walk does not read
//     (note_value_of_body) and the initializer of a static give such values too.  A
//     pointer to a generic closure stands for each instance of its operator (fail closed).
//
// Borrow of a sibling
//     A class can hold an owner and a borrow of it as two members, give the owner
//     new storage in one member function, and read the borrow in another one.  Each
//     body alone is correct, and no type of the two members tells that they belong
//     together.  So the store of the borrow is the finding, of the kind
//     sibling-borrow: a store of a body, or a store that a call makes, into an object
//     of the caller, with a loan of a different member of the same object.  The store
//     is a finding for each of these reasons (sibling_end):
//       an assignment can replace the borrowed member, or a public member of it that
//           holds the borrowed object, and ends the loan (replaceable_part)
//       the borrowed member ends before the member that keeps the loan, because it
//           stands after it in the class or in a class that derives from it, and the
//           end of the second one runs code
//       the loan names the bytes of the object, and a copy or a move that the
//           compiler writes takes the loan into a new object
//     A copy or a move that the class writes can take the borrow again, so it is no
//     such reason.  But when it stores the same member of its source, the new object
//     keeps a borrow of the old one, and that store is the finding.  The end of the
//     unit knows which members keep a borrow of their own object
//     (own_borrow_members).
//     A member that keeps the loan and has a trivial end is no finding of the second
//     reason.  Its end reads nothing, no code of the object runs after it, and an
//     order of the members for the layout can be right: the IntrusiveMpscQueue of the
//     base declares its two ends, which name its stub, before the stub.
//     A const member and a member whose class deletes its assignments give no first
//     reason.  Neither does an owner with the word WithHolder that holds one block of
//     plain values, or of an arena, for its whole life (keeps_each_borrow).  Neither does
//     a Ref of the member itself, because an assignment writes the object in place.
//     Neither does a member with a trivial end, such as an inline array of Views: it owns
//     nothing that an assignment gives back, so its storage stays at its address.  A move
//     of an owner hands its loans on, so a borrow of a local whose owner went into a
//     member is a borrow of that member.  A Paired of foundation/core/Paired.h holds the
//     two as one member, and its body stores no loan of a sibling.
//     Limits: a member function of a class with no assignment can replace the storage
//     inside its own object, and the walk of a different class does not see that
//     (fail open).  A store that a call makes into the whole object names no member
//     that keeps the borrow, so the order of the ends is not read there (fail open).
//     The units siblings of the plant plant-stale-borrows and of the control
//     control-live-borrows pin these forms.
//
// One owner for two parameters
//     A body can take a borrow of the object of one parameter, end an owner in the
//     object of a second parameter, and then read the borrow.  It is correct for two
//     objects, and it reads freed storage when the caller gives one object to the two,
//     as table.copy_from(table) does.  So the body has a fact, and the call is the
//     finding, of the kind two-names.
//     The fact: an end of an object behind one parameter also ends each loan of an
//     object behind a different parameter that can be the same object
//     (end_alias_loan).  The two can be one object when their classes are one class, or
//     when one class holds the other one as a member at some depth, as a document holds
//     its name.  The loan can name any part below that object.  The end keeps the two
//     parameters and the fields to the common part (AliasPair), and a use of such a loan
//     is no finding of the body.  this is a parameter as each other one, and the object
//     behind a Ref in a struct of the caller counts as the object of that parameter.
//     The call: two arguments name one object by their names or by the loans that they
//     hold, and the fields from it agree with the fact (judge_alias_calls).  A body that
//     gives the objects of its own two parameters to such a callee has the fact too.
//     A call that gives an owner and a borrow of an element of it is a use of a stale
//     borrow at the call (the ends beside a borrow), with no fact.
//     A caller that takes a Ref by value has a loan of its object (the loans of a
//     parameter), so one such Ref that gives both objects is a finding too.
//     Limits: a callee with no body in the unit gives no fact (fail open).  A body that
//     compares the two addresses first still has the fact, so a call with one object is
//     a finding, although it does nothing (fail closed).
//     The units owners of the plant plant-two-names and of the control
//     control-two-names pin these forms.
//
// Members
//     A member that names one object, as a pointer, a reference or a borrow class
//     with the mark names_one_object, holds the loans that a store gave it: the
//     value of an aggregate initializer, a store of the member, or a copy of its
//     holder (the members of the facts of a path).  The object behind such a
//     member of a local is the place of each loan of the member whose object has
//     the type of the object behind it, as a pointer local names its object.  A
//     loan of a different type names a run that holds the object, so the member
//     names an element of that run.  A member that no store of the body gave a
//     loan, as a member of a holder that a constructor or a call built, names
//     each loan of its local of that type.  So a move of *holder.target moves that
//     object, and a use by the name of the object or through the member reads it.
//     A call that takes the holder, by a reference, by a pointer or by value, can
//     move each object behind such a member.  The body keeps the history of an
//     object behind a member of the object of a parameter, also of a const one,
//     by the path of the fields to the member and a step behind it
//     (kPointeeStep in moving_parts), and the event of the call holds when that
//     history holds (moves_part).  A callee that cannot write the holder reads
//     the object, and a callee whose each exit follows a store of the object
//     builds it again (built_parts).
//     Limits: loans of one member that name two objects of its type, as two
//     members of one type that a constructor fills, name each of them (fail
//     closed).  A run of the walk is one place, so a member that pointer
//     arithmetic moves along a run keeps naming the run, as a pointer local does
//     (fail closed).  A callee that can write the holder reads no object behind
//     it, and a member that a call fills with no loan, as a pointer from an
//     erased address, names no object of the caller (fail open).  The units
//     member_pointees of the plant plant-stale-borrows and of the control
//     control-live-borrows pin these forms.
//
// Records
//     The front end gives a body before the body of a closure in it, and an
//     instance after its use.  So the walk records each use that a call can make
//     stale with its ends, and the end of the unit judges it.  A record holds
//     locations, identifiers and text, so no collection can free a tree of it.  A
//     body that names an incomplete class waits for the end of the unit (the kept
//     bodies of plugin.h), and only its last reading gives records.
//
// Bound
//     Each event of a body reads the loans of the body, so the cost of a walk is the events times
//     the loans.  A chain of calls with several homes for one owner can make many loans.  The walk
//     stops when one name holds more than kMostLoansOfName loans, or when the body makes more than
//     kMostLoans.  Then the function gets one finding that says so, and no use in it is a finding.
//     So a body can never use up the memory of the compiler.
//     A chain of stores gives one loan for each combination of its later calls.  So a body makes at
//     most kMostChainedLoans loans with a later call.  Past that, a loan keeps only its first call, and
//     it counts more often (fail closed).  These loans take no room from the others, so a body never
//     passes one of the two other bounds because of its chains.
//
// Limits
//     A join takes each end of its branches.  Two elements of one array are one
//     place.  A door of a class with no row of the parts gives a loan of its whole
//     object, so a change of a different member of the same type is a finding.  A
//     door that ends a part by an index argument, such as FixedArray::set, ends the
//     whole object, because an index does not prove that the door changes only that
//     part.  A swap in a callee reads as
//     the end of the two owners, and an exchange as the end of the old owner, also
//     when a local keeps it.  An owner that leaves the block of a Box reads as ended,
//     and so does an owner that a match gives to an arm with a borrow of it.  Two owners
//     of one class in one object are one owner, so the one that leaves takes the loans
//     of the other one along.  A function whose parameter names an owner by a number
//     by an rvalue reference ends the number, also when it keeps the owner or gives it
//     back.  The plant plant-live-limits of utils/plants/view-escape/ pins these
//     findings.
//     A container of borrows gives a loan through the store of its door, also when
//     the door builds the element in raw storage with a placement new, through the
//     address that a call gives back or through a pointer of a local that borrows
//     the container (the places).  An element that a door builds through a pointer
//     that names no place, as a pointer from a number, is no store that the walk
//     reads (fail open).  A callee that stores the result of a closure argument,
//     as append_with of a SegmentList, gives a local holder of the caller the loans
//     that the result takes from the captures of the closure, by the route of the
//     holder class into each captured object (add_capture_loans).  A parameter
//     holder takes no step through a closure that the body builds, because such
//     a closure names each object that it captures and not only the objects of
//     its result.  A closure that the body takes as a parameter and gives on
//     takes its step as each parameter does.  So a member function that builds a
//     closure and stores its result in a member of this gives its caller no loan,
//     a known route that the control control-live-limits pins (fail open).  A loan of a
//     store gives no second name to the rule two-names, because only the end of the
//     unit knows whether the callee stores.  A closure with a declared result that
//     holds a borrow gives its result the loans of its captures, and a
//     generic closure gives none.  A closure that captures two owners of one class
//     by reference gives its result a loan of each one, as a call with two
//     arguments of that class does (fail closed).  A call that consumes an owner beside a plain
//     argument that borrows it ends the borrow when its body ends the owner, or
//     when its body moves or lends the owner and a closure of a body captures the
//     parameter of the borrow (the ends beside a borrow).  A capture names the
//     parameter by a reference or a copy, through a temporary, a local, an
//     aggregate, a member that holds a borrow, or a branch of a condition.  It
//     also names the parameter through a borrow that a call derives from it, as a
//     window of a View, when the route of the result reaches the argument, and
//     through each argument of a constructor (add_parameters_of).  A constructor
//     of a class that holds no borrow names its arguments too (fail closed, the
//     plant plant-live-limits).
//     A call that gets the borrow joins the captures of its callee.  A borrow that
//     a call keeps in a different argument, as an out argument, names no
//     parameter (fail open, the control control-live-limits).  A call through a
//     function pointer, and a function with no body in the unit, that gets the
//     owner beside the borrow ends the borrow as a function with no body (fail
//     closed).  The record of a body holds no
//     order, so a read of the borrow before the end is a finding too (fail
//     closed, the plant plant-live-limits), and so is a capture by a closure that
//     runs before the move.  A lend records the lent types and no place, so a lend
//     of a member meets a borrow of a different member of the same type (fail
//     closed, the plant plant-live-limits).  A borrow by a reference that writes
//     it lends its object to a body, and it ends the other borrows of its object
//     only when a body that the call reaches ends them, so a function of a
//     different unit with a parameter such as Ref<T>&& ends none (fail open).
//     The borrowed object gives no erased type to the lent types,
//     because an erased type meets each borrow, so a borrow of an object in raw
//     bytes of the lent object meets the lend only when the borrow is erased
//     too (fail open).  A closure that ends an owner whose
//     storage holds the object of a different argument, as a Box holds a keyed
//     array, gives a finding when the callee lends that object to the closure (the
//     holders).  A
//     member function of that object counts as a lender, also when it only reads
//     the object, because the record does not show which member lends (fail
//     closed).
//     The product gives an arena and a pointer into it to one object (Vigil.h,
//     keep_load_), and its body keeps the owner.  The split mints take a Box and
//     the Ref of its object (SpscEnds.h).  Their bodies move the owner on, but no
//     closure captures the borrow, and a move of a Box keeps its block, so they
//     give no finding.
//     A callee with no body that takes a class which the unit never completes ends
//     only a loan whose route or targets hold that class.  So an end through such a
//     class, of an owner that it reaches by a path that the unit cannot see, is no
//     finding.  The control control-live-limits pins each form.
//     A move of a spent linear object ends a loan of its own bytes only when the
//     types of the loan meet the types in those bytes (names_own_bytes).  A scalar
//     member that is no array element is in no such set, because a count beside a
//     pointer would meet each borrow of the run behind the pointer.  So a borrow of
//     such a member through a door of its class stays past the move.  A borrow of an
//     erased type, as a void pointer, meets the bytes only through a run of one-byte
//     elements.  The same test holds for a move of an object of each other class
//     (the own bytes).  A call that takes an object by an rvalue reference and moves
//     it whole reads as a consume, so a borrow of the whole object stays (fail open).
//     The walk has no arm for a goto.  A label takes the state of the text before
//     it, and a backward goto gets no second pass, so a use after a jump back can
//     read an end that the walk does not see (fail open).  The base and the
//     product hold no goto.
//     A loan that a call through a writing reference shares with its result also
//     stays on the object (share_with_result), because the walk does not see whether
//     the body moved the member out or made a new owner.  So a later change of the
//     emptied object ends the borrow too (fail closed).  A keyed holder has no door
//     that changes it after take(), because take() ends the key.

#include "plugin.h"

namespace crucible_plugin {

namespace {

// True when TYPE is a class that a base file declares with the mark
// names_one_object of foundation/Transfer.h: a borrow class whose doors name one
// object, as a Ref does, and no run of objects, as a View does.  The rule trusts
// the mark only in a base file.
bool names_one_object(tree type) {
    static tree const transfer = get_identifier("transfer");
    static tree const mark = get_identifier("names_one_object");
    type = type != NULL_TREE && TYPE_P(type) ? TYPE_MAIN_VARIANT(type) : NULL_TREE;
    if (type == NULL_TREE || !CLASS_TYPE_P(type) || !carries_base_annotation(TYPE_ATTRIBUTES(type), mark, transfer)) {
        return false;
    }
    tree const name = TYPE_NAME(type);
    return name != NULL_TREE && place_of(DECL_SOURCE_LOCATION(name), Scope::quarantine).file_class == FileClass::base;
}

// True when TYPE is a class that states calls_erased{} of foundation/core/TypeParts.h, such
// as a CallRef: it calls a callable whose type it hides.  The mark only adds findings, so
// it counts in each class.
bool is_erased_call_class(tree type) {
    static tree const core = get_identifier("core");
    static tree const mark = get_identifier("calls_erased");
    type = type != NULL_TREE && TYPE_P(type) ? TYPE_MAIN_VARIANT(type) : NULL_TREE;
    return type != NULL_TREE && CLASS_TYPE_P(type) && carries_base_annotation(TYPE_ATTRIBUTES(type), mark, core);
}

// ── The places ──────────────────────────────────────────────────────────

constexpr int kNoPlace = -1;

// The step of a path of fields that goes behind a member that names one object,
// as a pointer member does (the members).  No DECL_UID has this value.
constexpr unsigned kPointeeStep = ~0U;

// The step of a path that goes to the object behind an owner, such as the object of a Box.
// The owner ends that object, so a parameter by value holds an object of the body there.
constexpr unsigned kOwnerStep = kPointeeStep - 1U;

// The step that a path does not take, such as an element of an array.
constexpr unsigned kNoStep = kOwnerStep - 1U;

// The step of a path that goes to the part of the index 0.  The part of the index I has
// the step that is I less, and an index of kPartSteps or more has none.  No DECL_UID has
// one of these values.
constexpr unsigned kFirstPartStep = kNoStep - 1U;
constexpr long kPartSteps = 1L << 16;

// The index of the one object of an owner, as operator* of a Box names it (the parts).  No
// door of a part has this index, so a part in the bytes of an object beside an owner of the
// same type is no object of that owner.
constexpr long kOwnedIndex = (1L << 32) - 2;

// True when STEP goes behind a pointer, so a move of the object that has the pointer does
// not move the object at the step.
bool is_step_behind(unsigned step) { return step == kPointeeStep || step == kOwnerStep; }

enum class StepKind : std::uint8_t {
    root,
    field,
    dereference,
    element,
};

// The index of the part that the member FIELD of a std::pair is, or -1 (the parts).
long pair_part_of(tree field);
bool is_std_class_of(tree type, const char* name);

// The places of one body (the places).  A place is an index, and each node knows
// the place that it extends.
class Places {
public:
    int root(tree decl) { return intern(kNoPlace, StepKind::root, decl); }

    int field(int place, tree field) {
        long const index = pair_part_of(field);
        if (index >= 0) {
            return part(place, index, TREE_TYPE(field));
        }
        return DECL_FIELD_IS_BASE(field) ? place : intern_step(place, StepKind::field, field);
    }

    int dereference(int place) { return intern_step(place, StepKind::dereference, NULL_TREE); }
    int element(int place) { return intern_step(place, StepKind::element, NULL_TREE); }

    // The part at the constant index INDEX of the object at PLACE, whose type is
    // TYPE (the parts).  A door with a constant index gives it.
    int part(int place, long index, tree type) {
        int const made = place == kNoPlace ? kNoPlace : intern(place, StepKind::element, NULL_TREE, index);
        if (made != kNoPlace && type != NULL_TREE) {
            part_types_[made] = type;
        }
        return made;
    }

    // The part at PLACE of the hidden object of a structured binding has the name of DECL.
    void name_part(int place, tree decl) { part_names_[place] = decl; }

    // True when PLACE is a part that a door gives, such as at() of a Record or operator* of
    // a Box, and no element of an array (the parts).
    bool is_door_part(int place) const {
        if (nodes_[place].kind != StepKind::element || nodes_[place].index < 0) {
            return false;
        }
        // An element of a run of owners has the place of the run, so its parent can be an array.
        if (nodes_[place].index == kOwnedIndex) {
            return true;
        }
        tree held = type(nodes_[place].parent);
        held = held != NULL_TREE && TREE_CODE(held) == REFERENCE_TYPE ? TREE_TYPE(held) : held;
        return held != NULL_TREE && CLASS_TYPE_P(held);
    }

    // The route from the owner that holds PLACE behind a pointer of its own, as a Box holds
    // its object, or null.  A part in the bytes of its object, as a value of a Record, has
    // none, also beside an owner of an object of its type.
    const BorrowRoute* owner_route(int place) const {
        if (nodes_[place].index != kOwnedIndex || type(place) == NULL_TREE) {
            return nullptr;
        }
        tree const held = type(nodes_[place].parent);
        const BorrowRoute& route = borrow_route(build_pointer_type(type(place)), held);
        return route.route.empty() ? nullptr : &route;
    }

    // The step that a path takes to PLACE: the DECL_UID of a field, the step of a part that
    // a door gives, kOwnerStep for the object behind an owner, or kNoStep.
    unsigned path_step(int place) const {
        const Node& node = nodes_[place];
        if (node.kind == StepKind::field) {
            return DECL_UID(node.decl);
        }
        // An owner with its object in its own bytes gives the first part.
        long const index = node.index == kOwnedIndex ? 0 : node.index;
        if (!is_door_part(place) || index >= kPartSteps) {
            return kNoStep;
        }
        return owner_route(place) != nullptr ? kOwnerStep : kFirstPartStep - static_cast<unsigned>(index);
    }

    // The root of PLACE, as a declaration.
    tree root_decl(int place) const {
        while (nodes_[place].parent != kNoPlace) {
            place = nodes_[place].parent;
        }
        return nodes_[place].decl;
    }

    // The place of DEPTH steps on the way to PLACE, which has at least as many.
    int ancestor(int place, int depth) const {
        while (nodes_[place].depth > depth) {
            place = nodes_[place].parent;
        }
        return place;
    }

    int depth(int place) const { return nodes_[place].depth; }
    StepKind kind(int place) const { return nodes_[place].kind; }
    tree decl(int place) const { return nodes_[place].decl; }
    int parent(int place) const { return nodes_[place].parent; }

    // True when the path of LONGER starts with the path of SHORTER.
    bool holds(int shorter, int longer) const {
        return shorter != kNoPlace && longer != kNoPlace && nodes_[shorter].depth <= nodes_[longer].depth
            && matches(ancestor(longer, nodes_[shorter].depth), shorter);
    }

    // True when the places ONE and OTHER of one depth can name one object (the
    // parts).  A part matches an element of no index and a field of the same
    // object, because the walk does not map an index to a field.  Two parts match
    // only when their indices are the same.  Complexity: linear in the depth.
    bool matches(int one, int other) const {
        if (one == other) {
            return true;
        }
        if (one == kNoPlace || other == kNoPlace) {
            return false;
        }
        const Node& first = nodes_[one];
        const Node& second = nodes_[other];
        bool const is_first_part = first.kind == StepKind::element && first.index >= 0;
        bool const is_second_part = second.kind == StepKind::element && second.index >= 0;
        if (!is_first_part && !is_second_part) {
            return false;
        }
        bool const are_other_parts = is_first_part && is_second_part && first.index != second.index;
        bool const are_steps_of_one_kind =
            first.kind == second.kind || first.kind == StepKind::field || second.kind == StepKind::field;
        return !are_other_parts && are_steps_of_one_kind && matches(first.parent, second.parent);
    }

    bool overlaps(int one, int other) const { return holds(one, other) || holds(other, one); }

    // True when a step of PLACE is a dereference.
    bool has_dereference(int place) const {
        for (; place != kNoPlace; place = nodes_[place].parent) {
            if (nodes_[place].kind == StepKind::dereference) {
                return true;
            }
        }
        return false;
    }

    // The place TO with the steps of PLACE below the depth of FROM.  The caller
    // knows holds(FROM, PLACE), so the step of PLACE at that depth names the object
    // of FROM: FROM itself, or a part that matches it.  Complexity: linear in the
    // depth of PLACE.
    int rebase(int place, int from, int to) {
        if (place == from || nodes_[place].depth == nodes_[from].depth) {
            return to;
        }
        Node const node = nodes_[place];
        int const made = intern(rebase(node.parent, from, to), node.kind, node.decl, node.index);
        auto const part = part_types_.find(place);
        if (part != part_types_.end()) {
            part_types_[made] = part->second;
        }
        return made;
    }

    // The type of the object at PLACE, or null.
    tree type(int place) const {
        if (place == kNoPlace) {
            return NULL_TREE;
        }
        const Node& node = nodes_[place];
        if (node.decl != NULL_TREE) {
            return TREE_TYPE(node.decl);
        }
        if (node.kind == StepKind::element && node.index >= 0) {
            auto const found = part_types_.find(place);
            return found != part_types_.end() ? found->second : NULL_TREE;
        }
        tree held = type(node.parent);
        if (held == NULL_TREE) {
            return NULL_TREE;
        }
        if (is_indirect_type(held)) {
            return TREE_TYPE(held);
        }
        // The object behind a borrow class that names one object has the type of
        // its target.
        if (node.kind == StepKind::dereference && names_one_object(held)) {
            return borrow_target(held);
        }
        return node.kind == StepKind::element && TREE_CODE(held) == ARRAY_TYPE ? TREE_TYPE(held) : NULL_TREE;
    }

    // The spelling of PLACE.  A capture has the name of the captured object.
    std::string text(int place) const {
        if (place == kNoPlace) {
            return "an object";
        }
        const Node& node = nodes_[place];
        switch (node.kind) {
            case StepKind::root:
                if (DECL_NAME(node.decl) != NULL_TREE && !DECL_ARTIFICIAL(node.decl)) {
                    return identifier_text(DECL_NAME(node.decl));
                }
                if (is_this_parameter(node.decl)) {
                    return "this";
                }
                return DECL_DECOMPOSITION_P(node.decl) ? "the object of a binding" : "a temporary";
            case StepKind::field: {
                std::string const name =
                    DECL_NAME(node.decl) != NULL_TREE ? identifier_text(DECL_NAME(node.decl)) : std::string("a member");
                if (is_closure_member(place)) {
                    return name.compare(0, 2, "__") == 0 ? name.substr(2) : name;
                }
                std::string const base = text(node.parent);
                return base.compare(0, 1, "*") == 0 && base.size() > 1 ? base.substr(1) + "->" + name
                                                                       : base + "." + name;
            }
            case StepKind::dereference: {
                std::string const base = text(node.parent);
                tree pointer = type(node.parent);
                return pointer != NULL_TREE && TREE_CODE(pointer) == REFERENCE_TYPE ? base : "*" + base;
            }
            case StepKind::element: {
                // A part has the spelling of its object, as the door names it, and
                // an element of an array at a constant index has its index.
                if (node.index < 0) {
                    return text(node.parent) + "[]";
                }
                auto const named = part_names_.find(place);
                if (named != part_names_.end()) {
                    return identifier_text(DECL_NAME(named->second));
                }
                // A part of a std::pair has the name of its member.
                tree const whole = type(node.parent);
                if (whole != NULL_TREE && TREE_CODE(whole) == ARRAY_TYPE && node.index != kOwnedIndex) {
                    return text(node.parent) + "[" + std::to_string(node.index) + "]";
                }
                bool const is_pair = node.index <= 1 && is_std_class_of(whole, "pair");
                return text(node.parent) + (!is_pair ? "" : node.index == 0 ? ".first" : ".second");
            }
        }
        return "an object";
    }

private:
    struct Node {
        int parent = kNoPlace;
        StepKind kind = StepKind::root;
        tree decl = NULL_TREE;
        int depth = 0;
        long index = -1;  // the constant index of a part, or -1
    };

    int intern_step(int place, StepKind kind, tree decl) {
        return place == kNoPlace ? kNoPlace : intern(place, kind, decl);
    }

    // The key holds the DECL_UID of the step, or one more than the index of a part.
    int intern(int parent, StepKind kind, tree decl, long index = -1) {
        std::uint64_t const slot =
            decl != NULL_TREE ? std::uint64_t{DECL_UID(decl)} : static_cast<std::uint64_t>(index + 1);
        std::uint64_t const key =
            (static_cast<std::uint64_t>(parent + 1) << 34) | (slot << 2) | static_cast<std::uint64_t>(kind);
        auto [found, is_new] = index_.emplace(key, static_cast<int>(nodes_.size()));
        if (is_new) {
            nodes_.push_back(Node{parent, kind, decl, parent == kNoPlace ? 0 : nodes_[parent].depth + 1, index});
        }
        return found->second;
    }

    static bool is_this_parameter(tree decl) {
        return TREE_CODE(decl) == PARM_DECL && DECL_NAME(decl) == this_identifier;
    }

    // True for a capture: a member of the object of a call operator.
    bool is_closure_member(int place) const {
        tree context = DECL_CONTEXT(nodes_[place].decl);
        return context != NULL_TREE && TYPE_P(context) && LAMBDA_TYPE_P(context);
    }

    std::vector<Node> nodes_;
    std::unordered_map<std::uint64_t, int> index_;
    std::unordered_map<int, tree> part_types_;  // the type of each part, by its place
    std::unordered_map<int, tree> part_names_;  // the name of a structured binding for a part, by its place
};

// ── The records of the effects and of the uses ──────────────────────────

// The key of a parameter of a function, and of a capture of a closure: the
// DECL_UID of the function and the index of the parameter, or the TYPE_UID of the
// closure and the DECL_UID of the field.
std::uint64_t parameter_key(tree function, int index) {
    return (static_cast<std::uint64_t>(DECL_UID(function)) << 32) | static_cast<std::uint32_t>(index);
}

std::uint64_t capture_key(unsigned closure, unsigned field) {
    return (std::uint64_t{1} << 63) | (static_cast<std::uint64_t>(closure) << 32) | field;
}

// The classes with an end that a body ends, the classes with an end that it moves
// out of the object, the types that it lends to a closure under a unique borrow,
// and the calls that take an object.
struct Ends {
    TypeSet ended;
    TypeSet moved;
    TypeSet lent;
    TypeSet displaced;  // the element types of the containers whose elements the body ends or moves
    bool is_lent = false;
    bool is_captured = false;  // a closure of the body captures the parameter (the ends beside a borrow)
    bool has_built_exit = false;  // an exit of the body follows a store of the whole object (the moves)
    bool has_unbuilt_exit = false;  // an exit of the body follows no such store (the moves)
    std::set<Taking> takings;
    std::set<int> moving;  // the heads of the histories of the whole object at the exits (the moves)
    // The heads of the histories of each part of the whole object at the exits, by
    // the path of the fields from the whole object to the part (the parts of the
    // moves).
    std::map<std::vector<unsigned>, std::set<int>> moving_parts;
    std::set<std::vector<unsigned>> open_parts;  // the paths of moving_parts that a caller can use
    // The paths of the objects behind a member that an exit of the body follows a
    // store of, and that an exit follows no store of (the members).
    std::set<std::vector<unsigned>> built_parts;
    std::set<std::vector<unsigned>> unbuilt_parts;
    // The paths of the owners in the object that end in the body, or with the object as a parameter by value after a
    // path took a different part out of it (the left parts).
    std::set<std::vector<unsigned>> left_parts;

    void add(const Ends& other) {
        left_parts.insert(other.left_parts.begin(), other.left_parts.end());
        open_parts.insert(other.open_parts.begin(), other.open_parts.end());
        built_parts.insert(other.built_parts.begin(), other.built_parts.end());
        unbuilt_parts.insert(other.unbuilt_parts.begin(), other.unbuilt_parts.end());
        add_types(ended, other.ended);
        add_types(moved, other.moved);
        add_types(lent, other.lent);
        add_types(displaced, other.displaced);
        is_lent = is_lent || other.is_lent;
        is_captured = is_captured || other.is_captured;
        has_built_exit = has_built_exit || other.has_built_exit;
        has_unbuilt_exit = has_unbuilt_exit || other.has_unbuilt_exit;
        takings.insert(other.takings.begin(), other.takings.end());
        moving.insert(other.moving.begin(), other.moving.end());
        for (const auto& [path, heads] : other.moving_parts) {
            moving_parts[path].insert(heads.begin(), heads.end());
        }
    }

    template <typename Item>
    static bool is_same_set(const std::set<Item>& one, const std::set<Item>& other) {
        return !std::lexicographical_compare(one.begin(), one.end(), other.begin(), other.end())
            && !std::lexicographical_compare(other.begin(), other.end(), one.begin(), one.end());
    }

    bool operator==(const Ends& other) const {
        return ended == other.ended && moved == other.moved && lent == other.lent && displaced == other.displaced
            && is_lent == other.is_lent && is_captured == other.is_captured && has_built_exit == other.has_built_exit
            && has_unbuilt_exit == other.has_unbuilt_exit && is_same_set(takings, other.takings)
            && moving == other.moving && moving_parts == other.moving_parts && open_parts == other.open_parts
            && built_parts == other.built_parts && unbuilt_parts == other.unbuilt_parts
            && left_parts == other.left_parts;
    }
};

// The callee of a store that the body of a closure makes (the stores of a closure).
constexpr unsigned kNoCallee = 0;

// A call that can store a borrow of its argument SOURCE in the object of the
// parameter HOLDER (the stores): the key of that parameter, the callee, and the
// index of the argument.  SOURCE is -1 for no such call.  IS_MARKED tells that
// CRUCIBLE_LIFETIMEBOUND marks the parameter of SOURCE.  STATES_STORE tells that the
// result of such a callee holds no borrow, so its mark can only tell a store.  For the
// store of a closure HOLDER is the key of the capture that keeps the borrow, and SOURCE
// tells where the borrow comes from (source_of_capture).
struct StoreCall {
    std::uint64_t holder = 0;
    unsigned callee = kNoCallee;
    int source = -1;
    bool is_marked = false;
    bool states_store = false;

    auto tied() const { return std::make_tuple(holder, callee, source, is_marked, states_store); }
    bool operator<(const StoreCall& other) const { return tied() < other.tied(); }
    bool operator==(const StoreCall& other) const { return tied() == other.tied(); }
};

// A home that a callee can give an owner of its caller (the homes of an owner): the object
// of a parameter, by the index of the parameter, or one of these two.
constexpr int kResultHome = -1;  // the result of the call
constexpr int kOwnHome = -2;  // the object that had the owner before the call

// The question if the callee gives the owner of the parameter KEY the home HOME.  CALLEE is
// the function of KEY, or 0 for an unknown function.  With IS_PATH, the homes of this call are
// paths through the callee, so an end in one of them is enough.  With IS_TURN, the question is
// if the callee only turns owners and this one goes to HOME (the turn of a body).
struct HomeCall {
    std::uint64_t key = 0;
    unsigned callee = 0;
    int home = kResultHome;
    bool is_path = false;
    bool is_turn = false;

    auto tied() const { return std::tie(key, callee, home, is_path, is_turn); }
    bool operator<(const HomeCall& other) const { return tied() < other.tied(); }
    bool operator==(const HomeCall& other) const { return tied() == other.tied(); }
};

// The homes that a body gives the owner of one of its parameters (the homes of an owner).
// DIRECT has each home that a path of the body gives itself.  A step gives its home when the
// callee answers its question with yes.  IS_TAKEN tells that an exit follows a move of the
// whole object out of the parameter on each path, or of the one owner in it that the result
// can hold.  STAYS has, for each other exit, the calls that got the whole object on each path:
// the object stays when it stays in each call.
struct Homes {
    std::set<int> direct;
    std::set<std::pair<int, HomeCall>> steps;
    bool is_taken = false;
    std::set<std::set<HomeCall>> stays;

    void add(const Homes& other) {
        direct.insert(other.direct.begin(), other.direct.end());
        steps.insert(other.steps.begin(), other.steps.end());
        is_taken = is_taken || other.is_taken;
        stays.insert(other.stays.begin(), other.stays.end());
    }

    bool operator==(const Homes& other) const {
        return direct == other.direct && steps == other.steps && is_taken == other.is_taken && stays == other.stays;
    }
};

// How sure the borrow of a step is.  Each value is a weaker fact than the one before it.
enum class Guess : std::uint8_t {
    none,
    types,  // only the types tell that a call of the chain carries the borrow (the borrows of a local)
    direct,  // only a class that stays incomplete in the unit can hold the borrow (the guessed stores)
    closure,  // the same, and a closure stores it
};

// How the argument of a call names the parameter that a step passes on (the borrows of
// a local).
enum class Lending : std::uint8_t {
    held,  // the argument holds a borrow that the object of the parameter holds
    object,  // the argument is the object, so the callee tells which borrow it stores
    borrow,  // the argument holds a borrow of the object, or the object holds no borrow
};

// A call of a body that can store a borrow of its parameter SOURCE in the object of
// a different parameter (the stores).  With no call, the body stores the borrow itself.
// NAMED is the place of the parameter in the walk of the body, which tells two captures
// of one closure apart.  A step of an effect has no such place.
struct StoreStep {
    StoreCall call;
    int source = -1;
    int named = kNoPlace;
    Guess guess = Guess::none;
    Lending lending = Lending::held;

    auto tied() const { return std::tie(call, source, named, guess, lending); }
    bool operator<(const StoreStep& other) const { return tied() < other.tied(); }
    bool operator==(const StoreStep& other) const { return tied() == other.tied(); }
};

// The sources of a store that the body of a closure makes in an object that it
// captures (the stores of a closure): a capture by value, an argument of the call of
// the closure, or the object behind the capture FIELD, by its DECL_UID.
constexpr int kFromValueCapture = 0;
constexpr int kFromArgument = 1;
int source_of_capture(unsigned field) { return static_cast<int>(field) + kFromArgument + 1; }

// The stores of a body into the object of one parameter or of one capture (the
// stores): the parameters whose borrows the body stores there, or the sources of a
// closure, and the calls that can store them there.  OBJECTS has the sources whose own
// object the body borrows there.  Each other source gives only a borrow that its object
// holds (the borrows of a local).
struct Stores {
    std::set<int> sources;
    std::set<int> objects;
    std::set<StoreStep> steps;

    void add(const Stores& other) {
        sources.insert(other.sources.begin(), other.sources.end());
        objects.insert(other.objects.begin(), other.objects.end());
        steps.insert(other.steps.begin(), other.steps.end());
    }

    // Adds the source SOURCE, whose own object the store borrows when IS_OBJECT.
    void add_source(int source, bool is_object) {
        sources.insert(source);
        if (is_object) {
            objects.insert(source);
        }
    }

    bool operator==(const Stores& other) const {
        return sources == other.sources && objects == other.objects && steps == other.steps;
    }
};

// A read of an object that a capture by a reference names, in the body of the closure (the
// reads of a capture): the head of the history of the object at the read, and the path from
// the object to the part that the body reads.  A read as the argument of a call that builds
// the object again, by the parameter of TARGET, reads nothing.  A call of a second closure
// that captures the part reads what READER reads.  For a read of an object behind a member of
// the object of a destructor, PREFIX is the path to that member and the step behind it.
struct CapturedRead {
    int head = -1;
    std::vector<unsigned> prefix{};
    std::vector<unsigned> part{};
    bool has_target = false;
    Taking target;
    bool is_closure_call = false;
    Taking reader;

    auto tied() const {
        return std::make_tuple(head, prefix, part, has_target, target.key, is_closure_call, reader.key);
    }
    bool operator<(const CapturedRead& other) const { return tied() < other.tied(); }
    bool operator==(const CapturedRead& other) const { return tied() == other.tied(); }
};

// The effect of a body on a parameter or on a capture (the effects).  INNER has the
// ends of an owner inside the object that the body does not give to its result.
struct Effect {
    Ends all;
    Ends inner;
    Stores stores;
    std::set<CapturedRead> reads;
    Homes homes;

    bool operator==(const Effect& other) const {
        return all == other.all && inner == other.inner && stores == other.stores && reads == other.reads
            && homes == other.homes;
    }
};

enum class EndKind : std::uint8_t {
    scope,
    assignment,
    move,
    call,
    number,  // a door that takes an owner of a resource by its number ends the number
    displace,  // a door of a container ends an element or moves one (the displaced elements)
};

// One end of a loan that a use reads, with no tree.
struct JudgedEnd {
    EndKind kind = EndKind::scope;
    location_t location = UNKNOWN_LOCATION;
    std::string text;
    Taking taking;
    TypeSet types;  // the owners of the route and the targets that the call must end
    bool is_body_only = false;  // only a body that the call reaches ends the borrow (a borrow by reference)
    TypeSet elements;  // the types of a borrow of elements, which a body that displaces them ends
    std::vector<unsigned> part{};  // the path from the object that the call takes to the borrowed one
    TypeSet living{};  // the classes of the objects that live after the end (the uses of a destructor)
};

// The DECL_UID of each field from an object to a part of it.
using FieldPath = std::vector<unsigned>;

// One object that a body reaches through two parameters: the object of the parameter
// WRITER with the fields of WRITER_PATH, and the object of the parameter READER with
// the fields of READER_PATH (one owner for two parameters).
struct AliasPair {
    unsigned function = 0;
    int writer = -1;
    int reader = -1;
    FieldPath writer_path;
    FieldPath reader_path;

    auto key() const { return std::tie(function, writer, reader, writer_path, reader_path); }
    bool operator<(const AliasPair& other) const { return key() < other.key(); }
    bool operator==(const AliasPair& other) const { return key() == other.key(); }
};

// Two parameters of one function, or two captures by value of one closure, by the keys of their effects:
// LENDER can hold a borrow of the owner in OWNER (the order in a body).  LENDER is 0 for no pair.
struct OrderPair {
    std::uint64_t lender = 0;
    std::uint64_t owner = 0;

    auto tied() const { return std::tie(lender, owner); }
    bool operator<(const OrderPair& other) const { return tied() < other.tied(); }
};

// One home of the owner of a loan at a use, with the questions that must all have the answer
// yes, and the ends of the loan there (the homes of an owner).
struct HomeOfLoan {
    std::set<HomeCall> calls;
    std::vector<JudgedEnd> ends;
    bool is_of_many = false;  // the object there can hold more than one such owner
};

// A use of a name whose loan has an end (the use).
struct StaleUse {
    location_t location = UNKNOWN_LOCATION;
    std::string borrow;
    std::vector<JudgedEnd> ends;
    bool is_through = false;  // a closure holds the loan through a capture, so a move of an owner changes it
    TypeSet named;  // the types that the loan through a capture names, or none for the whole object
    Taking closure;  // the parameter that gets the closure of a loan through a capture
    bool is_plain = false;  // a plain borrow beside a writer, which a move changes only through a capture
    Taking borrow_taking;  // the parameter that gets the plain borrow
    bool is_holder = false;  // a closure ends an owner that holds the object that the callee lends
    AliasPair alias;  // the use is stale only when these two parameters name one object
    bool is_receiver = false;  // the lent object is the object of a member function
    Taking lender;  // the parameter that gets the lent object
    StoreCall store;  // the first call that stores the borrow in a local, when the loan has one (the stores)
    std::set<StoreCall> carriers;  // each later call that carried the borrow on into the holder
    bool is_bound = false;  // only a bound function brings the borrow (the bound calls)
    location_t stored_at = UNKNOWN_LOCATION;  // the place of the first call, for the text
    // The homes of the owner, the one of ENDS first, or none when the walk knows the one home.
    std::vector<HomeOfLoan> homes;
    // With PAIR, the use is a fact of its body and no finding: the body reads the borrow of the pair after
    // an end of the owner.  With NEEDS, the use is a call that gives a borrow and its owner to such a pair,
    // and it counts only when the body of the callee has that fact (the order in a body).  With NEEDS_FACT,
    // the callee got the owner by a value, and only an end of it in the body counts.
    OrderPair pair;
    OrderPair needs;
    bool needs_fact = false;
    // The use is the run of this destructor, by its DECL_UID, and it counts only when the body reads a borrow
    // that can name the types of the loan (the reads of a destructor).
    unsigned destructor = 0;
    TypeSet read_types;
    // The local that holds the borrow, by its DECL_UID or 0, and the place of the owner.  A use by the name tells of
    // the end, so the destructor of the same local gives no second finding.
    std::pair<int, int> held{0, kNoPlace};
};

// A call whose two arguments name one object (the two names).
struct TwoNames {
    location_t location = UNKNOWN_LOCATION;
    std::string entity;
};

// A call that gives one object to two parameters of its callee, or the objects of two
// parameters of the body, which can be one object (one owner for two parameters).
// FIRST_PATH and SECOND_PATH are the fields from the one object, or from the object of
// each parameter of the body, to the objects of the two arguments.
struct AliasCall {
    location_t location = UNKNOWN_LOCATION;
    unsigned callee = 0;
    int first = -1;
    int second = -1;
    FieldPath first_path;
    FieldPath second_path;
    unsigned caller = 0;  // the body and its two parameters, or none for one object
    int caller_first = -1;
    int caller_second = -1;
    bool has_object = false;  // the callee is a member function, so the argument 0 is its object
    std::string entity;
};

// A store of a borrow of one member of an object in a different member of it (the
// borrow of a sibling).
struct SiblingBorrow {
    location_t location = UNKNOWN_LOCATION;
    std::string entity;
    StoreCall store;  // the call that stores the borrow, or none for a store of the body
    // The DECL_UID of the member that a written copy or move takes from the same
    // member of its source, or 0.  The store is a finding only when the unit stores a
    // borrow of the own bytes of an object in that member (own_borrow_members).
    unsigned copied_member = 0;
    std::string reason;  // why the store is wrong, and what to write in its place
    std::string cure;
};

// A store of a borrow of a local in an object of the caller (the borrows of a local).  STORE
// is the call that can make it, or none for a store of the body itself behind a borrow.
// EARLIER is the call that gave the argument the borrow, when an earlier store did.
// NEEDS_OBJECT tells that the argument is the local itself, or a part of it, and that it can
// hold a borrow, so only a store of a borrow of the local is a finding.
struct FrameStore {
    location_t location = UNKNOWN_LOCATION;
    std::string entity;
    StoreCall store;
    StoreCall earlier;
    bool needs_object = false;
};

// The way in which a borrowed member ends or stays behind (sibling_end), with the texts
// for a person who reads the error.  An empty text is no finding.
struct SiblingEnd {
    std::string text;
    std::string reason;
    std::string cure;
};

// One event that can leave an object moved from (the moves): a move constructor
// or a move assignment from the object, or a call that takes the object by a
// reference, whose body judges the move.  A call that takes the object by an
// rvalue reference counts only for the effect of the body, because a try_ door
// keeps the object when it fails.  A move into a named object leaves a use by
// the name that the move reads, NAME, to the rule use-after-move.
struct MoveEvent {
    location_t location = UNKNOWN_LOCATION;
    std::string text;
    bool is_call = false;
    bool is_effect_only = false;
    // A call of a door that empties a binding of the object (the unbinds), and a
    // call that consumes the object, by an rvalue reference or as the object of
    // an rvalue member, of a callee that is no try_ door.
    bool is_unbind = false;
    bool is_consuming_call = false;
    // A consuming call of a part, which leaves the whole object unbound when the
    // callee unbinds the part.  It counts only for a read of the unbinds.
    bool is_lifted = false;
    // The start of the body of a closure, for an object that a capture by a reference
    // names: the caller can have moved the object before the call (the reads of a
    // capture).  It counts only for a read that asks for it.
    bool is_entry = false;
    // For a call that takes a closure: the number of the call in its body, the index of the
    // argument, and the closure that the callee runs (the reads of a capture).
    int call = 0;
    int argument = -1;
    unsigned closure = 0;
    unsigned name = 0;  // the DECL_UID of the name that a move into a named object reads, or 0
    Taking taking;
    // The size of the part of TEXT that names the call and its object, for a call.
    std::size_t call_text_size = 0;
    // For a call that takes a holder of the object: the path from the whole object
    // of the taking to the object behind its member, which ends with kPointeeStep
    // (the members).  Empty for each other event.
    std::vector<unsigned> pointee{};
    // For a closure in an object whose scope ends: the DECL_UID of the destructor that must
    // run it, and the closure (RunNode), or 0 (the uses of a destructor).
    unsigned runner = 0;
    unsigned run_closure = 0;
};

// One node of the history of a moved place along a path (the moves): an event,
// a call that can store the whole object again, or the join of two paths.  Each
// node names the node before it, so a path keeps only the index of its newest
// node, its head.  The nodes of the unit live in one arena (history_nodes).
enum class HistoryKind : std::uint8_t {
    event,
    rebuild,  // a call that can store the whole object again: the taking of the event names it
    join,
    part_built,  // a store of a part of the object: the path of the node names the part
};

struct HistoryNode {
    HistoryKind kind = HistoryKind::event;
    int previous = -1;
    int other = -1;  // the head of the second path of a join
    MoveEvent event;
    std::vector<unsigned> path{};  // the path of the fields of the part that a part_built node stores
    bool has_move = false;  // the node or a node before it is an event that is no entry
    bool has_entry = false;  // the node or a node before it is an entry
};

// What a use asks of a history: the events that a use by a name or through a
// borrow reads (the moves).  A use by the name NAME leaves a move into a named
// object of that name to the rule use-after-move, and a borrow reads only the
// events of a call.  An effect reads each event.  A use of a part of the place
// of the history reads the path of the fields from that place to the part, and
// a call that moves only that part holds for it too (the parts of the moves).
struct HistoryRead {
    int head = -1;
    unsigned name = 0;
    bool is_calls_only = false;
    bool is_effect = false;
    bool is_unbinds_only = false;  // an effect read that counts only the unbinds
    std::vector<unsigned> part{};  // the DECL_UID of each field step, empty for the place itself
    bool is_entry_only = false;  // a read that counts only the entry of the body (the reads of a capture)
    // For a read by the closure CLOSURE in the argument ARGUMENT of the call CALL of CALLEE,
    // beside a different closure of that call: only an event of that closure counts.
    int call = 0;
    int argument = -1;
    unsigned closure = 0;
    unsigned callee = 0;

    auto tied() const {
        return std::make_tuple(head, name, is_calls_only, is_effect, is_unbinds_only, part, is_entry_only, call,
                               argument, closure, callee);
    }
    bool operator<(const HistoryRead& other) const { return tied() < other.tied(); }
};

// A use of an object after events that can leave it moved from (the moves).  A
// use as the argument of a call that builds the object again, by the parameter
// of TARGET, reads nothing.
struct MovedUse {
    location_t location = UNKNOWN_LOCATION;
    std::string name;
    std::vector<HistoryRead> reads;
    bool has_target = false;
    Taking target;
    // For a call of a closure: the capture whose reads are the use, and the path from the
    // captured object down to the moved place, when only a part of it is moved.
    bool is_closure_call = false;
    Taking reader;
    std::vector<unsigned> below{};
    // For a closure in an object whose scope ends: the DECL_UID of the destructor that must
    // run it, and the closure (RunNode), or 0 (the uses of a destructor).
    unsigned runner = 0;
    unsigned run_closure = 0;
};

// One call of a body that can run closures of the caller, or the join of two paths (the reads
// of a capture).  A closure has the TYPE_UID of its class, so an alias, a copy and a member
// are the same closure.  A class that hides its callable, as a CallRef, counts as one
// closure.  The body of a closure also has a node for each read and each move of an object
// that the closure itself captures.
struct RunNode {
    enum class Kind : std::uint8_t {
        call,
        join,
        own_read,
        own_move,
    };
    Kind kind = Kind::call;
    unsigned function = 0;  // the function that gets the closures, or 0 for a function pointer
    unsigned called = 0;  // the closure that the call itself runs, or 0
    bool is_shared = false;  // the call gets two closures or more, and its callee has their order
    TypeSet closures;
    int before = -1;  // the node before this one on the path
    int other = -1;  // the newest node of the second path of a join
};

// Which closures of its caller a body runs, and in which order (the reads of a capture).
// Each node stands after the nodes that it names.
struct ClosureRuns {
    std::vector<RunNode> nodes;
    TypeSet unordered;  // the closures that the body puts into an object that hides its callable
};

// The history nodes of the unit (the moves).
std::vector<HistoryNode> history_nodes;

// The head of a history at an exit of a function with the result bool, with the heads that
// count there when the exit gives false (the refused calls).
std::unordered_map<int, std::set<int>> refused_heads;

// The paths of fields to each member that names one object, of each complete
// class that a walk of the unit reads, by its TYPE_UID (the members).  The
// fields live as long as their class, which lives to the end of the unit.
std::unordered_map<unsigned, std::vector<std::vector<tree>>> member_chains_of_classes;

int add_history_node(HistoryNode&& node) {
    if (node.kind == HistoryKind::event) {
        (node.event.is_entry ? node.has_entry : node.has_move) = true;
    }
    for (int const before : {node.previous, node.other}) {
        if (before >= 0) {
            const HistoryNode& known = history_nodes[static_cast<std::size_t>(before)];
            node.has_move = node.has_move || known.has_move;
            node.has_entry = node.has_entry || known.has_entry;
        }
    }
    history_nodes.push_back(std::move(node));
    return static_cast<int>(history_nodes.size()) - 1;
}

// The most loans that the walk makes for one body, and the most that one name holds at one time
// (the bound).  Each body of the tree stays under both.  kMostChainedLoans bounds the loans of one body
// that a later call of a chain carried on, and these loans do not count for the two others.
constexpr std::size_t kMostLoans = 65536;
constexpr std::size_t kMostLoansOfName = 4096;
constexpr std::size_t kMostChainedLoans = 1024;

// The place of each function that the walk does not judge (the bound).
std::unordered_set<location_t> unjudged_functions;

// What one reading of a body gives.
struct Reading {
    bool is_unjudged = false;  // the body passed the bound, so the reading has no use (the bound)
    ClosureRuns runs;
    std::unordered_map<std::uint64_t, Effect> effects;
    std::vector<StaleUse> uses;
    std::vector<TwoNames> two_names;
    std::vector<AliasCall> alias_calls;
    std::vector<SiblingBorrow> sibling_borrows;
    std::vector<FrameStore> frame_stores;
    std::vector<MovedUse> moved_uses;
    std::vector<int> turn;  // the new home of each parameter, or none (the turn of a body)
};

// The effects of the unit, the functions with a body, the uses, and the owners of
// each type that a call takes, by its TYPE_UID.
std::unordered_map<std::uint64_t, Effect> unit_effects;
std::unordered_map<unsigned, ClosureRuns> unit_runs;  // by the DECL_UID of the function
std::unordered_set<unsigned> read_functions;
// What the end of an object reads: the types of each borrow that the body of its destructor reads out of the object,
// and the destructors of the elements that the body ends, by their DECL_UID.
struct EndReads {
    std::set<TypeSet> borrows;
    std::set<unsigned> elements;
};

// The reads of each destructor, by its DECL_UID (the reads of a destructor).  A destructor with no body in the unit
// has each borrow of its class in declared_reads.
std::unordered_map<unsigned, EndReads> destructor_reads;
std::unordered_map<unsigned, EndReads> declared_reads;
void note_declared_reads(tree destructor);

// True for a class whose end reads only what its elements read, the objects of its type arguments: an owner of the
// base that states its storage, and a class of the standard library, as the owners of route.cpp.
bool ends_only_elements(tree type) {
    bool const is_standard = TYPE_MAIN_DECL(type) != NULL_TREE && is_std_scope(TYPE_MAIN_DECL(type));
    return is_standard || is_storage_owner(type);
}

// The destructor of the class TYPE when the end of an object can read a borrow there, or null: one with a written
// body, and the one of a class that ends only its elements, which stands for each destructor inside of the class.  An
// iterator of a container names an element and ends none, so a destructor with no work reads nothing.
tree reading_destructor(tree type) {
    tree const destructor = CLASSTYPE_DESTRUCTOR(type);
    bool const can_read = destructor != NULL_TREE && TYPE_HAS_NONTRIVIAL_DESTRUCTOR(type)
                       && (user_provided_p(destructor) || ends_only_elements(type));
    return can_read && holds_borrow(type) ? destructor : NULL_TREE;
}

// True for a class outside the base that writes its destructor and its copy constructor, such as a handle of a library
// that counts its owners.  A copy is one more owner then, so an object behind a pointer of the class lives until the
// last one ends.  A class of the base states its borrows, so this guess is not for it.
bool copies_as_owner(tree type) {
    tree const destructor = CLASS_TYPE_P(type) ? CLASSTYPE_DESTRUCTOR(type) : NULL_TREE;
    if (destructor == NULL_TREE || !user_provided_p(destructor) || is_of_base_namespace(type)) {
        return false;
    }
    for (ovl_iterator one(CLASSTYPE_CONSTRUCTORS(type)); one; ++one) {
        if (TREE_CODE(*one) == FUNCTION_DECL && copy_fn_p(*one) > 0 && user_provided_p(*one)) {
            return true;
        }
    }
    return false;
}

// The functions that the code takes as a value (the hidden moves).
void note_function_value(tree function);
tree function_value(tree node);

// The closure that stands for a function which a door binds to an object, and its one capture (the bound
// calls).  No DECL_UID and no TYPE_UID of a unit has the bit.
constexpr unsigned kBoundCall = 1U << 30;
constexpr unsigned kBoundObject = 1;

// The DECL_UID of each function that a door of the unit binds to an object.
std::set<unsigned> bound_functions;
// The deleted functions that a taking names.  A call of one is an error of its own,
// so it runs no code.
std::unordered_set<unsigned> deleted_functions;
// The global operators delete that a taking names.  Such a function releases storage by
// its address, so it lends no object to a closure (the borrows through a capture).  Two
// owners that release a part of one object, as the two ends of one queue, both name it.
std::unordered_set<unsigned> releasing_functions;
std::vector<StaleUse> stale_uses;
std::vector<AliasCall> alias_calls;
std::vector<SiblingBorrow> sibling_borrows;
std::vector<FrameStore> frame_stores;
// The DECL_UID of each member in which the unit stores a borrow of the own bytes of
// its object (the borrow of a sibling).
std::unordered_set<unsigned> own_borrow_members;
std::vector<MovedUse> moved_uses;
std::unordered_map<unsigned, TypeSet> taken_owners;

// The new home of each owner that a body turns, by the key of its parameter: the index of the parameter
// whose object has it at the end (the turn of a body).
std::unordered_map<std::uint64_t, int> turned_homes;

// The owners of a right to write in the sets of taken_owners (the right to write).
TypeSet right_owners;

// The end of the borrow of each finding, by the place of its use.
std::unordered_map<location_t, location_t> end_locations;

// The place of each use whose borrow ends with a displaced element, so the note of the
// error names no dead storage (the displaced elements).
std::unordered_set<location_t> displaced_uses;

// The call that keeps the borrow of each finding in the object that the use reads, by
// the place of the use.
std::unordered_map<location_t, location_t> store_locations;

// The two lines of the callee for a call that gives one object with an owner to two
// parameters: the line that can end the object, and the line that reads the borrow after
// it.  HAS_OBJECT tells that the callee is a member function, so its argument 0 is the
// object (one owner for two parameters).
struct AliasLines {
    location_t end = UNKNOWN_LOCATION;
    location_t read = UNKNOWN_LOCATION;
    bool has_object = false;
};

// The place and the entity of a finding.  One place can have two findings, such as a call
// with two pairs of arguments, or a store in two instances of a template.
using FindingKey = std::pair<location_t, std::string>;

// The lines of each such finding.
std::map<FindingKey, AliasLines> alias_lines;

// Why the store of each finding of the kind sibling-borrow is wrong, and what to write in
// its place.
std::map<FindingKey, std::pair<std::string, std::string>> sibling_texts;

// The places of the uses that read an object after an unbind, so the notes of the
// error name the unbind and no move (the unbinds).
std::unordered_set<location_t> unbound_uses;

// Keeps the owners of the class HELD that a call can end.  Returns false when the
// walk could not read a part of a class, or when an owner that is not fixed has a
// special member that the front end did not declare yet: a lookup of a later body
// can declare it, so the end of the unit reads the owners again.
bool keep_taken_owners(tree held) {
    TypeSet owners;
    bool is_lazy = false;
    bool const is_open = is_open_question([&] {
        for (const OwnerClass& owner : owner_classes(held)) {
            if (!owner.is_fixed) {
                add_types(owners, TypeSet{owner.id});
                is_lazy = is_lazy || owner.is_lazy;
                add_types(right_owners, owner.is_right ? TypeSet{owner.id} : TypeSet{});
            }
        }
    });
    taken_owners.insert_or_assign(TYPE_UID(held), std::move(owners));
    return !is_open && !is_lazy;
}

// Reads the owners of the class HELD at the end of the unit.  A class that the unit
// never completes owns itself, and a special member that no lookup declared still
// reads as one that can assign the class (fail closed).
void close_taken_owners(tree held) {
    begin_route_reading(RouteReading::narrow);
    if (!keep_taken_owners(held)) {
        begin_route_reading(RouteReading::wide);
        keep_taken_owners(held);
        begin_route_reading(RouteReading::narrow);
    }
}

// ── The walk of one body ────────────────────────────────────────────────

// What gives a loan, for its text.
enum class LoanSource : std::uint8_t {
    address,
    call,
    capture,
};

struct Loan {
    int place = kNoPlace;  // kNoPlace when a callee keeps the owner
    int named = kNoPlace;  // the place at the start, for the text
    LoanSource source = LoanSource::address;
    bool is_unique = false;  // the borrow can write its object
    bool is_erased = false;  // the borrow can name each object
    bool is_moved = false;  // a move took the owner to the place
    bool is_class_borrow = false;  // a borrow class that a door gave, as a View or a Ref, and no reference
    bool is_self = false;  // a loan of an object that holds a borrow of itself (stores_own_part)
    bool is_guess = false;  // only the types tell that a call carried the borrow on (the borrows of a local)
    bool is_changed = false;  // a View or a Ref took the borrow from a different View or Ref (changes_borrow)
    bool is_lent = false;  // a call proves that its result names storage of its argument (the temporaries)
    bool is_of_copy = false;  // a copy of a parameter or of its member carries the borrow (loans_of_copy)
    bool is_of_many = false;  // the object at the place can hold more than one such owner (the homes of an owner)
    bool is_carried = false;  // a call with two homes carried the owner to the place (the homes of an owner)
    unsigned closure = 0;  // the closure and the field of a capture
    unsigned field = 0;
    TypeSet route;
    TypeSet direct;  // the owners of the route whose own pointers name a target
    TypeSet targets;
    TypeSet types;  // each type that the borrow names, or none for the whole object (route.cpp, the targets)
    StoreCall store;  // the first call that stores the borrow in a local (the stores)
    std::set<StoreCall> carriers;  // each later call that carried it on into the local that holds the loan
    location_t stored_at = UNKNOWN_LOCATION;  // the place of the first call, for the text
    // The loans of one SPLIT are the homes of one owner, and HOMES has the questions that must
    // all have the answer yes for this one (the homes of an owner).
    int split = -1;
    std::set<HomeCall> homes;
    // A loan that the walk of a body assumes between two parameters or two captures, and the capture
    // that gives a closure the loan, by the DECL_UID of its field (the order in a body).
    OrderPair pair;
    unsigned lender = 0;
    // The member of the holder that has the loan, by the DECL_UID of its field, or 0 when each member
    // can have it, and the TYPE_UID of the class of that field (the loans of a member).
    unsigned member = 0;
    unsigned member_class = 0;
    // The element of the list at the place that has the owner, from 1, or 0 when the walk does not know it
    // (the counted lists).
    int position = 0;

    auto key(location_t location) const {
        return std::make_tuple(place, named, static_cast<int>(source), is_unique, is_erased, is_moved, is_class_borrow,
                               is_guess, is_changed, is_lent, is_of_copy, closure, field, route, direct, targets, types,
                               store.tied(), carriers, split, homes, pair.lender, pair.owner, lender, member,
                               is_of_many, is_carried, position, static_cast<unsigned>(location));
    }
};

// True for a store of a bound function into its object.  The high half of the key of a capture is the closure, with a
// bit of its own (capture_key).
bool is_bound_store(const StoreCall& call) {
    unsigned const closure = static_cast<unsigned>(call.holder >> 32) & ~(1U << 31);
    return call.callee == kNoCallee && call.source >= 0 && (closure & kBoundCall) != 0;
}

// True for a loan that only a bound function brings: the capture of its object, and a loan that a bound function stores
// (the bound calls).
bool is_of_bound_call(const Loan& loan) {
    return (loan.closure & kBoundCall) != 0 || is_bound_store(loan.store)
        || std::any_of(loan.carriers.begin(), loan.carriers.end(), is_bound_store);
}

// How a transfer takes the object at its source (the transfer).
enum class MoveKind : std::uint8_t {
    none,  // a temporary that initializes its object is that object
    consume,  // a call takes the object by an rvalue reference, and the object stays usable
    whole,  // a move constructor, a move assignment or a trivial move leaves a moved-from object
};

// One event that can end a loan.
struct End {
    EndKind kind = EndKind::scope;
    location_t location = UNKNOWN_LOCATION;
    int place = kNoPlace;
    tree callee = NULL_TREE;
    bool is_closure = false;
    bool is_own_bytes = false;  // a move or an assignment ends a borrow of the own bytes of the object
    bool is_body_only = false;  // only a body that the call reaches ends the borrow (a borrow by reference)
    bool is_counted = false;  // the walk knows which element of a list the call takes out (the counted lists)
    int leaving = 0;  // the position of that element, or 0 when the call takes none out
    tree carrier = NULL_TREE;  // the type of the result that gets that element, or null
    AliasPair alias;  // the end holds only when these two parameters name one object
    Taking taking;
    TypeSet types;
    TypeSet elements;  // the types of a borrow of elements in the own bytes of the object
    std::vector<unsigned> part;  // the path from the object at PLACE to the borrowed one (the left parts)
};

// An owner of the caller that a local of this body holds (the effects).
struct HeldOwner {
    int place = kNoPlace;
    tree type = NULL_TREE;
};

// The facts at one point of the body.
struct FlowState {
    std::map<int, std::vector<int>> loans;  // the loans of each local, by its DECL_UID
    std::map<int, int> names;  // the place that each reference or pointer local names
    // The loans of each member of a local that a store gave it, by the place of the
    // member (the members).
    std::map<int, std::vector<int>> members;
    std::map<int, std::vector<int>> ended;  // the ends of each loan
    std::map<int, std::vector<HeldOwner>> held;  // the owners of the caller in each local
    // The owners of one parameter that live at a place of a different one (the guests).
    std::map<int, std::vector<HeldOwner>> guests;
    // The parameters whose owner each local has when a callee answers the question with yes, and
    // the calls that got the whole object of a parameter on each path (the homes of an owner).
    std::map<int, std::set<std::pair<int, HomeCall>>> sent;
    std::map<int, std::set<HomeCall>> passed;
    std::set<int> moved;  // the parameters by value that each path moved away
    std::set<int> taken_out;  // the places whose owner each path moved to a local
    std::set<int> given_on;  // the places whose owner each path gave to a different object of the caller
    std::map<int, int> moved_from;  // the head of the history of each place that a path can leave moved from
    std::set<int> built;  // the places that the path stores whole after their last event
    // The loans that each local held when a path emptied it, by its DECL_UID (the uses of a destructor).
    std::map<int, std::set<int>> emptied;
    std::set<int> replaced;  // the parameters that a path gave a different borrow (the loans of a parameter)
    std::set<int> replaced_parts;  // the places in a parameter that a path gave a different borrow
    std::map<int, int> counts;  // the count of the elements of each list that the path knows (the counted lists)
    int ran = -1;  // the newest node of the runs of closures on the path (the reads of a capture)
    bool is_reachable = true;
};

// The states of the jumps of one loop or one switch.
struct JumpTarget {
    bool is_loop = false;
    bool has_default = false;
    std::size_t scopes = 0;
    FlowState entry;
    std::vector<FlowState> breaks;
    std::vector<FlowState> continues;
};

struct Argument {
    tree node = NULL_TREE;
    tree parameter = NULL_TREE;  // the type of the parameter
    tree held = NULL_TREE;  // the type of the object that the call takes
    tree through = NULL_TREE;  // the local reference or pointer that names the object
    std::vector<int> places;
    std::vector<int> loans;
    std::vector<int> assumed;  // the loans that the walk of a body assumes (the order in a body)
    bool is_write = false;
    bool is_rvalue = false;
    bool is_closure = false;
    bool is_borrow = false;  // the call takes a borrow, and not its object
    bool is_named = false;  // the places are the object that the argument names, and no loan of a result gives them
};

void add_index(std::vector<int>& into, int index) {
    if (std::find(into.begin(), into.end(), index) == into.end()) {
        into.push_back(index);
    }
}

void add_indices(std::vector<int>& into, const std::vector<int>& from) {
    for (int index : from) {
        add_index(into, index);
    }
}

// True for std::exchange: it gives the old value of its first argument back, and the first
// argument gets the second one.  A function of std takes no mark, so the walk holds this name
// as text (the homes of an owner).
bool is_std_exchange(tree function) {
    static tree const name = get_identifier("exchange");
    return DECL_NAME(function) == name && !DECL_CLASS_SCOPE_P(function) && is_std_scope(function);
}

// The declaration of the most general template of FUNCTION, or FUNCTION when it
// is no instance of a template.
tree general_declaration(tree function) {
    if (DECL_LANG_SPECIFIC(function) == nullptr || DECL_TEMPLATE_INFO(function) == NULL_TREE
        || TREE_CODE(DECL_TI_TEMPLATE(function)) != TEMPLATE_DECL) {
        return function;
    }
    tree const pattern = most_general_template(DECL_TI_TEMPLATE(function));
    return pattern != NULL_TREE && TREE_CODE(pattern) == TEMPLATE_DECL ? DECL_TEMPLATE_RESULT(pattern) : function;
}

// True when TYPE, or the class template of which TYPE is an instance, states
// owns_by_number{}.  The type of a parameter of a template can be an instance
// that no code instantiated, so the marks of its pattern count.
bool names_number_owner(tree type) {
    type = element_class(type);
    if (type == NULL_TREE || !CLASS_TYPE_P(type)) {
        return false;
    }
    if (is_number_owner_class(type)) {
        return true;
    }
    tree const info = CLASSTYPE_TEMPLATE_INFO(type);
    if (info == NULL_TREE || TREE_CODE(TI_TEMPLATE(info)) != TEMPLATE_DECL) {
        return false;
    }
    tree const pattern = most_general_template(TI_TEMPLATE(info));
    return pattern != NULL_TREE && TREE_CODE(pattern) == TEMPLATE_DECL && is_number_owner_class(TREE_TYPE(pattern));
}

// True when the general declaration FUNCTION is a door of an owner of a resource
// by its number for the argument at INDEX (the numbers): a member function of
// the owner for its object, or a parameter whose own type is an rvalue reference
// to the owner.  A parameter of a generic type, such as T&& or a pack, forwards
// the value and is no such door.
bool is_number_door(tree function, std::size_t index) {
    if (function == NULL_TREE || TREE_CODE(function) != FUNCTION_DECL) {
        return false;
    }
    bool const has_object = DECL_IOBJ_MEMBER_FUNCTION_P(function);
    if (has_object && index == 0) {
        return DECL_CONTEXT(function) != NULL_TREE && names_number_owner(DECL_CONTEXT(function));
    }
    std::size_t position = has_object ? 1 : 0;
    for (tree parameter = FUNCTION_FIRST_USER_PARM(function); parameter != NULL_TREE;
         parameter = DECL_CHAIN(parameter), ++position) {
        if (DECL_PACK_P(parameter)) {
            return false;
        }
        if (position == index) {
            tree const type = TREE_TYPE(parameter);
            return type != NULL_TREE && TYPE_REF_P(type) && TYPE_REF_IS_RVALUE(type)
                && names_number_owner(TREE_TYPE(type));
        }
    }
    return false;
}

tree strip_value(tree node) {
    for (int depth = 0; node != NULL_TREE && depth < kTypeDepth; ++depth) {
        node = tree_strip_any_location_wrapper(node);
        switch (TREE_CODE(node)) {
            case NOP_EXPR:
            case CONVERT_EXPR:
            case VIEW_CONVERT_EXPR:
            case NON_LVALUE_EXPR:
            case PAREN_EXPR:
            case CLEANUP_POINT_EXPR:
            case SAVE_EXPR:
            case POINTER_PLUS_EXPR:
                node = TREE_OPERAND(node, 0);
                continue;
            default:
                return node;
        }
    }
    return node;
}

// True for the placement operator new(size_t, void*) of <new>, which gives its
// pointer argument back.  A build through its result builds the object at that
// place, as the slot of an Option builds a payload whose move runs code.
bool is_placement_new(tree function) {
    return function != NULL_TREE && TREE_CODE(function) == FUNCTION_DECL && DECL_LANG_SPECIFIC(function) != nullptr
        && DECL_OVERLOADED_OPERATOR_IS(function, NEW_EXPR) && TYPE_ARG_TYPES(TREE_TYPE(function)) != NULL_TREE
        && std_placement_new_fn_p(function);
}

// The position of the argument that FUNCTION gives back, or -1 for a function
// that gives no argument back: 0 for a function of std that gives its argument
// back, and 1 for the placement operator new.
int identity_position(tree function) {
    if (is_std_move_cast(function) || is_std_as_const(function)) {
        return 0;
    }
    return is_placement_new(function) ? 1 : -1;
}

// True for a function that gives one of its arguments back.
bool is_identity_call(tree function) { return identity_position(function) >= 0; }

// The operands of the comma NODE in their order, with each nested comma opened.
// An explicit stack takes the place of a recursion.  Complexity: linear in the
// nodes of the comma.
std::vector<tree> comma_operands(tree node) {
    std::vector<tree> operands;
    std::vector<tree> stack{node};
    while (!stack.empty()) {
        tree const top = stack.back();
        stack.pop_back();
        if (top != NULL_TREE && TREE_CODE(top) == COMPOUND_EXPR) {
            stack.push_back(TREE_OPERAND(top, 1));
            stack.push_back(TREE_OPERAND(top, 0));
            continue;
        }
        operands.push_back(top);
    }
    return operands;
}

// True when the operand at INDEX of the comma OPERANDS keeps the address that a
// later operand gives to a placement new: the front end evaluates the address
// into the slot of a temporary, TARGET_EXPR <D1, address>, and then calls
// operator new (size, D1).  Complexity: linear in the later operands.
bool is_placement_address(const std::vector<tree>& operands, std::size_t index) {
    tree const first = operands[index];
    if (first == NULL_TREE || TREE_CODE(first) != TARGET_EXPR || TARGET_EXPR_SLOT(first) == NULL_TREE) {
        return false;
    }
    for (std::size_t later = index + 1; later < operands.size(); ++later) {
        tree call = operands[later];
        if (call != NULL_TREE && TREE_CODE(call) == TARGET_EXPR) {
            call = TARGET_EXPR_INITIAL(call);
        }
        call = strip_value(call);
        if (call != NULL_TREE && TREE_CODE(call) == CALL_EXPR && call_expr_nargs(call) == 2
            && is_placement_new(cp_get_callee_fndecl_nofold(call))
            && strip_value(CALL_EXPR_ARG(call, 1)) == TARGET_EXPR_SLOT(first)) {
            return true;
        }
    }
    return false;
}

// ── The parts ──

// The class of the standard library whose get gives a reference to one part at
// the constant index of its first template argument (the parts).  A row is only
// for a product type, whose parts have storage of their own.  The alternatives of
// a sum type, such as a std::variant, share storage, so a door of a sum type is
// no row, and each door with no row gives a loan of its whole object.  A door of
// the base states its part by the mark gives_indexed_part (states_indexed_part).
constexpr const char* kPartClasses[] = {"tuple", "pair", "array"};

// True when the class TYPE of the namespace std, or of a namespace inside it,
// has the name NAME.
bool is_std_class_of(tree type, const char* name) {
    tree const decl = type != NULL_TREE && CLASS_TYPE_P(type) ? TYPE_NAME(TYPE_MAIN_VARIANT(type)) : NULL_TREE;
    return decl != NULL_TREE && DECL_NAME(decl) != NULL_TREE
        && std::strcmp(IDENTIFIER_POINTER(DECL_NAME(decl)), name) == 0 && is_std_scope(decl);
}

// A member of a class with a move is one object with the part that std::get gives.  Each
// other member stays a field, because a member that names an object is no part.
long pair_part_of(tree field) {
    static tree const first = get_identifier("first");
    static tree const second = get_identifier("second");
    tree const name = DECL_NAME(field);
    bool const is_part = (name == first || name == second) && name != NULL_TREE && CLASS_TYPE_P(TREE_TYPE(field))
                      && COMPLETE_TYPE_P(TREE_TYPE(field)) && TYPE_HAS_COMPLEX_MOVE_CTOR(TREE_TYPE(field))
                      && !names_one_object(TREE_TYPE(field)) && is_std_class_of(DECL_CONTEXT(field), "pair");
    return is_part ? (name == second ? 1 : 0) : -1;
}

// True when FUNCTION, a member function of the class RECEIVER that a base file
// declares, carries the mark gives_indexed_part of foundation/Transfer.h, and
// RECEIVER carries no mark sum of foundation/Linear.h (the parts).  The rule
// trusts the mark only in a base file.  The alternatives of a sum share storage,
// so a mark on a door of a sum states no part.
bool states_indexed_part(tree function, tree receiver) {
    static tree const transfer = get_identifier("transfer");
    static tree const mark = get_identifier("gives_indexed_part");
    static tree const linear = get_identifier("linear");
    static tree const sum = get_identifier("sum");
    tree const context = DECL_CONTEXT(function);
    if (receiver == NULL_TREE || DECL_LANG_SPECIFIC(function) == nullptr || !DECL_OBJECT_MEMBER_FUNCTION_P(function)
        || context == NULL_TREE || !TYPE_P(context) || TYPE_MAIN_VARIANT(context) != receiver
        || !function_carries_base_annotation(function, mark, transfer)
        || carries_base_annotation(TYPE_ATTRIBUTES(receiver), sum, linear)) {
        return false;
    }
    return place_of(DECL_SOURCE_LOCATION(function), Scope::quarantine).file_class == FileClass::base;
}

// The value of the first template argument of the instance FUNCTION of a function
// template, when it is a constant index, or -1.
long template_index_of(tree function) {
    if (DECL_LANG_SPECIFIC(function) == nullptr || DECL_TEMPLATE_INFO(function) == NULL_TREE
        || TREE_CODE(DECL_TI_TEMPLATE(function)) != TEMPLATE_DECL || !PRIMARY_TEMPLATE_P(DECL_TI_TEMPLATE(function))) {
        return -1;
    }
    tree const arguments = INNERMOST_TEMPLATE_ARGS(DECL_TI_ARGS(function));
    tree const first =
        arguments != NULL_TREE && TREE_VEC_LENGTH(arguments) > 0 ? TREE_VEC_ELT(arguments, 0) : NULL_TREE;
    return first != NULL_TREE && TREE_CODE(first) == INTEGER_CST && tree_fits_shwi_p(first) && tree_to_shwi(first) >= 0
             ? static_cast<long>(tree_to_shwi(first))
             : -1;
}

// The constant index of the part that a call of CALLEE gives a reference to, or
// -1 (the parts): get of the standard library on a class of kPartClasses, or a
// member function of the base that states its part (states_indexed_part).  The
// receiver is the object of the first parameter.
long part_index_of(tree callee) {
    static tree const get = get_identifier("get");
    tree const type = callee != NULL_TREE && TREE_CODE(callee) == FUNCTION_DECL ? TREE_TYPE(callee) : NULL_TREE;
    if (type == NULL_TREE || TREE_CODE(TREE_TYPE(type)) != REFERENCE_TYPE || TYPE_ARG_TYPES(type) == NULL_TREE
        || DECL_NAME(callee) == NULL_TREE) {
        return -1;
    }
    tree const first = TREE_VALUE(TYPE_ARG_TYPES(type));
    tree const receiver = first != NULL_TREE && is_indirect_type(first) ? element_class(TREE_TYPE(first)) : NULL_TREE;
    if (states_indexed_part(callee, receiver)) {
        return template_index_of(callee);
    }
    if (DECL_NAME(callee) != get || !is_std_scope(callee)) {
        return -1;
    }
    for (const char* name : kPartClasses) {
        if (is_std_class_of(receiver, name)) {
            return template_index_of(callee);
        }
    }
    return -1;
}

// True for the operator* or the operator-> of an owner class, such as a Box, whose result
// is a reference or a pointer to a class.  An owner with such a door holds one object, and
// each call of the door on one owner names that object (the parts).  A borrow class is no
// owner: its door names the object behind the borrow (is_target_door).
bool is_owned_object_door(tree callee) {
    if (callee == NULL_TREE || TREE_CODE(callee) != FUNCTION_DECL || DECL_LANG_SPECIFIC(callee) == nullptr
        || !DECL_OBJECT_MEMBER_FUNCTION_P(callee) || !DECL_OVERLOADED_OPERATOR_P(callee)
        || (!DECL_OVERLOADED_OPERATOR_IS(callee, INDIRECT_REF)
            && !DECL_OVERLOADED_OPERATOR_IS(callee, COMPONENT_REF))) {
        return false;
    }
    tree const owner = TYPE_MAIN_VARIANT(DECL_CONTEXT(callee));
    tree const result = TREE_TYPE(TREE_TYPE(callee));
    if (!is_indirect_type(result) || !CLASS_TYPE_P(TREE_TYPE(result)) || borrow_target(owner) != NULL_TREE) {
        return false;
    }
    const std::vector<OwnerClass>& owners = owner_classes(owner);
    return std::any_of(owners.begin(), owners.end(),
                       [&](const OwnerClass& known) { return known.id == TYPE_UID(owner); });
}

// The constant index of the part that CALLEE gives, or -1: a door of a part, or kOwnedIndex
// for the door of the one object of an owner.
long named_part_index_of(tree callee) { return is_owned_object_door(callee) ? kOwnedIndex : part_index_of(callee); }

// The constant index of the part that CALLEE gives to a name of a structured binding,
// or -1: a door of a part, or the hook get<I> of a class of the base, such as a Record
// (is_binding_hook).
long bound_part_index_of(tree callee) {
    long const index = part_index_of(callee);
    return index < 0 && is_binding_hook(callee) ? template_index_of(callee) : index;
}

// The position of the argument that the call CALL gives back, or -1: the
// position of its callee, and 0 for the internal function of
// __builtin_launder, which gives its pointer argument back.
int call_identity_position(tree call) {
    if (CALL_EXPR_FN(call) == NULL_TREE) {
        return CALL_EXPR_IFN(call) == IFN_LAUNDER ? 0 : -1;
    }
    return identity_position(cp_get_callee_fndecl_nofold(call));
}

// The call of an identity function at NODE, or null.
tree identity_call(tree node) {
    if (node == NULL_TREE || TREE_CODE(node) != CALL_EXPR) {
        return NULL_TREE;
    }
    int const position = call_identity_position(node);
    return position >= 0 && call_expr_nargs(node) > position ? node : NULL_TREE;
}

// The argument that the identity call CALL gives back.
tree identity_argument(tree call) { return CALL_EXPR_ARG(call, call_identity_position(call)); }

bool is_const_target(tree type) {
    if (!is_indirect_type(type)) {
        return false;
    }
    tree target = TREE_TYPE(type);
    while (target != NULL_TREE && TREE_CODE(target) == ARRAY_TYPE) {
        target = TREE_TYPE(target);
    }
    return target != NULL_TREE && TYPE_READONLY(target);
}

bool is_rvalue_reference(tree type) { return TREE_CODE(type) == REFERENCE_TYPE && TYPE_REF_IS_RVALUE(type); }

bool is_closure_type(tree type) {
    return type != NULL_TREE && CLASS_TYPE_P(type) && LAMBDA_TYPE_P(TYPE_MAIN_VARIANT(type));
}

// The closures that an object of TYPE can run, by the TYPE_UID of each class (RunNode):
// TYPE itself, and each one in its members, its bases and its arrays.  A closure also has
// each one behind a capture, at each depth.  A different class has each one behind a pointer
// of its own, and with no ENTERS_POINTERS it has none there (fail open for a pointer to a
// class with a pointer to a closure).  Complexity: the members of the classes, one time for
// each class.
const TypeSet& closures_in(tree type, bool enters_pointers = true) {
    struct Answer {
        TypeSet closures;
        bool is_whole = false;  // the class was complete
    };
    static const TypeSet none;
    static std::map<std::pair<unsigned, bool>, Answer> known;
    type = element_class(type);
    bool const is_closure = is_closure_type(type);
    // The front end completes the class of a closure after its body, so the walk of that body
    // reads the members that the class has then.
    if (type == NULL_TREE || !CLASS_TYPE_P(type) || (!COMPLETE_TYPE_P(type) && !is_closure)) {
        return none;
    }
    Answer& answer = known[std::make_pair(TYPE_UID(type), enters_pointers)];
    if (answer.is_whole) {
        return answer.closures;
    }
    answer.is_whole = COMPLETE_TYPE_P(type);
    TypeSet closures;
    if (is_closure || is_erased_call_class(type)) {
        closures.push_back(TYPE_UID(type));
    }
    for (tree field = TYPE_FIELDS(type); field != NULL_TREE; field = DECL_CHAIN(field)) {
        if (TREE_CODE(field) != FIELD_DECL) {
            continue;
        }
        tree const held = TREE_TYPE(field);
        if (!is_indirect_type(held)) {
            add_types(closures, closures_in(held, enters_pointers));
        } else if (is_closure || enters_pointers) {
            add_types(closures, closures_in(TREE_TYPE(held), is_closure));
        }
    }
    answer.closures = std::move(closures);
    return answer.closures;
}

// The closures that a parameter of the type PARAMETER gives (closures_in).
const TypeSet& closures_of_parameter(tree parameter) {
    return closures_in(is_indirect_type(parameter) ? TREE_TYPE(parameter) : parameter);
}

// The DECL_UID of the function that a call of CALLEE runs, or 0 for a function pointer.
unsigned function_id(tree callee) {
    if (callee == NULL_TREE || TREE_CODE(callee) != FUNCTION_DECL) {
        return 0;
    }
    return DECL_UID(DECL_CLONED_FUNCTION_P(callee) ? DECL_CLONED_FUNCTION(callee) : callee);
}

// The closure that a call of CALLEE itself runs (RunNode), or 0: the class of a call
// operator of a closure or of a class that hides its callable.
unsigned closure_of_call(tree callee) {
    if (callee == NULL_TREE || TREE_CODE(callee) != FUNCTION_DECL || !DECL_CLASS_SCOPE_P(callee)
        || !DECL_OVERLOADED_OPERATOR_P(callee) || !DECL_OVERLOADED_OPERATOR_IS(callee, CALL_EXPR)) {
        return 0;
    }
    tree const type = TYPE_MAIN_VARIANT(DECL_CONTEXT(callee));
    return is_closure_type(type) || is_erased_call_class(type) ? TYPE_UID(type) : 0U;
}

bool has_type(const TypeSet& set, unsigned id) { return std::binary_search(set.begin(), set.end(), id); }

// The owners of a right to write that TYPE is or holds in its bytes.
TypeSet right_owners_in(tree type) {
    TypeSet found;
    if (type != NULL_TREE && CLASS_TYPE_P(type) && COMPLETE_TYPE_P(type)) {
        const TypeSet& parts = ended_parts(type);
        for (const OwnerClass& owner : owner_classes(type)) {
            if (owner.is_right && has_type(parts, owner.id)) {
                add_types(found, TypeSet{owner.id});
            }
        }
    }
    return found;
}

bool holds_right_inside(tree type) { return !right_owners_in(type).empty(); }

// True for a class that has an end of its own: a destructor that runs code, or a right to write.
bool has_own_end(tree type) {
    type = element_class(type);
    return type != NULL_TREE && CLASS_TYPE_P(type) && COMPLETE_TYPE_P(type)
        && (TYPE_HAS_NONTRIVIAL_DESTRUCTOR(type) || holds_write_right(type));
}

// The same, and true for a class that holds such a right in its bytes, which ends with no code.
bool has_end(tree type) { return has_own_end(type) || holds_right_inside(element_class(type)); }

bool holds_displaceable_elements(tree type, int depth = 0);

bool is_always_true(tree condition) {
    return condition == NULL_TREE || integer_nonzerop(tree_strip_any_location_wrapper(condition));
}

tree type_of_callee(tree call, tree callee) {
    if (callee != NULL_TREE) {
        return TREE_TYPE(callee);
    }
    tree function = callee_of(call);
    tree type = function != NULL_TREE ? TREE_TYPE(function) : NULL_TREE;
    if (type != NULL_TREE && POINTER_TYPE_P(type)) {
        type = TREE_TYPE(type);
    }
    return type != NULL_TREE && FUNC_OR_METHOD_TYPE_P(type) ? type : NULL_TREE;
}

// The member functions that give a moved-from object a new value, as an
// assignment does: the names that the rule use-after-move reads as a refill.
constexpr const char* kRefillDoors[] = {"reset", "clear", "emplace", "assign"};

// True for a refill door: a member function of the object, by one of the names of
// kRefillDoors (the moves).
bool is_refill_door(tree callee) {
    if (callee == NULL_TREE || TREE_CODE(callee) != FUNCTION_DECL || DECL_LANG_SPECIFIC(callee) == nullptr
        || !DECL_OBJECT_MEMBER_FUNCTION_P(callee) || DECL_NAME(callee) == NULL_TREE) {
        return false;
    }
    const char* const name = IDENTIFIER_POINTER(DECL_NAME(callee));
    return std::any_of(std::begin(kRefillDoors), std::end(kRefillDoors),
                       [name](const char* door) { return std::strcmp(name, door) == 0; });
}

// True for a try_ door: a function whose name starts with try_.  The rule
// use-after-move reads such a call as one that keeps its argument when it fails,
// so a move into a parameter by value of it is a route of the kind moved-use (the
// moves).
bool is_try_door(tree callee) {
    return callee != NULL_TREE && TREE_CODE(callee) == FUNCTION_DECL && DECL_NAME(callee) != NULL_TREE
        && std::strncmp(IDENTIFIER_POINTER(DECL_NAME(callee)), "try_", 4) == 0;
}

// True for a class, or a reference or a pointer to a class, whose move constructor
// is not trivial, so a move can leave an object of it in a different state (the
// moves).
bool has_complex_move(tree type) {
    tree const held = element_class(type != NULL_TREE && is_indirect_type(type) ? TREE_TYPE(type) : type);
    return held != NULL_TREE && CLASS_TYPE_P(held) && COMPLETE_TYPE_P(held) && TYPE_HAS_COMPLEX_MOVE_CTOR(held);
}

// The object of NODE with each address taken off: the closure or the temporary
// that an argument gives.
tree object_of(tree node) {
    node = strip_value(node);
    for (int depth = 0; node != NULL_TREE && depth < kTypeDepth; ++depth) {
        if (TREE_CODE(node) == ADDR_EXPR) {
            node = strip_value(TREE_OPERAND(node, 0));
            continue;
        }
        if (tree call = identity_call(node)) {
            node = strip_value(identity_argument(call));
            continue;
        }
        break;
    }
    return node;
}

// The types that a borrow of an element of the container TYPE can name, for a class
// with a door that displaces its elements (is_displacing_door): each type argument with
// the classes and the arrays in its own bytes.  A borrow of a type of one byte has the
// type ~0U (borrow_targets), so an element of one byte gives ~0U.  A text has no type
// argument, and its elements are characters.  Complexity: linear in the types.
TypeSet element_types(tree type) {
    TypeSet found;
    tree const container = element_class(type);
    if (container == NULL_TREE || !CLASS_TYPE_P(container)) {
        return found;
    }
    visit_type_arguments(container, [&](tree argument) {
        add_types(found, TypeSet{static_cast<unsigned>(TYPE_UID(TYPE_MAIN_VARIANT(argument)))});
        if (is_one_byte_type(argument)) {
            add_types(found, TypeSet{~0U});
        } else if (CLASS_TYPE_P(argument)) {
            add_types(found, inline_types(argument));
        }
    });
    if (found.empty()) {
        found.push_back(~0U);
    }
    return found;
}

// The class OBJECT and each of its base classes, or none for a null class.  A base class is
// a part of the object itself and no second object.  Complexity: the base classes.
TypeSet object_classes(tree object) {
    TypeSet found;
    if (object == NULL_TREE) {
        return found;
    }
    found.push_back(TYPE_UID(TYPE_MAIN_VARIANT(object)));
    if (CLASS_TYPE_P(object) && COMPLETE_TYPE_P(object) && TYPE_BINFO(object) != NULL_TREE) {
        tree base = NULL_TREE;
        for (int index = 0; BINFO_BASE_ITERATE(TYPE_BINFO(object), index, base); ++index) {
            add_types(found, object_classes(BINFO_TYPE(base)));
        }
    }
    return found;
}

// The value of an argument by value: the front end gives a class by value as the
// address of the object of the parameter.
tree value_of_argument(tree node) {
    tree object = object_of(node);
    return object != NULL_TREE && TREE_CODE(object) == TARGET_EXPR ? object : node;
}

// The one call operator of the class TYPE, or null for a closure, a template and overloads.
tree sole_call_operator(tree type) {
    if (type == NULL_TREE || !CLASS_TYPE_P(type) || !COMPLETE_TYPE_P(type) || is_closure_type(type)) {
        return NULL_TREE;
    }
    tree found = NULL_TREE;
    int count = 0;
    for (ovl_iterator door(get_class_binding_direct(type, ovl_op_identifier(false, CALL_EXPR))); door; ++door) {
        found = *door;
        ++count;
    }
    return count == 1 && TREE_CODE(found) == FUNCTION_DECL ? found : NULL_TREE;
}

// The function that a call of CALLEE binds to the object of its one reference, or null (the bound calls).
// Complexity: linear in the template arguments of CALLEE and in the call operators of the object.
tree bound_function(tree callee) {
    if (callee == NULL_TREE || TREE_CODE(callee) != FUNCTION_DECL || DECL_LANG_SPECIFIC(callee) == nullptr
        || DECL_TEMPLATE_INFO(callee) == NULL_TREE) {
        return NULL_TREE;
    }
    tree const result = DECL_CONSTRUCTOR_P(callee) ? DECL_CONTEXT(callee) : TREE_TYPE(TREE_TYPE(callee));
    tree const parameter = FUNCTION_FIRST_USER_PARMTYPE(callee);
    if (!is_erased_call_class(element_class(result)) || parameter == NULL_TREE || parameter == void_list_node
        || TREE_CODE(TREE_VALUE(parameter)) != REFERENCE_TYPE || TREE_CHAIN(parameter) != void_list_node) {
        return NULL_TREE;
    }
    tree const arguments = INNERMOST_TEMPLATE_ARGS(DECL_TI_ARGS(callee));
    tree found = NULL_TREE;
    for (int index = 0; index < TREE_VEC_LENGTH(arguments); ++index) {
        tree const argument = TREE_VEC_ELT(arguments, index);
        tree const function = TYPE_P(argument) ? NULL_TREE : function_value(strip_value(argument));
        if (function != NULL_TREE && found != NULL_TREE) {
            return NULL_TREE;
        }
        found = function != NULL_TREE ? function : found;
    }
    return found != NULL_TREE ? found : sole_call_operator(element_class(TREE_TYPE(TREE_VALUE(parameter))));
}

// The walk of one body (the order).  Complexity: the statements of the body, times
// two for each loop around them, times the loans of the body.
class LiveWalk {
public:
    LiveWalk(tree function, bool reads_uses) : function_(function), reads_uses_(reads_uses) {
        int index = 0;
        for (tree parameter = DECL_ARGUMENTS(function); parameter != NULL_TREE;
             parameter = DECL_CHAIN(parameter), ++index) {
            parameters_.emplace(static_cast<int>(DECL_UID(parameter)), index);
        }
        if (LAMBDA_FUNCTION_P(function) && DECL_OBJECT_MEMBER_FUNCTION_P(function)) {
            closure_object_ = DECL_ARGUMENTS(function);
            closure_ = TYPE_UID(TYPE_MAIN_VARIANT(DECL_CONTEXT(function)));
        }
        std::size_t given = 0;
        for (tree parameter = DECL_ARGUMENTS(function); parameter != NULL_TREE; parameter = DECL_CHAIN(parameter)) {
            const TypeSet& closures = closures_of_parameter(TREE_TYPE(parameter));
            add_types(given_closures_, closures);
            given += closures.size();
        }
        orders_closures_ = given > 1;
        location_ = DECL_SOURCE_LOCATION(function);
    }

    Reading run() {
        enter_captures();
        walk_statement(DECL_SAVED_TREE(function_));
        if (state_.is_reachable) {
            leave();
        }
        note_exit_builds();
        reading_.turn = turn_of_body();
        for (const auto& [index, homes] : exits_) {
            bool const stays_plainly = !homes.is_taken && homes.stays.size() == 1 && homes.stays.begin()->empty();
            if (!stays_plainly) {
                homes_of(index).add(homes);
            }
        }
        if (is_past_bound_) {
            // The walk saw a part of the body, so its uses can be wrong.  The effects stay.
            Reading unjudged;
            unjudged.is_unjudged = true;
            unjudged.effects = std::move(reading_.effects);
            unjudged.runs = std::move(reading_.runs);
            return unjudged;
        }
        return std::move(reading_);
    }

private:
    // ── The places of the expressions ──

    // The place of the lvalue NODE, or kNoPlace.
    int place_of_lvalue(tree node) {
        node = strip_value(node);
        if (node == NULL_TREE) {
            return kNoPlace;
        }
        switch (TREE_CODE(node)) {
            case VAR_DECL:
                if (DECL_HAS_VALUE_EXPR_P(node)) {
                    return place_of_lvalue(DECL_VALUE_EXPR(node));
                }
                return places_.root(node);
            case PARM_DECL:
            case RESULT_DECL:
                return places_.root(node);
            case COMPONENT_REF: {
                tree field = TREE_OPERAND(node, 1);
                return TREE_CODE(field) == FIELD_DECL ? places_.field(place_of_lvalue(TREE_OPERAND(node, 0)), field)
                                                      : kNoPlace;
            }
            case ARRAY_REF: {
                // An element at a constant index is the part at that index, so two
                // constant indices name two objects, and an index that the unit
                // does not know matches each of them (the parts).
                int const array = place_of_lvalue(TREE_OPERAND(node, 0));
                tree const index = TREE_OPERAND(node, 1);
                bool const is_constant = index != NULL_TREE && TREE_CODE(index) == INTEGER_CST
                                      && tree_fits_shwi_p(index) && tree_to_shwi(index) >= 0;
                return is_constant ? places_.part(array, static_cast<long>(tree_to_shwi(index)), TREE_TYPE(node))
                                   : places_.element(array);
            }
            case INDIRECT_REF:
                return place_of_pointee(TREE_OPERAND(node, 0));
            case TARGET_EXPR:
                return TARGET_EXPR_SLOT(node) != NULL_TREE && DECL_P(TARGET_EXPR_SLOT(node))
                         ? places_.root(TARGET_EXPR_SLOT(node))
                         : kNoPlace;
            case COMPOUND_EXPR:
                return place_of_lvalue(TREE_OPERAND(node, 1));
            case INIT_EXPR:
            case MODIFY_EXPR:
                return place_of_lvalue(TREE_OPERAND(node, 0));
            case CALL_EXPR:
                return identity_call(node) != NULL_TREE ? place_of_pointee(identity_argument(node)) : kNoPlace;
            default:
                return kNoPlace;
        }
    }

    // The pointer parameter of the pointer value NODE when NODE adds an offset to
    // it, as p + at and the address of p[at] do, or null.  The object parameter
    // is no such parameter.
    tree pointer_parameter_plus(tree node) const {
        for (int depth = 0; node != NULL_TREE && depth < kTypeDepth; ++depth) {
            node = tree_strip_any_location_wrapper(node);
            switch (TREE_CODE(node)) {
                case NOP_EXPR:
                case CONVERT_EXPR:
                case NON_LVALUE_EXPR:
                    node = TREE_OPERAND(node, 0);
                    continue;
                case POINTER_PLUS_EXPR: {
                    tree const base = strip_value(TREE_OPERAND(node, 0));
                    bool const is_pointer_parameter = base != NULL_TREE && TREE_CODE(base) == PARM_DECL
                                                   && TREE_CODE(TREE_TYPE(base)) == POINTER_TYPE
                                                   && !is_object_parameter(base);
                    return is_pointer_parameter ? base : NULL_TREE;
                }
                default:
                    return NULL_TREE;
            }
        }
        return NULL_TREE;
    }

    // The place that the pointer or the reference value NODE names, or kNoPlace.
    // A pointer parameter plus an offset names an element of the run at its
    // pointee, and not that pointee, so a move through it is no move of the object
    // of the caller (the pointer parameters).
    int place_of_pointee(tree node) {
        tree const offset_parameter = pointer_parameter_plus(node);
        if (offset_parameter != NULL_TREE) {
            return places_.element(places_.dereference(places_.root(offset_parameter)));
        }
        node = strip_value(node);
        if (node == NULL_TREE) {
            return kNoPlace;
        }
        if (TREE_CODE(node) == ADDR_EXPR) {
            return place_of_lvalue(TREE_OPERAND(node, 0));
        }
        // A comma gives its last operand, as the null test of UBSan gives the object
        // of a constructor.
        if (TREE_CODE(node) == COMPOUND_EXPR) {
            return place_of_pointee(TREE_OPERAND(node, 1));
        }
        if (TREE_CODE(node) == CALL_EXPR) {
            if (identity_call(node) != NULL_TREE) {
                return place_of_pointee(identity_argument(node));
            }
            if (!is_target_door(node)) {
                return door_part(node);
            }
            // The object behind a borrow member of a local names the one object of
            // the loans of the member (the members).  For a value that borrows the object,
            // so does the object behind a borrow in a temporary (place_of_borrowed).
            int const borrow = place_of_pointee(CALL_EXPR_ARG(node, 0));
            int const named = borrow != kNoPlace && places_.kind(borrow) == StepKind::field ? member_pointee(borrow)
                            : borrows_through_temporaries_ ? temporary_pointee(CALL_EXPR_ARG(node, 0))
                                                           : kNoPlace;
            return named != kNoPlace ? named : places_.dereference(borrow);
        }
        if ((VAR_P(node) || TREE_CODE(node) == PARM_DECL) && !DECL_HAS_VALUE_EXPR_P(node)) {
            auto found = state_.names.find(static_cast<int>(DECL_UID(node)));
            if (found != state_.names.end()) {
                return found->second;
            }
        }
        // A temporary pointer as a value names what its slot names (the places).
        if (TREE_CODE(node) == TARGET_EXPR && TARGET_EXPR_SLOT(node) != NULL_TREE && VAR_P(TARGET_EXPR_SLOT(node))) {
            auto found = state_.names.find(static_cast<int>(DECL_UID(TARGET_EXPR_SLOT(node))));
            if (found != state_.names.end()) {
                return found->second;
            }
        }
        if (!is_indirect_type(TREE_TYPE(node))) {
            return kNoPlace;
        }
        // A pointer or a reference member of a local names the one object of the
        // loans of the member, as a pointer local names its object (the members).
        int const pointer = place_of_lvalue(node);
        int const named = TREE_CODE(node) == COMPONENT_REF && pointer != kNoPlace ? member_pointee(pointer) : kNoPlace;
        return named != kNoPlace ? named : places_.dereference(pointer);
    }

    // True for a call of a member of a borrow class whose result is a reference or
    // a pointer to the target of the class, as operator* and operator-> of a Ref.
    // The result names the object behind the borrow that the object of the call
    // holds (the targets of a borrow).
    static bool is_target_door(tree call) {
        tree const callee = cp_get_callee_fndecl_nofold(call);
        if (callee == NULL_TREE || TREE_CODE(callee) != FUNCTION_DECL || DECL_LANG_SPECIFIC(callee) == nullptr
            || !DECL_OBJECT_MEMBER_FUNCTION_P(callee) || call_expr_nargs(call) < 1) {
            return false;
        }
        tree const target = borrow_target(DECL_CONTEXT(callee));
        tree const result = TREE_TYPE(TREE_TYPE(callee));
        return target != NULL_TREE && is_indirect_type(result)
            && element_class(TREE_TYPE(result)) == element_class(target);
    }

    // The call whose result NODE names through its members and dereferences, or
    // null.
    static tree base_call(tree node) {
        for (int depth = 0; node != NULL_TREE && depth < kTypeDepth; ++depth) {
            node = strip_value(node);
            if (node == NULL_TREE) {
                return NULL_TREE;
            }
            switch (TREE_CODE(node)) {
                case ADDR_EXPR:
                case COMPONENT_REF:
                case ARRAY_REF:
                case INDIRECT_REF:
                    node = TREE_OPERAND(node, 0);
                    continue;
                case TARGET_EXPR:
                    node = TARGET_EXPR_INITIAL(node);
                    continue;
                case CALL_EXPR:
                case AGGR_INIT_EXPR:
                    return node;
                default:
                    return NULL_TREE;
            }
        }
        return NULL_TREE;
    }

    // The local reference or pointer through which NODE names its object, or null.
    static tree naming_local(tree node) {
        for (int depth = 0; node != NULL_TREE && depth < kTypeDepth; ++depth) {
            node = strip_value(node);
            if (node == NULL_TREE) {
                return NULL_TREE;
            }
            switch (TREE_CODE(node)) {
                case ADDR_EXPR:
                case COMPONENT_REF:
                case ARRAY_REF:
                case INDIRECT_REF:
                    node = TREE_OPERAND(node, 0);
                    continue;
                case VAR_DECL:
                case PARM_DECL:
                    return !DECL_HAS_VALUE_EXPR_P(node) && is_indirect_type(TREE_TYPE(node)) ? node : NULL_TREE;
                default:
                    return NULL_TREE;
            }
        }
        return NULL_TREE;
    }

    // ── The loans of the values ──

    // The index of LOAN, one for each site (the order).  A new pass over a site whose
    // loan has an end gives the new value a loan of its own.  A local that keeps the
    // value of the pass before keeps the old loan and its ends.  A count of loans above the
    // argument loans-limit of plugin.cpp is an error of the body, so a plant can hold the
    // cost of the walk.
    int add_loan(Loan loan) {
        bound_chain(loan);
        // An owner on the way to the object is on the route of each borrow of it.
        for (int step = loan.place; step != kNoPlace && places_.depth(step) > 0; step = places_.parent(step)) {
            if (const BorrowRoute* const route = places_.owner_route(step)) {
                add_types(loan.route, route->route);
                add_types(loan.direct, route->direct);
            }
        }
        auto [found, is_new] = loan_index_.emplace(loan.key(location_), static_cast<int>(loans_.size()));
        auto const ended = is_new ? state_.ended.end() : state_.ended.find(found->second);
        if (!is_new && (ended == state_.ended.end() || ended->second.empty())) {
            return found->second;
        }
        found->second = static_cast<int>(loans_.size());
        loans_.push_back(std::move(loan));
        count_loan();
        return found->second;
    }

    // Takes the later calls from the loan MADE when the body has kMostChainedLoans loans with a later call.  Then the
    // loan counts with its first call alone (fail closed).  With no such bound, a body with many calls gives one loan
    // for each combination of them.  A loan that only a bound function brings keeps its calls, because each condition
    // of it must hold (the bound calls).
    void bound_chain(Loan& made) const {
        if (!made.carriers.empty() && chained_loans_ >= kMostChainedLoans && !is_of_bound_call(made)) {
            made.carriers.clear();
        }
    }

    // The loans with a later call, up to their bound.  They take no room from the other loans (the bound).
    std::size_t room_of_chains() const { return std::min(chained_loans_, kMostChainedLoans); }

    // Counts the last loan.  Past the bound, the walk stops at its next node (the bound).
    void count_loan() {
        if (!loans_.back().carriers.empty()) {
            ++chained_loans_;
        }
        is_past_bound_ = is_past_bound_ || loans_.size() > kMostLoans + room_of_chains();
        if (state.loans_limit != 0 && loans_.size() == state.loans_limit + 1) {
            error_at(DECL_SOURCE_LOCATION(function_),
                     "quarantine: the walk of the live borrows makes more than %wu loans for this body",
                     state.loans_limit);
        }
    }

    // Adds the loan MADE, a form of the loan SOURCE, with the ends of SOURCE.  The last loan of
    // this site with the same facts is this loan when it has the same ends too.  A chain of
    // calls asks for the loans of each inner call again at each link, so a copy for each
    // question would multiply the ended loans at each link.
    int add_derived_loan(Loan made, int source) {
        bound_chain(made);
        auto found = state_.ended.find(source);
        std::vector<int> const ends = found != state_.ended.end() ? found->second : std::vector<int>{};
        if (ends.empty()) {
            return add_loan(std::move(made));
        }
        auto const known = loan_index_.find(made.key(location_));
        auto const held = known != loan_index_.end() ? state_.ended.find(known->second) : state_.ended.end();
        if (held != state_.ended.end() && held->second == ends) {
            return known->second;
        }
        int const index = add_loan(std::move(made));
        add_indices(state_.ended[index], ends);
        return index;
    }

    // Adds the loan MADE that a transfer of an owner makes out of the loan SOURCE.  A loan with a
    // split has one index for each form, at each place of the code, and the ends of each source of
    // this transfer.  IS_HELD has the loans that a name holds before the transfer, and FRESH the
    // forms that the transfer made: a form that is in none of the two starts with no end, because
    // its old ends are of a value that is gone (the homes of an owner).
    int add_moved_loan(Loan made, int source, const std::vector<bool>& is_held, std::set<int>& fresh) {
        if (made.split < 0) {
            return add_derived_loan(std::move(made), source);
        }
        auto const found = state_.ended.find(source);
        return add_form(std::move(made), found != state_.ended.end() ? found->second : std::vector<int>{}, is_held,
                        fresh);
    }

    // The same for a loan with a split, and with the ends ENDS in place of the ones of its source.
    int add_form(Loan made, const std::vector<int>& ends, const std::vector<bool>& is_held, std::set<int>& fresh) {
        bound_chain(made);
        auto const [form, is_new] = loan_index_.emplace(made.key(UNKNOWN_LOCATION), static_cast<int>(loans_.size()));
        int const index = form->second;
        if (is_new) {
            loans_.push_back(std::move(made));
            count_loan();
        }
        bool const is_kept =
            static_cast<std::size_t>(index) < is_held.size() && is_held[static_cast<std::size_t>(index)];
        if (fresh.insert(index).second && !is_kept) {
            state_.ended.erase(index);
        }
        if (!ends.empty()) {
            add_indices(state_.ended[index], ends);
        }
        return index;
    }

    Loan address_loan(int place, tree pointer) {
        Loan loan;
        loan.place = place;
        loan.named = place;
        loan.is_unique = !is_const_target(TREE_TYPE(pointer));
        return loan;
    }

    // The loans of the object at PLACE: those of its root, unless a later
    // dereference leads to an object that the body does not know.
    std::vector<int> loans_of_place(int place) {
        if (place == kNoPlace) {
            return {};
        }
        int const lender = lender_at(place);
        if (lender >= 0) {
            auto const assumed = state_.loans.find(lender);
            return assumed != state_.loans.end() ? assumed->second : std::vector<int>{};
        }
        int dereferences = 0;
        for (int step = place; step != kNoPlace; step = places_.parent(step)) {
            if (places_.kind(step) == StepKind::dereference && places_.depth(step) != 1) {
                ++dereferences;
            }
        }
        if (dereferences != 0) {
            return {};
        }
        tree const object = places_.root_decl(place);
        int const step = places_.depth(place) >= 1 ? places_.ancestor(place, 1) : kNoPlace;
        bool const is_field = step != kNoPlace && places_.kind(step) == StepKind::field;
        return loans_of_member_of(loans_of_name(object),
                                  is_field && tells_members(object) ? places_.decl(step) : NULL_TREE);
    }

    // ── The loans of a member ──

    // LOANS with the member FIELD as the holder of each one, or with no member for null.
    std::vector<int> with_member(const std::vector<int>& loans, tree field) {
        std::vector<int> found;
        unsigned const member = field != NULL_TREE ? DECL_UID(field) : 0U;
        for (int const loan : loans) {
            if (loans_[loan].member == member) {
                add_index(found, loan);
                continue;
            }
            Loan made = loans_[loan];
            made.member = member;
            made.member_class = field != NULL_TREE ? class_of_field(field) : 0U;
            add_index(found, add_derived_loan(std::move(made), loan));
        }
        return found;
    }

    static unsigned class_of_field(tree field) { return TYPE_UID(TYPE_MAIN_VARIANT(DECL_CONTEXT(field))); }

    // True when the member FIELD can have the loan LOAN of its object.  Each member can have a loan with no
    // member, and a null FIELD stands for the whole object.  A field of a different class, such as a base of
    // the object, does not tell the member of the object.
    bool is_of_member(int loan, tree field) const {
        return field == NULL_TREE || TREE_CODE(field) != FIELD_DECL || loans_[loan].member == 0
            || loans_[loan].member == DECL_UID(field) || loans_[loan].member_class != class_of_field(field);
    }

    // True when the loans of the local or the parameter by value DECL tell the member that holds them.  The
    // proof is closed: the object has two borrows, it is no union, a copy of it keeps each member, and it has
    // one name in the whole body.  A second name, such as a reference, a pointer or a capture, can write a
    // member or read it, and the walk does not follow that (fail closed).
    bool tells_members(tree decl) {
        bool const is_local =
            decl != NULL_TREE && ((VAR_P(decl) && !TREE_STATIC(decl)) || TREE_CODE(decl) == PARM_DECL);
        tree const type = is_local ? TREE_TYPE(decl) : NULL_TREE;
        if (type == NULL_TREE || TREE_CODE(type) != RECORD_TYPE || !CLASS_TYPE_P(type) || !COMPLETE_TYPE_P(type)
            || is_closure_type(type) || !copies_in_place(type) || count_borrow_parts(type) < 2) {
            return false;
        }
        find_second_names();
        return second_names_.count(DECL_UID(decl)) == 0;
    }

    // Reads the addresses of the whole body one time.  Complexity: linear in the nodes of the body.
    void find_second_names() {
        if (!knows_names_) {
            knows_names_ = true;
            static_cast<void>(cp_walk_tree_without_duplicates(&DECL_SAVED_TREE(function_), note_second_name, this));
        }
    }

    // True when each copy of an object of the class TYPE keeps each member in its place: no constructor and no
    // assignment of the class or of a base has a written body.  The direct question declares no implicit
    // member, because GCC keeps such a member for the program.
    static bool copies_in_place(tree type) {
        for (tree const functions :
             {CLASSTYPE_CONSTRUCTORS(type), get_class_binding_direct(type, assign_op_identifier)}) {
            for (ovl_iterator one(functions); one; ++one) {
                if (TREE_CODE(*one) != FUNCTION_DECL || user_provided_p(*one)) {
                    return false;
                }
            }
        }
        tree base = NULL_TREE;
        for (int index = 0; BINFO_BASE_ITERATE(TYPE_BINFO(type), index, base); ++index) {
            if (!copies_in_place(BINFO_TYPE(base))) {
                return false;
            }
        }
        return true;
    }

    // The statement of NODE is an assignment that the compiler wrote, and nothing uses its result.  It copies
    // each member, so it keeps neither of its two addresses.
    void note_plain_store(tree node) {
        tree call = strip_value(node);
        if (call != NULL_TREE && TREE_CODE(call) == INDIRECT_REF) {
            call = strip_value(TREE_OPERAND(call, 0));
        }
        tree const callee =
            call != NULL_TREE && TREE_CODE(call) == CALL_EXPR ? cp_get_callee_fndecl_nofold(call) : NULL_TREE;
        if (callee == NULL_TREE || !DECL_ASSIGNMENT_OPERATOR_P(callee) || user_provided_p(callee)) {
            return;
        }
        for (int index = 0; index < argument_count(call); ++index) {
            tree const given = strip_value(argument_at(call, index));
            if (given != NULL_TREE && TREE_CODE(given) == ADDR_EXPR) {
                read_addresses_.insert(given);
            }
        }
    }

    // The callback of cp_walk_tree for the addresses of a body.  Each address of an object is a second name
    // of it, but for an argument of a call that only reads the object (only_reads).  The walk comes to the
    // call before it comes to its arguments.
    static tree note_second_name(tree* slot, int* walk_subtrees, void* data) {
        LiveWalk& walk = *static_cast<LiveWalk*>(data);
        tree const node = *slot;
        bool const is_statement =
            TREE_CODE(node) == EXPR_STMT
            || ((TREE_CODE(node) == CONVERT_EXPR || TREE_CODE(node) == NOP_EXPR) && VOID_TYPE_P(TREE_TYPE(node)));
        if (is_statement) {
            walk.note_plain_store(TREE_OPERAND(node, 0));
        }
        if (TYPE_P(node)) {
            *walk_subtrees = 0;
        } else if (TREE_CODE(node) == CALL_EXPR || TREE_CODE(node) == AGGR_INIT_EXPR) {
            for (int index = 0; index < argument_count(node); ++index) {
                tree const given = strip_value(argument_at(node, index));
                if (given == NULL_TREE || TREE_CODE(given) != ADDR_EXPR) {
                    continue;
                }
                if (only_reads(node, index)) {
                    walk.read_addresses_.insert(given);
                } else if (index == 0 && counted_by(node) != NULL_TREE) {
                    walk.counting_addresses_.insert(given);
                }
            }
        } else if (tree const address = read_address(node)) {
            walk.read_addresses_.insert(address);
        } else if (TREE_CODE(node) == ADDR_EXPR && walk.read_addresses_.count(node) == 0) {
            walk.add_second_name(TREE_OPERAND(node, 0), walk.counting_addresses_.count(node) != 0);
        }
        return NULL_TREE;
    }

    // True when the walk knows the count of a list after a call of the member CALLEE of it, when it knew the
    // count before the call (the counted lists).  The destructor is the end of the list.
    static bool is_counting_door(tree callee) {
        return callee != NULL_TREE
            && (DECL_DESTRUCTOR_P(callee) || is_adds_last_door(callee) || is_takes_last_door(callee)
                || is_empties_holder_door(callee));
    }

    // The address that the access NODE reads at once, as the front end writes the copy of an object with a
    // trivial copy, or null.  Such an access is the object itself.
    static tree read_address(tree node) {
        tree const address = TREE_CODE(node) == INDIRECT_REF ? strip_value(TREE_OPERAND(node, 0)) : NULL_TREE;
        return address != NULL_TREE && TREE_CODE(address) == ADDR_EXPR ? address : NULL_TREE;
    }

    // The address of the lvalue NODE is a second name of each local that NODE is or names a part of.  With
    // IS_COUNTED, only a door that the walk counts gets the address (the counted lists).
    void add_second_name(tree node, bool is_counted = false) {
        for (node = strip_value(node); node != NULL_TREE; node = strip_value(node)) {
            if (TREE_CODE(node) == COMPONENT_REF || TREE_CODE(node) == ARRAY_REF) {
                node = TREE_OPERAND(node, 0);
            } else if (TREE_CODE(node) == COMPOUND_EXPR) {
                node = TREE_OPERAND(node, 1);
            } else if (TREE_CODE(node) == COND_EXPR) {
                add_second_name(TREE_OPERAND(node, 1));
                node = TREE_OPERAND(node, 2);
            } else if (VAR_P(node) && DECL_HAS_VALUE_EXPR_P(node)) {
                node = DECL_VALUE_EXPR(node);
            } else if (tree const address = read_address(node)) {
                node = TREE_OPERAND(address, 0);
            } else {
                if (DECL_P(node)) {
                    second_names_.insert(DECL_UID(node));
                    if (!is_counted) {
                        uncounted_.insert(DECL_UID(node));
                    }
                }
                return;
            }
        }
    }

    // True when the call CALL gets the address at INDEX only for a read.  The parameter names a const object
    // with no mutable member, and nothing of the call can keep the address: no result whose borrow can name
    // the object, and no argument that can write an object with a borrow.  A destructor that the compiler
    // writes is the end of each member by itself, so it gives the object no second name.
    static bool only_reads(tree call, int index) {
        tree const callee = cp_get_callee_fndecl_nofold(call);
        if (callee != NULL_TREE && DECL_DESTRUCTOR_P(callee) && !user_provided_p(callee)) {
            return index == 0;
        }
        tree const function = callee != NULL_TREE ? type_of_callee(call, callee) : NULL_TREE;
        if (function == NULL_TREE || DECL_CONSTRUCTOR_P(callee)) {
            return false;
        }
        // The type that the parameter declares, or the one of the argument past the declared ones.
        auto const type_at = [&](int position) {
            tree parameter = TYPE_ARG_TYPES(function);
            for (int at = 0; at < position && parameter != NULL_TREE; ++at) {
                parameter = TREE_CHAIN(parameter);
            }
            bool const is_declared = parameter != NULL_TREE && !VOID_TYPE_P(TREE_VALUE(parameter));
            return is_declared ? TREE_VALUE(parameter) : TREE_TYPE(argument_at(call, position));
        };
        tree const type = type_at(index);
        if (!is_indirect_type(type) || !is_const_target(type) || can_change_behind_const(TREE_TYPE(type))) {
            return false;
        }
        tree const result = TREE_TYPE(function);
        if (!VOID_TYPE_P(result) && holds_borrow(result)
            && can_name_one_object(types_named_by(result), inline_types(TREE_TYPE(type)))) {
            return false;
        }
        for (int other = 0; other < argument_count(call); ++other) {
            tree const beside = type_at(other);
            bool const is_indirect = is_indirect_type(beside);
            tree const held = is_indirect ? TREE_TYPE(beside) : beside;
            bool const can_keep = other != index && holds_borrow(held)
                               && (is_indirect ? !is_const_target(beside) || can_change_behind_const(held)
                                               : gives_place_for_writing(held));
            if (can_keep) {
                return false;
            }
        }
        return true;
    }

    // The loans of LOANS, which an object holds, that its member FIELD can have.  A null FIELD gives each one.
    std::vector<int> loans_of_member_of(std::vector<int> loans, tree field) {
        if (field == NULL_TREE || TREE_CODE(field) != FIELD_DECL) {
            return loans;
        }
        loans.erase(std::remove_if(loans.begin(), loans.end(), [&](int loan) { return !is_of_member(loan, field); }),
                    loans.end());
        return with_member(loans, NULL_TREE);
    }

    // True when DECL is a parameter that still holds the borrows that the caller gave it.
    // The object of a closure is none, because its captures have loans of their own.
    bool is_given_object(tree decl) const {
        int const id = static_cast<int>(DECL_UID(decl));
        return TREE_CODE(decl) == PARM_DECL && decl != closure_object_ && state_.loans.count(id) == 0
            && state_.replaced.count(id) == 0;
    }

    // The loans of a value that the body takes from the name DECL (the loans of a
    // parameter).
    std::vector<int> loans_of_name(tree decl) {
        auto const known = state_.loans.find(static_cast<int>(DECL_UID(decl)));
        std::vector<int> found;
        if (known != state_.loans.end()) {
            found = tells_members(decl) ? known->second : with_member(known->second, NULL_TREE);
        } else if (is_given_object(decl) && borrow_target(TREE_TYPE(decl)) != NULL_TREE) {
            add_given_loans(places_.root(decl), TREE_TYPE(decl), false, 0, found);
        }
        auto const assumed = state_.loans.find(assumed_id(decl));
        if (assumed != state_.loans.end()) {
            add_indices(found, assumed->second);
        }
        return found;
    }

    // True for a loan that the walk of a body assumes.  The body does not know the object of such a loan, so
    // no pointer names it (the order in a body).
    bool is_assumed(int loan) const { return loans_[loan].pair.lender != 0; }

    // The number of the assumed loans of the parameter DECL in the loans of a path, beside the ones that the
    // caller gives it (the order in a body).  No name has a negative number.
    static int assumed_id(int id) { return -2 - id; }
    static int assumed_id(tree decl) { return assumed_id(static_cast<int>(DECL_UID(decl))); }

    // The loans of a copy of the object at PLACE, when that object is a parameter, its
    // object by a reference, or a member of one: the borrows that it holds in its bytes
    // (the loans of a parameter).
    std::vector<int> loans_of_copy(int place) {
        std::vector<int> found;
        if (place == kNoPlace || !is_given_object(places_.root_decl(place))) {
            return found;
        }
        for (int step = place; step != kNoPlace; step = places_.parent(step)) {
            if (places_.kind(step) == StepKind::dereference && places_.depth(step) != 1) {
                return found;
            }
        }
        add_given_loans(place, places_.type(place), true, 0, found);
        return found;
    }

    // Adds the loan of each borrow class that the object at PLACE of the class TYPE holds
    // in its bytes, as the caller gave it.  A member that the body gave a different borrow
    // adds none (the loans of a parameter).  With IS_OF_COPY, a copy of the object carries
    // the loans.  Complexity: linear in the members of TYPE.
    void add_given_loans(int place, tree type, bool is_of_copy, int depth, std::vector<int>& found) {
        if (place == kNoPlace || type == NULL_TREE || !CLASS_TYPE_P(type) || !COMPLETE_TYPE_P(type)
            || is_closure_type(type) || depth > kTypeDepth
            || std::any_of(state_.replaced_parts.begin(), state_.replaced_parts.end(),
                           [&](int part) { return places_.holds(part, place); })) {
            return;
        }
        tree const target = borrow_target(type);
        if (target == NULL_TREE) {
            if (holds_borrow(type)) {
                for (tree field = TYPE_FIELDS(type); field != NULL_TREE; field = DECL_CHAIN(field)) {
                    if (TREE_CODE(field) == FIELD_DECL) {
                        add_given_loans(places_.field(place, field), TREE_TYPE(field), is_of_copy, depth + 1, found);
                    }
                }
            }
            return;
        }
        const BorrowRoute& route = borrow_route(type, target);
        Loan loan;
        loan.place = places_.dereference(place);
        loan.named = loan.place;
        loan.source = LoanSource::call;
        loan.is_unique = !CP_TYPE_CONST_P(target);
        loan.is_erased = route.is_erased;
        loan.is_class_borrow = true;
        loan.is_of_copy = is_of_copy;
        loan.route = route.route;
        loan.direct = route.direct;
        loan.targets = route.targets;
        loan.types = types_named_by(type);
        add_index(found, add_loan(std::move(loan)));
    }

    // The body gives the parameter of ID a different borrow, so a value of the name
    // holds only what the store gave it.
    void note_replaced(int id) {
        if (parameters_.count(id) != 0) {
            state_.replaced.insert(id);
            state_.loans.erase(assumed_id(id));
        }
    }

    // The body gives the member at PLACE of a parameter a different borrow.
    void note_replaced_part(int place) {
        if (place != kNoPlace && places_.depth(place) != 0 && parameters_.count(root_id(place)) != 0) {
            state_.replaced_parts.insert(place);
        }
    }

    // The loans of the object at the address NODE.
    std::vector<int> loans_at(tree node) {
        node = strip_value(node);
        if (node == NULL_TREE) {
            return {};
        }
        // std::move of a door of a part names the part, as the door does (the parts).
        if (tree const identity = identity_call(node)) {
            tree const door = strip_value(identity_argument(identity));
            if (door != NULL_TREE && TREE_CODE(door) == CALL_EXPR
                && part_index_of(cp_get_callee_fndecl_nofold(door)) >= 0) {
                return loans_of_value(door);
            }
        }
        std::vector<int> of_temporary;
        if (add_loans_behind_temporary(node, of_temporary)) {
            return of_temporary;
        }
        if (TREE_CODE(node) == CALL_EXPR && identity_call(node) == NULL_TREE) {
            return loans_of_value(node);
        }
        int const place = place_of_borrowed(node);
        if (place == kNoPlace) {
            tree call = base_call(node);
            return call != NULL_TREE && call != node && identity_call(call) == NULL_TREE ? loans_of_call(call)
                                                                                         : std::vector<int>{};
        }
        std::vector<int> const found = loans_of_place(place);
        // No name holds the loans of a temporary.  So when the walk knows no object behind it
        // (temporary_pointee), its value tells them.
        tree const temporary = found.empty() ? borrow_temporary(node) : NULL_TREE;
        bool const is_behind = temporary != NULL_TREE && places_.root_decl(place) == TARGET_EXPR_SLOT(temporary);
        return is_behind ? loans_of_value(temporary) : found;
    }

    // The temporary borrow through which NODE names its object, as the Ref of to(object)->member, or null.  The
    // way goes through members and through one dereference by a door of the borrow (is_target_door).  A second
    // dereference leads to an object that the borrow does not name.  Complexity: linear in the depth of NODE.
    static tree borrow_temporary(tree node) {
        for (int depth = 0; node != NULL_TREE && depth < kTypeDepth; ++depth) {
            node = strip_value(node);
            switch (node != NULL_TREE ? TREE_CODE(node) : ERROR_MARK) {
                case ADDR_EXPR:
                case COMPONENT_REF:
                case ARRAY_REF:
                    node = TREE_OPERAND(node, 0);
                    continue;
                case INDIRECT_REF:
                    node = strip_value(TREE_OPERAND(node, 0));
                    if (node == NULL_TREE || TREE_CODE(node) != CALL_EXPR) {
                        return NULL_TREE;
                    }
                    continue;
                case CALL_EXPR: {
                    tree const given = is_target_door(node) ? strip_value(CALL_EXPR_ARG(node, 0)) : NULL_TREE;
                    bool const is_address = given != NULL_TREE && TREE_CODE(given) == ADDR_EXPR;
                    tree const object = is_address ? strip_value(TREE_OPERAND(given, 0)) : NULL_TREE;
                    return object != NULL_TREE && TREE_CODE(object) == TARGET_EXPR ? object : NULL_TREE;
                }
                default:
                    return NULL_TREE;
            }
        }
        return NULL_TREE;
    }

    // The loans that the object at the address NODE holds in its bytes, and no loan
    // of the object.
    std::vector<int> loans_in(tree node) {
        node = strip_value(node);
        if (node == NULL_TREE) {
            return {};
        }
        std::vector<int> found;
        if (add_loans_behind_temporary(node, found)) {
            return found;
        }
        int const place = place_of_pointee(node);
        if (place != kNoPlace) {
            return loans_of_place(place);
        }
        if (tree call = base_call(node)) {
            for (int index = 0; index < argument_count(call); ++index) {
                tree argument = argument_at(call, index);
                if (argument != NULL_TREE && is_indirect_type(TREE_TYPE(argument))) {
                    add_indices(found, loans_in(argument));
                }
            }
        }
        return found;
    }

    static constexpr int kManyParts = 1000;

    // The number of the parts of TYPE that hold a borrow, and MOST for so many or more: a borrow class,
    // a pointer and a reference are one part, and an array is MOST.  Complexity: linear in the
    // members of the class.
    static int count_borrow_parts(tree type, int most = 2, int depth = 0) {
        if (type == NULL_TREE || !holds_borrow(type) || depth > kTypeDepth) {
            return 0;
        }
        if (TREE_CODE(type) == ARRAY_TYPE) {
            return most;
        }
        if (!CLASS_TYPE_P(type) || is_borrow_class(type)) {
            return 1;
        }
        int count = 0;
        for (tree field = TYPE_FIELDS(type); field != NULL_TREE && count < most; field = DECL_CHAIN(field)) {
            count += TREE_CODE(field) == FIELD_DECL ? count_borrow_parts(TREE_TYPE(field), most, depth + 1) : 0;
        }
        return std::min(count, most);
    }

    // The value that initializes the member FIELD of the object that INITIAL builds.  It is null
    // when no initializer of INITIAL tells it, and IS_ABSENT then tells that the initializer
    // names no value for the member, so the member holds no borrow.
    static tree value_of_member(tree initial, tree field, bool& is_absent) {
        initial = strip_value(initial);
        while (initial != NULL_TREE && TREE_CODE(initial) == TARGET_EXPR) {
            initial = strip_value(TARGET_EXPR_INITIAL(initial));
        }
        if (initial == NULL_TREE || field == NULL_TREE || TREE_CODE(initial) != CONSTRUCTOR) {
            return NULL_TREE;
        }
        unsigned position = 0;
        tree known = NULL_TREE;
        tree value = NULL_TREE;
        FOR_EACH_CONSTRUCTOR_ELT(CONSTRUCTOR_ELTS(initial), position, known, value) {
            if (known == field) {
                return value;
            }
        }
        is_absent = true;
        return NULL_TREE;
    }

    // Adds the loans of the lvalue NODE to FOUND when NODE names a temporary, or a member of one
    // that holds a borrow.  Returns false for each other lvalue.  An assignment reads its source
    // through an address, as *&TARGET_EXPR.  A member of an initializer has the loans of its own
    // value.  A call gives its loans to the whole result.  When the result has two parts that
    // hold a borrow and the loans name two objects, no fact tells which part has which loan, so
    // the member gets none (fail open).  Complexity: linear in the depth of the member and in the
    // initializers on the way to it.
    bool add_loans_of_temporary(tree node, std::vector<int>& found) {
        node = strip_value(node);
        bool const has_borrow = node != NULL_TREE && holds_borrow(TREE_TYPE(node));
        std::vector<tree> fields;
        while (node != NULL_TREE && TREE_CODE(node) != TARGET_EXPR) {
            if (TREE_CODE(node) == INDIRECT_REF) {
                tree const address = strip_value(TREE_OPERAND(node, 0));
                if (address == NULL_TREE || TREE_CODE(address) != ADDR_EXPR) {
                    return false;
                }
                node = TREE_OPERAND(address, 0);
            } else if (TREE_CODE(node) == COMPONENT_REF || TREE_CODE(node) == ARRAY_REF) {
                fields.push_back(TREE_CODE(node) == COMPONENT_REF ? TREE_OPERAND(node, 1) : NULL_TREE);
                node = TREE_OPERAND(node, 0);
            } else {
                return false;
            }
            node = strip_value(node);
        }
        if (node == NULL_TREE || (!fields.empty() && !has_borrow)) {
            return false;
        }
        tree value = node;
        for (; !fields.empty(); fields.pop_back()) {
            bool is_absent = false;
            tree const field = fields.back();
            tree const inner = value_of_member(value, field, is_absent);
            if (is_absent) {
                return true;
            }
            if (inner == NULL_TREE) {
                break;
            }
            if (fields.size() == 1 && is_indirect_type(TREE_TYPE(field))) {
                add_indices(found, loans_of_member(field, inner, NULL_TREE));
                return true;
            }
            value = inner;
        }
        std::vector<int> const whole = loans_of_value(value);
        if (!fields.empty() && count_borrow_parts(TREE_TYPE(value)) > 1) {
            std::set<int> objects;
            for (int const loan : whole) {
                objects.insert(loans_[loan].place);
            }
            if (objects.size() > 1) {
                return true;
            }
        }
        add_indices(found, whole);
        return true;
    }

    // The same for the object at the address NODE.
    bool add_loans_behind_temporary(tree node, std::vector<int>& found) {
        node = strip_value(node);
        return node != NULL_TREE && TREE_CODE(node) == ADDR_EXPR
            && add_loans_of_temporary(TREE_OPERAND(node, 0), found);
    }

    std::vector<int> loans_of_value(tree node) {
        node = strip_value(node);
        if (node == NULL_TREE) {
            return {};
        }
        switch (TREE_CODE(node)) {
            case ADDR_EXPR: {
                std::vector<int> found;
                int const place = place_of_lvalue(TREE_OPERAND(node, 0));
                if (place != kNoPlace) {
                    found.push_back(add_loan(address_loan(place, node)));
                }
                add_indices(found, loans_at(node));
                return found;
            }
            case VAR_DECL:
            case PARM_DECL: {
                if (DECL_HAS_VALUE_EXPR_P(node)) {
                    return loans_of_value(DECL_VALUE_EXPR(node));
                }
                std::vector<int> found = loans_of_name(node);
                if (found.empty()) {
                    found = loans_of_copy(places_.root(node));
                }
                // A reference as a value is the address of its object.
                if (TREE_CODE(TREE_TYPE(node)) == REFERENCE_TYPE) {
                    int const place = place_of_pointee(node);
                    if (place != kNoPlace) {
                        add_index(found, add_loan(address_loan(place, node)));
                    }
                }
                return found;
            }
            case TARGET_EXPR: {
                // The captures of a temporary closure took their owners already, and the loans of its slot
                // went with them.
                tree const slot = TARGET_EXPR_SLOT(node);
                if (slot != NULL_TREE && DECL_P(slot) && is_closure_type(TREE_TYPE(slot))) {
                    auto const held = state_.loans.find(static_cast<int>(DECL_UID(slot)));
                    if (held != state_.loans.end()) {
                        return held->second;
                    }
                }
                return loans_of_value(TARGET_EXPR_INITIAL(node));
            }
            case COND_EXPR: {
                std::vector<int> found = loans_of_value(TREE_OPERAND(node, 1));
                add_indices(found, loans_of_value(TREE_OPERAND(node, 2)));
                return found;
            }
            case COMPOUND_EXPR:
                return loans_of_value(TREE_OPERAND(node, 1));
            case CONSTRUCTOR:
                return loans_of_constructor(node);
            case CALL_EXPR:
            case AGGR_INIT_EXPR:
                return loans_of_call(node);
            case COMPONENT_REF:
            case ARRAY_REF:
            case INDIRECT_REF: {
                // A temporary has no name that holds its borrows, so its value gives them, also
                // for a member of it.
                std::vector<int> found;
                if (add_loans_of_temporary(node, found)) {
                    return found;
                }
                // A borrow that a member holds.  A borrow behind a pointer is of
                // an object that the body does not know, but for the object of a
                // parameter.
                int const place = place_of_lvalue(node);
                if (!holds_borrow(TREE_TYPE(node))) {
                    return {};
                }
                if (place == kNoPlace) {
                    return loans_behind_door(node);
                }
                tree const root = places_.root_decl(place);
                bool const is_bound = VAR_P(root) && is_tuple_binding(root) && places_.depth(place) == 1;
                bool const is_known = !places_.has_dereference(place) || lender_at(place) >= 0 || is_bound;
                found = is_known ? loans_of_place(place) : std::vector<int>{};
                return found.empty() ? loans_of_copy(place) : found;
            }
            default:
                return {};
        }
    }

    // True for a call, and not for a cast such as std::move.
    static bool is_door_call(tree node) {
        return node != NULL_TREE && TREE_CODE(node) == CALL_EXPR && identity_call(node) == NULL_TREE;
    }

    // The borrows of the value NODE that the code reads through the reference which a call gives, as
    // lender.look() does: the ones that the object of the call holds, when a mark or the member function
    // tells that the reference names a part of it.  Two parts with borrows of different objects give none,
    // because no fact tells which one the door names (fail open).  Complexity: linear in the arguments and
    // in the loans that they hold.
    std::vector<int> loans_behind_door(tree node) {
        tree const type = TREE_TYPE(node);
        tree inner = strip_value(node);
        while (inner != NULL_TREE && (TREE_CODE(inner) == COMPONENT_REF || TREE_CODE(inner) == ARRAY_REF)) {
            inner = strip_value(TREE_OPERAND(inner, 0));
        }
        return inner != NULL_TREE && TREE_CODE(inner) == INDIRECT_REF
                 ? loans_behind_reference(strip_value(TREE_OPERAND(inner, 0)), type)
                 : std::vector<int>{};
    }

    // True when no object that CALL gets by a reference has storage that a borrow of the type TYPE can name:
    // no owner, and no such object in its bytes.  So a copy of a borrow out of it names something else.
    static bool is_bare_lender(tree call, tree type) {
        for (int index = 0; index < argument_count(call); ++index) {
            tree const given = TREE_TYPE(argument_at(call, index));
            tree const held = is_indirect_type(given) ? TREE_TYPE(given) : given;
            if (has_end(held) || can_name_one_object(types_named_by(type), inline_types(held))) {
                return false;
            }
        }
        return true;
    }

    // The same for the value of the type TYPE behind the reference that CALL gives.
    std::vector<int> loans_behind_reference(tree call, tree type) {
        if (!is_door_call(call)) {
            return {};
        }
        tree const callee = cp_get_callee_fndecl_nofold(call);
        tree const function = type_of_callee(call, callee);
        if (callee == NULL_TREE || function == NULL_TREE || !is_indirect_type(TREE_TYPE(function))) {
            return {};
        }
        tree const named = element_class(TREE_TYPE(TREE_TYPE(function)));
        std::vector<int> found;
        std::set<int> objects;
        bool has_parts = false;
        for (int index = 0; index < argument_count(call); ++index) {
            tree const argument = argument_at(call, index);
            if (argument == NULL_TREE || !is_indirect_type(TREE_TYPE(argument))
                || !(is_marked_argument(callee, static_cast<std::size_t>(index)) || is_door_object(callee, index))) {
                continue;
            }
            tree const held = element_class(TREE_TYPE(TREE_TYPE(argument)));
            if (held == NULL_TREE || named == NULL_TREE) {
                continue;
            }
            bool const is_part = has_type(inline_types(held), TYPE_UID(named));
            has_parts = has_parts || (is_part && count_borrow_parts(held) > 1);
            for (int const loan : is_part ? loans_in(argument) : loans_behind_cursor(argument, named)) {
                if (loans_[loan].types.empty() || can_name_one_object(types_named_by(type), loans_[loan].types)) {
                    add_index(found, loan);
                    objects.insert(loans_[loan].place);
                }
            }
        }
        return has_parts && objects.size() > 1 ? std::vector<int>{} : found;
    }

    // The loans that the objects of the class NAMED hold behind the cursor ARGUMENT, as the View in an Option or
    // in an array of Views that a range loop reads.  The cursor borrows the holder of these objects, so the
    // holder has the loans.  Complexity: linear in the loans of the cursor, times the loans of each holder.
    std::vector<int> loans_behind_cursor(tree argument, tree named) {
        std::vector<int> found;
        for (int const cursor : loans_in(argument)) {
            int const holder = loans_[cursor].place;
            tree const object = holder != kNoPlace ? element_class(object_type(places_.type(holder))) : NULL_TREE;
            if (object != NULL_TREE && has_type(inline_types(object), TYPE_UID(named))) {
                add_indices(found, loans_of_place(holder));
            }
        }
        return found;
    }

    std::vector<int> loans_of_constructor(tree node) {
        std::vector<int> found;
        bool const is_closure = is_closure_type(TREE_TYPE(node));
        bool const has_members = !is_closure && count_borrow_parts(TREE_TYPE(node)) > 1;
        unsigned position = 0;
        tree field = NULL_TREE;
        tree value = NULL_TREE;
        FOR_EACH_CONSTRUCTOR_ELT(CONSTRUCTOR_ELTS(node), position, field, value) {
            if (value != NULL_TREE) {
                bool const is_member = has_members && field != NULL_TREE && TREE_CODE(field) == FIELD_DECL;
                add_indices(found, with_member(loans_of_member(field, value, is_closure ? TREE_TYPE(node) : NULL_TREE),
                                               is_member ? field : NULL_TREE));
            }
        }
        return found;
    }

    // Adds to FOUND the place of each parameter that VALUE names: the parameter
    // itself, its object by a reference, or a local that holds a borrow of the
    // parameter (parameter_copies_).
    void add_named_parameters(tree value, std::vector<int>& found) {
        // A value that holds no borrow, as a copy of a count or of a capability,
        // carries no borrow into a store (the stores of a borrow).
        if (is_store_reading() && value != NULL_TREE && TREE_TYPE(value) != NULL_TREE
            && !is_indirect_type(TREE_TYPE(value)) && !holds_borrow(TREE_TYPE(value))) {
            return;
        }
        tree const named = value != NULL_TREE ? strip_value(object_of(value)) : NULL_TREE;
        int const place = named != NULL_TREE && TREE_CODE(named) == PARM_DECL ? places_.root(named)
                        : value != NULL_TREE                                  ? place_of_pointee(value)
                                                                              : kNoPlace;
        tree const root = place != kNoPlace ? places_.root_decl(place) : named;
        if (root == NULL_TREE) {
            return;
        }
        if (TREE_CODE(root) == PARM_DECL) {
            add_index(found, place);
            return;
        }
        add_held_parameters(root, found);
    }

    bool is_store_reading() const { return read_steps_ != nullptr; }

    // Adds to FOUND the parameters whose borrows the local ROOT holds: for the ends
    // beside a borrow, or for the reading of a store.  The reading of a store also
    // collects the steps of the calls that can store such a borrow in the local (the
    // stores of a borrow).
    void add_held_parameters(tree root, std::vector<int>& found) {
        unsigned const local = DECL_P(root) ? DECL_UID(root) : 0U;
        auto const& copies = is_store_reading() ? store_copies_ : parameter_copies_;
        auto const copy = copies.find(local);
        if (copy != copies.end()) {
            add_indices(found, copy->second);
        }
        auto const steps = store_steps_.find(local);
        if (is_store_reading() && steps != store_steps_.end()) {
            read_steps_->insert(steps->second.begin(), steps->second.end());
        }
    }

    // True when a store reading skips the argument at INDEX of CALLEE, of the class
    // HELD (the stores of a borrow): a value that holds no borrow, given to a pack of
    // the general declaration.  A pack forwards each value into a new object, as the
    // make door of an arena builds a copy, so the result names no such argument.
    bool is_forwarded_value(tree callee, int index, tree held) const {
        if (!is_store_reading() || callee == NULL_TREE || held == NULL_TREE || holds_borrow(held)) {
            return false;
        }
        tree const general = general_declaration(callee);
        int position = 0;
        for (tree parameter = DECL_ARGUMENTS(general); parameter != NULL_TREE;
             parameter = DECL_CHAIN(parameter), ++position) {
            if (DECL_PACK_P(parameter)) {
                return position <= index;
            }
            if (position == index) {
                return false;
            }
        }
        return false;
    }

    // Adds to FOUND the place of each parameter whose borrow the value VALUE holds
    // (the ends beside a borrow): a parameter that it names, by a reference or by a
    // copy, directly, through a temporary or through a local, and a parameter that
    // it derives a borrow from.  A value of a call derives a borrow from an argument
    // when the value holds a borrow and its route reaches the argument, as a window
    // of a View reaches the View.  A constructor derives it from each argument, and
    // an aggregate that holds a borrow from each member.  Each branch of a condition
    // counts.  Complexity: linear in the nodes of VALUE.
    void add_parameters_of(tree value, std::vector<int>& found, int depth = 0) {
        if (value == NULL_TREE || depth >= kTypeDepth) {
            return;
        }
        add_named_parameters(value, found);
        tree init = strip_value(object_of(value));
        if (init != NULL_TREE && TREE_CODE(init) == TARGET_EXPR) {
            init = strip_value(object_of(TARGET_EXPR_INITIAL(init)));
            add_named_parameters(init, found);
        }
        if (init == NULL_TREE) {
            return;
        }
        // A name of a structured binding and a capture in a closure read through
        // their value.
        if (VAR_P(init) && DECL_HAS_VALUE_EXPR_P(init)) {
            add_parameters_of(DECL_VALUE_EXPR(init), found, depth + 1);
            return;
        }
        switch (TREE_CODE(init)) {
            case COMPONENT_REF:
            case ARRAY_REF:
            case INDIRECT_REF:
                add_parameters_of_part(init, found, depth);
                return;
            case COND_EXPR:
                add_parameters_of(TREE_OPERAND(init, 1), found, depth + 1);
                add_parameters_of(TREE_OPERAND(init, 2), found, depth + 1);
                return;
            case COMPOUND_EXPR:
                add_parameters_of(TREE_OPERAND(init, 1), found, depth + 1);
                return;
            case CONSTRUCTOR: {
                if (!holds_borrow(TREE_TYPE(init))) {
                    return;
                }
                unsigned position = 0;
                tree element = NULL_TREE;
                FOR_EACH_CONSTRUCTOR_VALUE(CONSTRUCTOR_ELTS(init), position, element) {
                    add_parameters_of(element, found, depth + 1);
                }
                return;
            }
            case CALL_EXPR:
            case AGGR_INIT_EXPR:
                add_derived_parameters(init, found, depth + 1);
                return;
            default:
                return;
        }
    }

    // Adds to FOUND the parameter of the object whose member, element or pointee
    // PART reads by value, when PART holds a borrow: the parameter at the root of
    // the place, or the parameters of a local at the root (the ends beside a
    // borrow).  A part of the result of a call, as a member through operator-> of
    // a Ref, gives the parameters that the call derives its result from.  A member
    // that holds no borrow, as a count, gives none.
    void add_parameters_of_part(tree part, std::vector<int>& found, int depth) {
        if (!holds_borrow(TREE_TYPE(part))) {
            return;
        }
        int const place = place_of_lvalue(part);
        tree const root = place != kNoPlace ? places_.root_decl(place) : NULL_TREE;
        if (root != NULL_TREE && TREE_CODE(root) == PARM_DECL) {
            add_index(found, place);
            return;
        }
        if (root != NULL_TREE) {
            add_held_parameters(root, found);
        }
        if (tree const call = base_call(part)) {
            add_parameters_of(call, found, depth + 1);
        }
    }

    // Adds to FOUND the parameters of each argument of CALL that the borrow of its
    // result reaches (the ends beside a borrow).  The route of the result into the
    // class of the argument decides, as it does for the loans of the result
    // (lent_class).  A constructor gives each of its arguments, because the copy or
    // the move of an owner that holds a borrow, as a handle of a channel, carries
    // the borrow, and the route of an owner to its own class names no object (fail
    // closed).  In the reading of a store it gives only an argument that the route
    // reaches, that holds a borrow or that the mark names, because a constructor of
    // a holder can copy each other one.  The first argument of a constructor is the
    // object that it builds, also in an AGGR_INIT_EXPR.
    void add_derived_parameters(tree call, std::vector<int>& found, int depth) {
        tree const callee = cp_get_callee_fndecl_nofold(call);
        bool const is_constructor = callee != NULL_TREE && DECL_CONSTRUCTOR_P(callee);
        tree const type = type_of_callee(call, callee);
        tree const result = is_constructor    ? DECL_CONTEXT(callee)
                          : type != NULL_TREE ? TREE_TYPE(type)
                                              : TREE_TYPE(call);
        if (!is_constructor && (result == NULL_TREE || !holds_borrow(result))) {
            return;
        }
        tree parameter = type != NULL_TREE ? TYPE_ARG_TYPES(type) : NULL_TREE;
        for (int index = 0; index < argument_count(call); ++index) {
            tree const parameter_type = parameter != NULL_TREE ? TREE_VALUE(parameter) : NULL_TREE;
            parameter = parameter != NULL_TREE ? TREE_CHAIN(parameter) : NULL_TREE;
            tree const argument = argument_at(call, index);
            if (is_built_object_argument(callee, index) || argument == NULL_TREE
                || (parameter_type != NULL_TREE && VOID_TYPE_P(parameter_type))) {
                continue;
            }
            tree const held = lent_class(argument, parameter_type);
            if (is_forwarded_value(callee, index, held)) {
                continue;
            }
            bool const is_passed_on = is_constructor
                                   && (!is_store_reading() || holds_borrow(held)
                                       || is_marked_argument(callee, static_cast<std::size_t>(index)));
            if (!is_passed_on && borrow_route(result, held).reach == Reach::none) {
                continue;
            }
            Guess const guess =
                is_store_reading() ? guess_of_argument(callee, index, result, held, parameter_type) : Guess::none;
            if (guess != Guess::none) {
                add_guessed_parameters(argument, guess, depth);
            } else {
                add_parameters_of(argument, found, depth);
            }
        }
    }

    // How sure it is that the RESULT of a call of CALLEE holds a borrow of its argument at
    // INDEX, of the class HELD at a parameter of the type PARAMETER.  A mark tells it.
    static Guess guess_of_argument(tree callee, int index, tree result, tree held, tree parameter) {
        if (callee != NULL_TREE && is_marked_argument(callee, static_cast<std::size_t>(index))) {
            return Guess::none;
        }
        if (is_guessed_borrow(result, held)) {
            return Guess::direct;
        }
        bool const is_sure = is_sure_borrow(callee, index, result, held, parameter)
                          || changes_borrow(callee, index, result, held, parameter);
        return is_sure ? Guess::none : Guess::types;
    }

    // True when only this proves the borrow of the argument at INDEX: CALLEE is a constructor
    // of a View or a Ref, and the argument is a View or a Ref too.  The target of the new one
    // comes from it, as the View of a run comes from the View of a run with a fixed count.
    static bool changes_borrow(tree callee, int index, tree result, tree held, tree parameter) {
        return index > 0 && callee != NULL_TREE && held != NULL_TREE && DECL_CONSTRUCTOR_P(callee)
            && is_borrow_class(held) && is_borrow_class(DECL_CONTEXT(callee))
            && !is_marked_argument(callee, static_cast<std::size_t>(index))
            && !is_sure_borrow(callee, index, result, held, parameter);
    }

    // True when the types prove that the result borrows an argument with no mark (the
    // borrows of a local).  A door of an object that can hold no borrow gives a borrow of
    // that object, and a door of a View or a Ref gives a borrow of its target.  An object
    // that a door consumes gives a borrow that it holds.  A result that can hold an object
    // of the class of a value takes the value into itself, as some() does.
    static bool is_sure_borrow(tree callee, int index, tree result, tree held, tree parameter) {
        if (callee == NULL_TREE || held == NULL_TREE) {
            return false;
        }
        if (index == 0 && DECL_IOBJ_MEMBER_FUNCTION_P(callee) && !DECL_CONSTRUCTOR_P(callee)) {
            bool const is_consumed = FUNCTION_RVALUE_QUALIFIED(TREE_TYPE(callee));
            return is_borrow_class(held)
                || (is_consumed ? holds_borrow(held) && !is_indirect_type(result) : !holds_borrow(held));
        }
        bool const is_taken =
            parameter != NULL_TREE && (!is_indirect_type(parameter) || is_rvalue_reference(parameter));
        return is_taken && holds_borrow(held) && can_hold_object(result, held);
    }

    // True when only a class that stays incomplete in the unit can hold the borrow that
    // a RESULT takes from an object of the class HELD, and HELD holds no such class (the
    // guessed stores).
    static bool is_guessed_borrow(tree result, tree held) {
        return borrow_targets(result).names_only_unread && !borrow_targets(held).names_only_unread;
    }

    // The steps of the reading of a store get each parameter whose borrow ARGUMENT holds,
    // and each step of ARGUMENT, as facts that are no surer than GUESS.
    void add_guessed_parameters(tree argument, Guess guess, int depth) {
        std::set<StoreStep> inner;
        std::set<StoreStep>* const outer = std::exchange(read_steps_, &inner);
        std::vector<int> guessed;
        add_parameters_of(argument, guessed, depth);
        read_steps_ = outer;
        for (int named : guessed) {
            int const source = parameter_index(named);
            if (source >= 0) {
                outer->insert(StoreStep{StoreCall{}, source, named, guess});
            }
        }
        for (StoreStep step : inner) {
            step.guess = std::max(step.guess, guess);
            outer->insert(step);
        }
    }

    // The local at the root of PLACE holds the borrows of the parameters that VALUE
    // holds, when no dereference leads to PLACE (the ends beside a borrow).  The
    // map joins each store, so a later store keeps the earlier parameters.
    void note_parameter_copies(int place, tree value) {
        if (place == kNoPlace || places_.has_dereference(place) || !VAR_P(places_.root_decl(place))) {
            return;
        }
        unsigned const local = DECL_UID(places_.root_decl(place));
        std::vector<int> found;
        add_parameters_of(value, found);
        if (!found.empty()) {
            add_indices(parameter_copies_[local], found);
        }
        std::set<StoreStep> steps;
        std::vector<int> const stored = read_store_sources(value, steps);
        if (!stored.empty()) {
            add_indices(store_copies_[local], stored);
        }
        if (!steps.empty()) {
            store_steps_[local].insert(steps.begin(), steps.end());
        }
    }

    // The place of each parameter whose borrow VALUE holds, for a store (the stores
    // of a borrow): add_parameters_of with the copies of the stores, where a value
    // given to a pack names no parameter.  STEPS gets the steps of the calls that can
    // store a borrow of a parameter in a local that VALUE names.
    std::vector<int> read_store_sources(tree value, std::set<StoreStep>& steps) {
        std::set<StoreStep>* const outer = std::exchange(read_steps_, &steps);
        std::vector<int> found;
        add_parameters_of(value, found);
        read_steps_ = outer;
        return found;
    }

    // The loans of the value VALUE of the member FIELD of an object.  CLOSURE is
    // the class of a closure, or null.  A capture of a parameter gives the parameter
    // the effect is_captured.
    // LENDER is not 0 for a question inside of the question for a capture (the order in a body).
    std::vector<int> loans_of_member(tree field, tree value, tree closure, unsigned lender = 0) {
        bool const is_field = field != NULL_TREE && TREE_CODE(field) == FIELD_DECL;
        unsigned const closure_id = closure != NULL_TREE ? TYPE_UID(TYPE_MAIN_VARIANT(closure)) : 0U;
        std::vector<int> found;
        if (is_field && closure_id != 0) {
            std::vector<int> parameters;
            add_parameters_of(value, parameters);
            for (int parameter : parameters) {
                visit_effects(parameter, [](Effect& effect) {
                    effect.all.is_captured = true;
                    effect.inner.is_captured = true;
                });
            }
        }
        if (is_field && closure_id != 0 && lender == 0 && !is_owner_capture(field) && has_owner_capture(closure)) {
            // The loans of a closure with an owner tell which capture holds them.
            for (int const loan : loans_of_member(field, value, closure, DECL_UID(field))) {
                Loan captured = loans_[loan];
                captured.lender = DECL_UID(field);
                add_index(found, add_derived_loan(std::move(captured), loan));
            }
            return found;
        }
        if (!is_field || !is_indirect_type(TREE_TYPE(field))) {
            for (int loan : loans_of_value(value)) {
                // The call operator can write through a borrow that it captures.
                if (is_field && closure_id != 0 && can_keep_borrow(loans_[loan])
                    && loans_[loan].source != LoanSource::capture) {
                    Loan captured = loans_[loan];
                    captured.source = LoanSource::capture;
                    captured.closure = closure_id;
                    captured.field = DECL_UID(field);
                    add_index(found, add_derived_loan(std::move(captured), loan));
                }
                add_index(found, loan);
            }
            return found;
        }
        int const place = place_of_pointee(value);
        if (place != kNoPlace) {
            Loan loan;
            loan.place = place;
            loan.named = place;
            loan.is_unique = !is_const_target(TREE_TYPE(field));
            if (closure_id != 0) {
                loan.source = LoanSource::capture;
                loan.closure = closure_id;
                loan.field = DECL_UID(field);
            }
            found.push_back(add_loan(std::move(loan)));
        }
        add_indices(found, place != kNoPlace ? loans_at(value) : loans_of_value(value));
        return found;
    }

    // True for a closure that the callee can only run: the result RESULT holds no
    // closure of its type, and its call operator gives no borrow.
    static bool is_body_argument(tree argument, tree result) {
        // A result that hides its callable, as a CallRef, runs the closure at each call of
        // its own, so it keeps the loans of the captures.
        if (is_erased_call_class(result)) {
            return false;
        }
        tree object = object_of(argument);
        tree type = object != NULL_TREE ? TREE_TYPE(object) : NULL_TREE;
        if (is_indirect_type(type)) {
            type = TREE_TYPE(type);
        }
        type = element_class(type);
        if (!is_closure_type(type) || can_hold_object(result, type)) {
            return false;
        }
        tree function = lambda_function(type);
        if (function == NULL_TREE || TREE_CODE(function) != FUNCTION_DECL) {
            return true;
        }
        return undeduced_auto_decl(function) || !holds_borrow(TREE_TYPE(TREE_TYPE(function)));
    }

    // The class of the object that the pointer or the reference ARGUMENT names,
    // when that class derives from the class HELD of its parameter, or HELD.  A
    // function that takes a base class can cast it to the derived class, as a
    // mixin casts *this, so its result can borrow each part of the object at the
    // call.  An empty base class reaches nothing by its own type.
    static tree object_class_at(tree argument, tree held) {
        tree object = object_of(argument);
        while (object != NULL_TREE && TREE_CODE(object) == COMPONENT_REF
               && DECL_FIELD_IS_BASE(TREE_OPERAND(object, 1))) {
            object = strip_value(TREE_OPERAND(object, 0));
        }
        tree type = object != NULL_TREE ? TREE_TYPE(object) : NULL_TREE;
        if (type != NULL_TREE && is_indirect_type(type)) {
            type = TREE_TYPE(type);
        }
        tree const derived = type != NULL_TREE && CLASS_TYPE_P(type) ? TYPE_MAIN_VARIANT(type) : NULL_TREE;
        tree const base = held != NULL_TREE && CLASS_TYPE_P(held) ? TYPE_MAIN_VARIANT(held) : NULL_TREE;
        bool const is_derived = derived != NULL_TREE && base != NULL_TREE && derived != base && COMPLETE_TYPE_P(derived)
                             && COMPLETE_TYPE_P(base) && DERIVED_FROM_P(base, derived);
        return is_derived ? cp_build_qualified_type(derived, cp_type_quals(held)) : held;
    }

    // The class of the object that ARGUMENT lends at a parameter of the type
    // PARAMETER, or the type of the argument by value.  The route of a result into
    // this class tells whether the result borrows the argument.  The loans of a
    // result (loans_of_argument) and the reading of a stored value
    // (add_derived_parameters) both ask for that route, so the two name the same
    // arguments.
    static tree lent_class(tree argument, tree parameter) {
        tree const given = parameter != NULL_TREE ? parameter : TREE_TYPE(argument);
        return is_indirect_type(given) ? object_class_at(argument, TREE_TYPE(given)) : given;
    }

    std::vector<int> loans_of_call(tree call) {
        tree callee = cp_get_callee_fndecl_nofold(call);
        if (is_identity_call(callee) || identity_call(call) != NULL_TREE) {
            return identity_call(call) != NULL_TREE ? loans_at(identity_argument(call)) : std::vector<int>{};
        }
        bool const is_constructor = callee != NULL_TREE && DECL_CONSTRUCTOR_P(callee);
        tree type = type_of_callee(call, callee);
        tree result = is_constructor ? DECL_CONTEXT(callee) : type != NULL_TREE ? TREE_TYPE(type) : TREE_TYPE(call);
        if (!holds_borrow(result)) {
            return {};
        }
        std::vector<int> found;
        tree parameter = type != NULL_TREE ? TYPE_ARG_TYPES(type) : NULL_TREE;
        long const part = part_index_of(callee);
        // A constructor that stores an address of its own object in a member of
        // it lends the object that it builds (stores_own_part).  The route of a
        // class to itself is a copy of its borrows (make_route of route.cpp), so
        // the loan is made here: a shared loan of the whole object, as a Ref of
        // it names it.
        bool const lends_built_object = is_constructor && stores_own_part(callee);
        if (lends_built_object) {
            int const place = place_of_pointee(built_object_address(call));
            if (place != kNoPlace) {
                Loan loan;
                loan.place = place;
                loan.named = place;
                loan.source = LoanSource::call;
                loan.is_class_borrow = true;
                loan.is_self = true;
                add_index(found, add_loan(std::move(loan)));
            }
        }
        for (int index = 0; index < argument_count(call); ++index) {
            tree parameter_type = parameter != NULL_TREE ? TREE_VALUE(parameter) : NULL_TREE;
            parameter = parameter != NULL_TREE ? TREE_CHAIN(parameter) : NULL_TREE;
            if (is_built_object_argument(callee, index)) {
                continue;
            }
            tree const argument = argument_at(call, index);
            tree const held = lent_class(argument, parameter_type);
            bool const is_lent = names_argument(callee, index, result, held);
            std::vector<int> const lent = loans_of_argument(
                argument, parameter_type, result,
                index == 0 && type != NULL_TREE && TREE_CODE(type) == METHOD_TYPE && FUNCTION_RVALUE_QUALIFIED(type),
                index == 0 ? part : -1, !is_try_door(callee), is_lent);
            bool const is_guess =
                !lent.empty() && guess_of_argument(callee, index, result, held, parameter_type) != Guess::none;
            // A door of an object and a constructor carry on the borrow that they get.  Of
            // each other call, only a mark tells which argument its result names.
            bool const is_carried = is_lent || is_constructor || is_door_object(callee, index);
            bool const is_changed = !lent.empty() && changes_borrow(callee, index, result, held, parameter_type);
            add_indices(found, passed_loans(lent, result, is_guess, is_carried, is_changed));
            if (is_constructor && (DECL_COPY_CONSTRUCTOR_P(callee) || DECL_MOVE_CONSTRUCTOR_P(callee))) {
                add_indices(found, loans_of_copy(place_of_pointee(argument)));
            }
        }
        add_bound_loan(call, callee, found);
        return with_member(found, NULL_TREE);
    }

    // Adds to FOUND the loan of the object that the call CALL of the door CALLEE binds to a function (the
    // bound calls).  The object is the last argument, because a constructor has its own object before it.
    void add_bound_loan(tree call, tree callee, std::vector<int>& found) {
        tree const function = bound_function(callee);
        tree const given = function != NULL_TREE ? argument_at(call, argument_count(call) - 1) : NULL_TREE;
        int const place = given != NULL_TREE ? place_of_pointee(given) : kNoPlace;
        if (place == kNoPlace) {
            return;
        }
        std::vector<int> parameters;
        add_parameters_of(given, parameters);
        for (int const parameter : parameters) {
            visit_effects(parameter, [](Effect& effect) {
                effect.all.is_captured = true;
                effect.inner.is_captured = true;
            });
        }
        bound_functions.insert(DECL_UID(function));
        // The capture is the one borrow of the object.  The result names its target with no type, so a plain
        // borrow would end at each call whose body ends an object of some class.
        found.erase(std::remove_if(found.begin(), found.end(), [&](int lent) { return loans_[lent].place == place; }),
                    found.end());
        Loan loan;
        loan.place = place;
        loan.named = place;
        loan.is_unique = !is_const_target(TREE_VALUE(TYPE_ARG_TYPES(TREE_TYPE(function))));
        loan.source = LoanSource::capture;
        loan.closure = DECL_UID(function) | kBoundCall;
        loan.field = kBoundObject;
        add_index(found, add_loan(std::move(loan)));
    }

    // True when the argument at INDEX is the object of a member function CALLEE that is no
    // constructor.
    static bool is_door_object(tree callee, int index) {
        return index == 0 && callee != NULL_TREE && DECL_OBJECT_MEMBER_FUNCTION_P(callee)
            && !DECL_CONSTRUCTOR_P(callee);
    }

    // True when the RESULT of a call of CALLEE surely names storage of its argument at
    // INDEX, of the class HELD (the temporaries): a lifetime mark says it, or the call is a
    // door of an object whose own borrows can name no target of the result.  A byte borrow
    // in the object can name each target, but a target in the own bytes of the object is
    // the stronger fact.
    static bool names_argument(tree callee, int index, tree result, tree held) {
        if (callee == NULL_TREE || held == NULL_TREE) {
            return false;
        }
        if (is_marked_argument(callee, static_cast<std::size_t>(index))) {
            return true;
        }
        if (!is_door_object(callee, index)) {
            return false;
        }
        TypeSet const& named = types_named_by(result);
        TypeSet const& kept = types_named_by(held);
        return !holds_borrow(held) || !can_name_one_object(named, kept)
            || (have_common_type(named, inline_types(held)) && !have_common_type(named, kept));
    }

    // The loans LENT as the RESULT of a call carries them.  With IS_GUESS, only the types
    // tell that it carries them (the borrows of a local).  Without IS_CARRIED, the result
    // can name a different argument, so no loan keeps the fact is_lent.  A loan that can
    // name no target of RESULT loses it too: a door of a Ref in a temporary gives the
    // object behind the Ref, and no storage of the temporary.  With IS_CHANGED, the call
    // changes a View or a Ref into a different one (changes_borrow).
    std::vector<int> passed_loans(const std::vector<int>& lent, tree result, bool is_guess, bool is_carried,
                                  bool is_changed) {
        std::vector<int> found;
        for (int source : lent) {
            Loan passed = loans_[source];
            bool const is_named = passed.types.empty() || can_name_one_object(types_named_by(result), passed.types);
            bool const is_kept = is_carried && is_named;
            if (!is_guess && (is_kept || !passed.is_lent) && (passed.is_changed || !is_changed)) {
                add_index(found, source);
                continue;
            }
            passed.is_guess = passed.is_guess || is_guess;
            passed.is_changed = passed.is_changed || is_changed;
            passed.is_lent = passed.is_lent && is_kept;
            add_index(found, add_derived_loan(std::move(passed), source));
        }
        return found;
    }

    // The loans that the result RESULT of a call gets from ARGUMENT.  IS_CONSUMED
    // tells that the member consumes its object.  PART is the constant index of the
    // part of the object that a door of a part gives, or -1 (the parts).
    // IS_CONSUMING_CALL tells that the callee is no try_ door, so it consumes each
    // linear object that it takes by an rvalue reference.
    // With IS_LENT, the result surely names storage of ARGUMENT (names_argument).
    std::vector<int> loans_of_argument(tree argument, tree parameter, tree result, bool is_consumed, long part,
                                       bool is_consuming_call, bool is_lent = false) {
        if (is_body_argument(argument, result)) {
            return {};
        }
        tree const held = lent_class(argument, parameter);
        const BorrowRoute& route = borrow_route(result, held);
        if (route.reach == Reach::none) {
            return {};
        }
        if (!is_indirect_type(parameter)) {
            std::vector<int> found;
            for (int source : loans_of_value(value_of_argument(argument))) {
                if (!add_capture_loans(source, result, found)) {
                    add_index(found, source);
                }
            }
            return found;
        }
        // An object that the call moves into its result lends nothing, and the
        // borrows that it holds go on.  A View or a Ref of the object owns no
        // object of it (can_own_object), so such a result keeps the loan.  A
        // linear object that a consuming call takes by an rvalue reference ends
        // in the call, so its place holds no object that the result can borrow.
        // But a result whose target can be the linear class itself or a base of
        // it, as a Ref of the argument or a View of its base part, reads the
        // consumed object, so it keeps the loan of the place.
        tree const linear = is_consuming_call && is_linear_class(held) ? element_class(held) : NULL_TREE;
        bool const is_linear_consumed =
            linear != NULL_TREE && !can_name_one_object(types_named_by(result), class_ids(linear));
        if ((is_consumed && !is_indirect_type(result))
            || (is_rvalue_reference(parameter) && (can_own_object(result, held) || is_linear_consumed))) {
            return loans_in(argument);
        }
        bool const is_into = route.reach == Reach::into;
        BorrowRoute const copy = is_into ? route : BorrowRoute{};
        std::vector<int> found;
        int place = is_into ? place_of_borrowed(argument) : kNoPlace;
        if (place != kNoPlace && part >= 0) {
            place = places_.part(place, part, TREE_TYPE(result));
        }
        if (place != kNoPlace) {
            Loan loan;
            loan.place = place;
            loan.named = place;
            loan.source = LoanSource::call;
            loan.is_unique = !is_const_target(parameter);
            loan.is_erased = copy.is_erased;
            loan.route = copy.route;
            loan.direct = copy.direct;
            loan.targets = copy.targets;
            loan.types = types_named_by(result);
            loan.is_class_borrow = CLASS_TYPE_P(result);
            loan.is_lent = is_lent;
            found.push_back(add_loan(std::move(loan)));
        }
        for (int source : loans_at(argument)) {
            if (!is_into && add_capture_loans(source, result, found)) {
                continue;
            }
            Loan derived = loans_[source];
            if (is_into) {
                add_types(derived.route, copy.route);
                derived.is_erased = copy.is_erased;
                derived.direct = copy.direct;
                derived.targets = copy.targets;
                derived.types = types_named_by(result);
                derived.is_class_borrow = derived.is_class_borrow || CLASS_TYPE_P(result);
            }
            add_index(found, add_derived_loan(std::move(derived), source));
        }
        return found;
    }

    // A closure that captures an object by reference lends the result of a call
    // the captured object only on the route of the result into that object.  A
    // result that reaches only through the pointers of the captured object, as a
    // set of tokens of a channel that a lease names, holds the loans of that object
    // and no loan of it.  A result that reaches into the captured object holds a
    // loan of it with that route, as an argument by a reference gives, so an end, a
    // move or an assignment of the object ends the loan.  Adds the loans of the
    // loan SOURCE to FOUND, and returns false when SOURCE is no capture of an object
    // of a known class.
    bool add_capture_loans(int source, tree result, std::vector<int>& found) {
        Loan const known = loans_[source];
        if (known.source != LoanSource::capture || known.place == kNoPlace) {
            return false;
        }
        // A result with the closure in its bytes, as a guard that keeps its body, keeps the
        // capture itself.
        const TypeSet& own = inline_types(result);
        if (std::binary_search(own.begin(), own.end(), known.closure)) {
            return false;
        }
        tree const captured = places_.type(known.place);
        if (captured == NULL_TREE || is_indirect_type(captured)) {
            return false;
        }
        BorrowRoute const inner = borrow_route(result, captured);
        if (inner.reach == Reach::through) {
            for (int held : loans_of_place(known.place)) {
                add_index(found, add_derived_loan(loans_[held], held));
            }
        } else if (inner.reach == Reach::into) {
            Loan made = known;
            made.source = LoanSource::call;
            made.closure = 0;
            made.field = 0;
            made.is_erased = inner.is_erased;
            add_types(made.route, inner.route);
            made.direct = inner.direct;
            made.targets = inner.targets;
            made.types = types_named_by(result);
            made.is_class_borrow = CLASS_TYPE_P(result);
            add_index(found, add_derived_loan(std::move(made), source));
        }
        return true;
    }

    // ── The stores ──

    // A name of a structured binding that reads a member through get() names its
    // own element, so it has no loan of the hidden object.
    static bool is_tuple_binding(tree decl) {
        return DECL_DECOMPOSITION_P(decl) && !DECL_DECOMP_IS_BASE(decl) && !DECL_HAS_VALUE_EXPR_P(decl);
    }

    // The name DECL of a structured binding names the part that its door VALUE gives, as
    // get<0>(pair) does (the parts).  So a change through the name ends a borrow of the part,
    // and an owner that moves out by the name leaves the hidden object of the binding.
    void name_bound_part(tree decl, tree value) {
        if (!is_tuple_binding(decl) || DECL_DECOMP_BASE(decl) == NULL_TREE) {
            return;
        }
        int const part = part_given_by(value, bound_part_index_of);
        if (part != kNoPlace) {
            state_.names.emplace(static_cast<int>(DECL_UID(decl)), part);
            tree const hidden = places_.root_decl(part);
            if (VAR_P(hidden) && DECL_DECOMPOSITION_P(hidden) && TREE_CODE(TREE_TYPE(hidden)) != REFERENCE_TYPE) {
                places_.name_part(part, decl);
            }
        }
    }

    // The name DECL of a structured binding whose door VALUE gives a borrow has the borrows of the hidden
    // object.  An object with two borrows of different objects gives none, because the index of the door
    // tells no field (fail open).
    void give_bound_loans(tree decl, tree value) {
        tree const type = is_indirect_type(TREE_TYPE(decl)) ? TREE_TYPE(TREE_TYPE(decl)) : TREE_TYPE(decl);
        tree const base = is_tuple_binding(decl) ? DECL_DECOMP_BASE(decl) : NULL_TREE;
        if (base == NULL_TREE || !holds_borrow(type) || is_indirect_type(type)) {
            return;
        }
        tree const whole = is_indirect_type(TREE_TYPE(base)) ? TREE_TYPE(TREE_TYPE(base)) : TREE_TYPE(base);
        std::vector<int> found;
        std::set<int> objects;
        for (int const loan : loans_in(value)) {
            if (loans_[loan].types.empty() || can_name_one_object(types_named_by(type), loans_[loan].types)) {
                add_index(found, loan);
                objects.insert(loans_[loan].place);
            }
        }
        // The name has each borrow when no other part of the hidden object holds one.
        bool const has_each = count_borrow_parts(whole, kManyParts) == count_borrow_parts(type, kManyParts);
        if (!found.empty() && (objects.size() == 1 || has_each)) {
            state_.loans[static_cast<int>(DECL_UID(decl))] = with_member(found, NULL_TREE);
        }
    }

    // A store of VALUE into the local DECL.  VALUE can read the old borrow of the
    // name, as place = same_of(place) does.  So the walk reads VALUE first, and
    // then the name drops its old loans and its old place.
    void store_local(tree decl, tree value) {
        int const id = static_cast<int>(DECL_UID(decl));
        tree type = TREE_TYPE(decl);
        if (!holds_borrow(type) || is_tuple_binding(decl)) {
            state_.loans.erase(id);
            state_.names.erase(id);
            name_bound_part(decl, value);
            give_bound_loans(decl, value);
            return;
        }
        std::vector<int> loans = loans_of_value(value);
        int const place = is_indirect_type(type) ? place_of_pointee(value) : kNoPlace;
        state_.loans.erase(id);
        state_.names.erase(id);
        store_members(decl, value);
        if (place != kNoPlace) {
            state_.names.emplace(id, place);
        }
        note_replaced(id);
        if (!loans.empty()) {
            state_.loans.emplace(id, std::move(loans));
        }
    }

    // The slot SLOT of a temporary pointer names the place of its initializer VALUE,
    // as a pointer local does.  The front end keeps the address that a placement new
    // takes, and the pointer that it gives back, in such slots (the places).  A
    // pointer that a call gives back names the object that the call lends to it.
    void name_pointer_slot(tree slot, tree value) {
        if (!is_indirect_type(TREE_TYPE(slot))) {
            return;
        }
        int const id = static_cast<int>(DECL_UID(slot));
        state_.names.erase(id);
        int place = place_of_pointee(value);
        if (place == kNoPlace) {
            place = place_of_lent_result(value);
        }
        int const borrowed = place_borrowed_by_local(place);
        if (borrowed != kNoPlace) {
            place = borrowed;
        }
        if (place != kNoPlace) {
            state_.names.emplace(id, place);
        }
    }

    // The place of the object that the local at the root of PLACE borrows, when
    // PLACE is behind a pointer of that local, or kNoPlace: the one place of the
    // loans of the local.  The walk knows no object behind a pointer of a local,
    // and the loans of the local name the object that its pointers reach, as the
    // slot that free_slot_() of a SegmentList gives names the list.  Loans of two
    // places name no place (fail open).  Complexity: linear in the loans of the
    // local.
    int place_borrowed_by_local(int place) const {
        if (place == kNoPlace || !places_.has_dereference(place)) {
            return kNoPlace;
        }
        tree const root = places_.root_decl(place);
        if (!VAR_P(root) || DECL_HAS_VALUE_EXPR_P(root)) {
            return kNoPlace;
        }
        auto const held = state_.loans.find(static_cast<int>(DECL_UID(root)));
        if (held == state_.loans.end()) {
            return kNoPlace;
        }
        int found = kNoPlace;
        for (int loan : held->second) {
            int const named = loans_[loan].place;
            if (named == kNoPlace || named == found || is_assumed(loan)) {
                continue;
            }
            if (found != kNoPlace) {
                return kNoPlace;
            }
            found = named;
        }
        return found;
    }

    // The place of the object that a call lends to the pointer VALUE that it gives
    // back, or kNoPlace: the one place of the loans of VALUE, as the object of a
    // call through such a pointer takes them (read_argument).  An element of a run
    // is one place, so the slot of a list names the list.  Loans of two places name
    // no place (fail open).  Complexity: linear in the loans of VALUE.
    int place_of_lent_result(tree value) {
        tree const call = strip_value(value);
        if (call == NULL_TREE || TREE_CODE(call) != CALL_EXPR || identity_call(call) != NULL_TREE) {
            return kNoPlace;
        }
        int found = kNoPlace;
        for (int loan : loans_at(call)) {
            int const place = loans_[loan].place;
            if (place == kNoPlace || place == found || is_assumed(loan)) {
                continue;
            }
            if (found != kNoPlace) {
                return kNoPlace;
            }
            found = place;
        }
        return found;
    }

    // The place that the pointer NODE names through a pointer local or the slot of
    // a pointer, as the result of a placement new, or kNoPlace.
    int place_through_pointer(tree node) {
        for (int depth = 0; node != NULL_TREE && depth < kTypeDepth; ++depth) {
            node = strip_value(node);
            if (node != NULL_TREE && TREE_CODE(node) == COMPOUND_EXPR) {
                node = TREE_OPERAND(node, 1);
                continue;
            }
            break;
        }
        if (node == NULL_TREE || !(VAR_P(node) || TREE_CODE(node) == PARM_DECL) || DECL_HAS_VALUE_EXPR_P(node)) {
            return kNoPlace;
        }
        auto const found = state_.names.find(static_cast<int>(DECL_UID(node)));
        return found != state_.names.end() ? found->second : kNoPlace;
    }

    // A store of a value with the loans LOANS into the part PLACE of a local,
    // through a pointer that names the part (place_through_pointer).  The local
    // keeps the loans of its other parts, and a store of the whole local replaces
    // its loans.
    void store_through_pointer(int place, std::vector<int> loans) {
        if (place == kNoPlace || places_.has_dereference(place)) {
            return;
        }
        tree const root = places_.root_decl(place);
        if (!VAR_P(root) || DECL_HAS_VALUE_EXPR_P(root) || TREE_STATIC(root) || !holds_borrow(TREE_TYPE(root))) {
            return;
        }
        int const id = static_cast<int>(DECL_UID(root));
        if (places_.depth(place) == 0) {
            state_.loans.erase(id);
        }
        if (!loans.empty()) {
            add_indices(state_.loans[id], loans);
        }
    }

    // The objects that a borrow can name (lenders_behind).  IS_COMPLETE tells that the walk knows each of
    // them: no loan of the borrow is one that the walk of a body only assumes.
    struct Lenders {
        std::vector<int> places;
        bool is_complete = false;
    };

    // A store of VALUE, of the class TYPE with the loans LOANS, into one of LENDERS, the objects that the
    // borrow in front of the store can name, such as the array behind an element of a View.  The walk
    // does not know which one gets the value, so each local of them holds the loans too, and it keeps its
    // other loans, also after a store of a different value (fail closed).  When each of them is an object
    // of the caller, the value surely stays after the body, so a loan of a local is a finding
    // (note_frame_loans).  Complexity: the lenders times the loans of the value.
    void store_behind_borrow(const Lenders& lenders, tree value, tree type, const std::vector<int>& loans) {
        bool const outlives_body = lenders.is_complete
                                && std::all_of(lenders.places.begin(), lenders.places.end(),
                                               [&](int lender) { return is_object_of_caller(lender); });
        for (int const lender : lenders.places) {
            tree const root = lender != kNoPlace ? places_.root_decl(lender) : NULL_TREE;
            if (root == NULL_TREE) {
                continue;
            }
            if (is_object_of_caller(lender)) {
                note_stored(lender, value, type);
                if (outlives_body) {
                    note_frame_loans(lender, loans, kNoPlace, NULL_TREE, StoreCall{});
                }
            } else if (!loans.empty() && VAR_P(root) && !DECL_HAS_VALUE_EXPR_P(root) && !TREE_STATIC(root)
                       && !places_.has_dereference(lender) && holds_borrow(TREE_TYPE(root))) {
                add_indices(state_.loans[static_cast<int>(DECL_UID(root))], loans);
            }
        }
    }

    // Adds the loans that the local DECL holds to INTO.
    void add_loans_of_local(std::vector<int>& into, tree decl) const {
        if (decl == NULL_TREE || !VAR_P(decl)) {
            return;
        }
        auto const held = state_.loans.find(static_cast<int>(DECL_UID(decl)));
        if (held != state_.loans.end()) {
            add_indices(into, held->second);
        }
    }

    // The places of the objects that the borrow in front of the member TARGET at PLACE can name.  Three
    // values can hold that borrow: the local at the root of PLACE, the local reference or pointer that
    // the expression starts with, and a call or a temporary, as at() of a View and the Ref that get()
    // gives.  READ has the loans of the last ones, which the walk read at TARGET (loans_at).  A second
    // reading would come after the moves of the value, and it would make new loans.
    // Such a value can also hold the borrows that its object holds, as a list of Views does.  So only
    // a place whose class can own the object in front counts.
    Lenders lenders_behind(tree target, int place, const std::vector<int>& read) const {
        std::vector<int> behind = read;
        if (place != kNoPlace && places_.has_dereference(place)) {
            add_loans_of_local(behind, places_.root_decl(place));
        }
        // The steps that stay in the bytes of the object in front, and then those to its borrow.
        auto const is_own_step = [](tree node) {
            return TREE_CODE(node) == ADDR_EXPR || TREE_CODE(node) == COMPONENT_REF || TREE_CODE(node) == ARRAY_REF;
        };
        tree object = strip_value(target);
        int depth = 0;
        for (; object != NULL_TREE && depth < kTypeDepth && is_own_step(object); ++depth) {
            object = strip_value(TREE_OPERAND(object, 0));
        }
        tree front = object != NULL_TREE ? TREE_TYPE(object) : NULL_TREE;
        if (front != NULL_TREE && is_indirect_type(front)) {
            front = TREE_TYPE(front);
        }
        for (; object != NULL_TREE && depth < kTypeDepth && (is_own_step(object) || TREE_CODE(object) == INDIRECT_REF);
             ++depth) {
            object = strip_value(TREE_OPERAND(object, 0));
        }
        if (object != NULL_TREE && VAR_P(object) && is_indirect_type(TREE_TYPE(object))) {
            add_loans_of_local(behind, object);
        }
        bool const has_assumed = std::any_of(behind.begin(), behind.end(), [&](int loan) { return is_assumed(loan); });
        return Lenders{places_that_own(behind, front), !has_assumed};
    }

    // The places of LOANS whose class can own an object of the class OBJECT.  The object behind a borrow
    // class, as the one that a View parameter names, has the class of the target.  A place with no known
    // class counts (fail closed).
    std::vector<int> places_that_own(const std::vector<int>& loans, tree object) const {
        std::vector<int> found;
        for (int const loan : loans) {
            int const place = loans_[loan].place;
            if (place == kNoPlace || is_assumed(loan)) {
                continue;
            }
            tree owner = places_.type(place);
            if (owner == NULL_TREE && places_.kind(place) == StepKind::dereference) {
                owner = borrow_target(places_.type(places_.parent(place)));
            }
            if (owner == NULL_TREE || object == NULL_TREE || can_own_object(owner, object)) {
                add_index(found, place);
            }
        }
        return found;
    }

    // The local whose bytes hold the object of a member store: NODE itself, or the
    // object that holds NODE as a member, a base or an element at some depth.  A step
    // through a pointer or a reference leaves the bytes of the local, so it gives no local.
    static tree holder_of_member(tree node) {
        for (int depth = 0; node != NULL_TREE && depth < kTypeDepth
                            && (TREE_CODE(node) == COMPONENT_REF || TREE_CODE(node) == ARRAY_REF);
             ++depth) {
            node = strip_value(TREE_OPERAND(node, 0));
        }
        return node;
    }

    // A store to a member of a local.  The front end gives an initializer that is
    // no constant as one store for each member, also for a member of a member, of
    // a base, as the cells of a Record, and of an element of an array.
    void store_member(tree target, tree value) {
        tree const owner = strip_value(TREE_OPERAND(target, 0));
        tree const field = TREE_OPERAND(target, 1);
        int const member = place_of_lvalue(target);
        store_member_loans(member, field, value);
        note_replaced_part(member);
        tree const object = holder_of_member(owner);
        if (object == NULL_TREE || !VAR_P(object) || DECL_HAS_VALUE_EXPR_P(object) || TREE_CODE(field) != FIELD_DECL
            || !holds_borrow(TREE_TYPE(object))) {
            return;
        }
        std::vector<int> const added =
            loans_of_member(field, value, is_closure_type(TREE_TYPE(owner)) ? TREE_TYPE(owner) : NULL_TREE);
        give_member_loans(member, added);
    }

    // The member at MEMBER of a local gets the loans ADDED.  They replace the ones that this member had,
    // when the class of the local has two members with a borrow, so that the loans tell their member.
    void give_member_loans(int member, const std::vector<int>& added) {
        tree const object = places_.root_decl(member);
        int const id = static_cast<int>(DECL_UID(object));
        int const step = places_.depth(member) >= 1 ? places_.ancestor(member, 1) : kNoPlace;
        bool const is_field = step != kNoPlace && places_.kind(step) == StepKind::field;
        tree const field = is_field && tells_members(object) ? places_.decl(step) : NULL_TREE;
        auto const held = state_.loans.find(id);
        if (field != NULL_TREE && step == member && held != state_.loans.end()) {
            std::vector<int>& loans = held->second;
            loans.erase(std::remove_if(loans.begin(), loans.end(),
                                       [&](int loan) { return loans_[loan].member == DECL_UID(field); }),
                        loans.end());
        }
        if (!added.empty()) {
            add_indices(state_.loans[id], with_member(added, field));
        }
    }

    // ── The members ──

    // True for the type of a member that names one object: a pointer, a reference,
    // or a borrow class with the mark names_one_object, as a Ref (the members).
    static bool names_one_object_member(tree type) {
        return type != NULL_TREE
            && ((TREE_CODE(type) == POINTER_TYPE && TREE_CODE(TREE_TYPE(type)) != FUNCTION_TYPE
                 && TREE_CODE(TREE_TYPE(type)) != METHOD_TYPE)
                || TREE_CODE(type) == REFERENCE_TYPE || names_one_object(type));
    }

    // The type of the object behind a member of the type TYPE that names one
    // object, or null.
    static tree member_target(tree type) {
        if (type == NULL_TREE) {
            return NULL_TREE;
        }
        return is_indirect_type(type) ? TREE_TYPE(type) : names_one_object(type) ? borrow_target(type) : NULL_TREE;
    }

    // True when the place MEMBER is a member of a local, through fields only, and
    // the local is no closure: the members that a store of the body names.
    bool is_member_of_local(int member) const {
        if (member == kNoPlace || places_.depth(member) == 0) {
            return false;
        }
        for (int step = member; places_.depth(step) > 0; step = places_.parent(step)) {
            if (places_.kind(step) != StepKind::field) {
                return false;
            }
        }
        tree const root = places_.root_decl(member);
        return VAR_P(root) && !DECL_HAS_VALUE_EXPR_P(root) && !is_closure_type(TREE_TYPE(root));
    }

    // A store of VALUE into the member MEMBER, of the field FIELD, of a local: the
    // member holds the loans of VALUE, and no loan of its old value.  A store of a
    // class gives each member of it the loans of the members of VALUE (the members).
    void store_member_loans(int member, tree field, tree value) {
        if (!is_member_of_local(member) || field == NULL_TREE || TREE_CODE(field) != FIELD_DECL) {
            return;
        }
        for (auto known = state_.members.begin(); known != state_.members.end();) {
            known = places_.holds(member, known->first) ? state_.members.erase(known) : std::next(known);
        }
        if (names_one_object_member(TREE_TYPE(field))) {
            state_.members[member] = loans_of_member(field, value, NULL_TREE);
        } else if (CLASS_TYPE_P(TREE_TYPE(field))) {
            note_members(member, value);
        }
    }

    // A store of VALUE into the local DECL as a whole: its members hold the loans
    // of the members of VALUE (the members).
    void store_members(tree decl, tree value) {
        for (auto known = state_.members.begin(); known != state_.members.end();) {
            known = places_.root_decl(known->first) == decl ? state_.members.erase(known) : std::next(known);
        }
        if (CLASS_TYPE_P(TREE_TYPE(decl)) && !is_closure_type(TREE_TYPE(decl))) {
            note_members(places_.root(decl), value);
        }
    }

    // The members of the object at PLACE get the loans of the members of VALUE: the
    // value of each member of an aggregate initializer, or the members of the
    // object that VALUE copies.  Complexity: linear in the members of VALUE and in
    // the members that the walk knows.
    void note_members(int place, tree value) {
        value = strip_value(value);
        if (value == NULL_TREE || place == kNoPlace) {
            return;
        }
        if (TREE_CODE(value) == TARGET_EXPR) {
            note_members(place, TARGET_EXPR_INITIAL(value));
            return;
        }
        if (TREE_CODE(value) == CONSTRUCTOR) {
            unsigned position = 0;
            tree field = NULL_TREE;
            tree item = NULL_TREE;
            FOR_EACH_CONSTRUCTOR_ELT(CONSTRUCTOR_ELTS(value), position, field, item) {
                if (field == NULL_TREE || TREE_CODE(field) != FIELD_DECL || item == NULL_TREE) {
                    continue;
                }
                int const member = places_.field(place, field);
                if (names_one_object_member(TREE_TYPE(field))) {
                    state_.members[member] = loans_of_member(field, item, NULL_TREE);
                } else if (CLASS_TYPE_P(TREE_TYPE(field))) {
                    note_members(member, item);
                }
            }
            return;
        }
        int const source = copied_place(value);
        if (source == kNoPlace || source == place) {
            return;
        }
        std::vector<std::pair<int, std::vector<int>>> copied;
        for (const auto& [member, loans] : state_.members) {
            if (member != source && places_.holds(source, member)) {
                copied.emplace_back(places_.rebase(member, source, place), loans);
            }
        }
        for (auto& [member, loans] : copied) {
            state_.members[member] = std::move(loans);
        }
    }

    // The place of the object that the value VALUE copies or moves: a name, a
    // member, or the source of a copy or move constructor, or kNoPlace.
    int copied_place(tree value) {
        value = strip_value(value);
        if (value == NULL_TREE) {
            return kNoPlace;
        }
        if (TREE_CODE(value) == TARGET_EXPR) {
            return copied_place(TARGET_EXPR_INITIAL(value));
        }
        if (TREE_CODE(value) == CALL_EXPR || TREE_CODE(value) == AGGR_INIT_EXPR) {
            tree const callee = cp_get_callee_fndecl_nofold(value);
            bool const is_copy = callee != NULL_TREE && TREE_CODE(callee) == FUNCTION_DECL && DECL_CONSTRUCTOR_P(callee)
                              && argument_count(value) == 2;
            return is_copy ? place_of_pointee(argument_at(value, 1)) : kNoPlace;
        }
        bool const is_object = VAR_P(value) || TREE_CODE(value) == PARM_DECL || TREE_CODE(value) == COMPONENT_REF
                            || TREE_CODE(value) == INDIRECT_REF;
        return is_object ? place_of_lvalue(value) : kNoPlace;
    }

    // True when the object at PLACE is of the class TYPE, or of a class that
    // derives from it.
    bool is_object_of(int place, tree type) const {
        tree held = places_.type(place);
        held = held != NULL_TREE && TREE_CODE(held) == REFERENCE_TYPE ? TREE_TYPE(held) : held;
        if (held == NULL_TREE || type == NULL_TREE) {
            return false;
        }
        held = TYPE_MAIN_VARIANT(held);
        type = TYPE_MAIN_VARIANT(type);
        // GCC completes a class before it names a base of it, so the bases of an incomplete
        // class play no part in the body.  The question would make the instance of a
        // class template (the questions to GCC of plugin.h).
        return held == type
            || (CLASS_TYPE_P(held) && COMPLETE_TYPE_P(held) && CLASS_TYPE_P(type) && DERIVED_FROM_P(type, held));
    }

    // The places of the object behind the member MEMBER of a local, which names one
    // object (the members): the place of each loan that a store gave the member,
    // of the type of the object.  A loan of a different type names a run that
    // holds the object, so the member names an element of that run.  A member that
    // no store of the body names reads each loan of the local of that type, as
    // the loans of a holder that a constructor or a call built.  Complexity:
    // linear in the loans of the member or of the local.
    std::vector<int> member_pointees(int member) {
        std::vector<int> found;
        tree const target = is_member_of_local(member) ? member_target(places_.type(member)) : NULL_TREE;
        if (target == NULL_TREE) {
            return found;
        }
        auto const stored = state_.members.find(member);
        bool const is_stored = stored != state_.members.end();
        std::vector<int> const none;
        auto const held = state_.loans.find(root_id(member));
        const std::vector<int>& loans = is_stored ? stored->second : held != state_.loans.end() ? held->second : none;
        std::vector<int> runs;
        for (int loan : loans) {
            int const place = loans_[loan].place;
            if (place == kNoPlace || is_assumed(loan)
                || places_.holds(places_.root(places_.root_decl(member)), place)) {
                continue;
            }
            if (is_object_of(place, target)) {
                add_index(found, place);
            } else if (is_stored) {
                add_index(runs, places_.element(place));
            }
        }
        return found.empty() ? runs : found;
    }

    // The place of the object behind the member MEMBER when the member names one
    // place, or kNoPlace (the members).
    int member_pointee(int member) {
        std::vector<int> const found = member_pointees(member);
        return found.size() == 1 ? found.front() : kNoPlace;
    }

    // The place of the object at the address NODE for a value that borrows it.  Behind a temporary borrow, it is the
    // one object that the borrow names (temporary_pointee).  A call that writes, lends or moves the object asks
    // place_of_pointee, which names no object behind a temporary, so the walk records no effect on it (fail open).
    int place_of_borrowed(tree node) {
        bool const outer = std::exchange(borrows_through_temporaries_, true);
        int const place = place_of_pointee(node);
        borrows_through_temporaries_ = outer;
        return place;
    }

    bool borrows_through_temporaries_ = false;  // place_of_borrowed asks

    // The place of the one object that the borrow in a temporary names, when ARGUMENT is the address of this
    // temporary, or kNoPlace (the temporaries).  Only a class that names one object, as a Ref, tells it.
    // Complexity: the loans of the value of the temporary.
    int temporary_pointee(tree argument) {
        tree const address = strip_value(argument);
        bool const is_address = address != NULL_TREE && TREE_CODE(address) == ADDR_EXPR;
        tree const object = is_address ? strip_value(TREE_OPERAND(address, 0)) : NULL_TREE;
        if (object == NULL_TREE || TREE_CODE(object) != TARGET_EXPR || !names_one_object(TREE_TYPE(object))) {
            return kNoPlace;
        }
        tree const target = borrow_target(TREE_TYPE(object));
        std::vector<int> found;
        for (int const loan : loans_of_value(object)) {
            int const place = loans_[loan].place;
            if (place != kNoPlace && !is_assumed(loan) && is_object_of(place, target)) {
                add_index(found, place);
            }
        }
        return found.size() == 1 ? found.front() : kNoPlace;
    }

    // The place of the named object that the value NODE moves, when its class has a
    // trivial move, or kNoPlace (the transfer).  The front end gives such a move with
    // no constructor: the value reads the object through the rvalue reference that
    // std::move or a cast gives.  Complexity: linear in the conversions of NODE.
    int trivially_moved_place(tree node) {
        for (int depth = 0; node != NULL_TREE && depth < kTypeDepth; ++depth) {
            node = tree_strip_any_location_wrapper(node);
            bool const is_conversion = TREE_CODE(node) == NOP_EXPR || TREE_CODE(node) == CONVERT_EXPR
                                    || TREE_CODE(node) == VIEW_CONVERT_EXPR || TREE_CODE(node) == NON_LVALUE_EXPR;
            if (!is_conversion || is_indirect_type(TREE_TYPE(node))) {
                break;
            }
            node = TREE_OPERAND(node, 0);
        }
        if (node == NULL_TREE || TREE_CODE(node) != INDIRECT_REF) {
            return kNoPlace;
        }
        tree const reference = TREE_OPERAND(node, 0);
        tree const type = reference != NULL_TREE ? TREE_TYPE(reference) : NULL_TREE;
        if (type == NULL_TREE || !is_rvalue_reference(type)) {
            return kNoPlace;
        }
        tree const object = element_class(TREE_TYPE(type));
        return object != NULL_TREE && CLASS_TYPE_P(object) ? place_of_pointee(reference) : kNoPlace;
    }

    // A value VALUE that moves a named object of a class with a trivial move into the
    // object at TO, or into no known object, ends each borrow of the own bytes of the
    // moved object, as a move constructor does (the transfer).
    void end_trivial_move(tree value, int to) {
        int const from = trivially_moved_place(value);
        tree const type = from != kNoPlace ? places_.type(from) : NULL_TREE;
        if (from != kNoPlace && from != to && type != NULL_TREE) {
            transfer_loans(from, to, type, NULL_TREE, MoveKind::whole);
            // An object behind a pointer is no home that the walk follows, so the owner counts as one that
            // stays and ends with its parameter (fail closed).
            bool const is_known_home = to != kNoPlace && (!places_.has_dereference(to) || parameter_index(to) >= 0);
            if (is_known_home && has_end(type) && places_.root_decl(from) != places_.root_decl(to)) {
                note_moved(from);
                note_kept(from, to, type);
            }
        }
    }

    // ── The stores of a borrow ──

    // The index of the parameter by a reference or a pointer whose object holds
    // PLACE through a dereference, or -1: an object of the caller (the stores).
    int holder_parameter(int place) const {
        int const index = parameter_index(place);
        if (index < 0 || !places_.has_dereference(place)) {
            return -1;
        }
        tree const root = places_.root_decl(place);
        return TREE_CODE(root) == PARM_DECL && is_indirect_type(TREE_TYPE(root)) ? index : -1;
    }

    // The index of the parameter that names the object at PLACE for a store, or -1: a holder
    // (holder_parameter), or a parameter of a borrow class by value, as a Ref or a View.  The caller
    // has the object of such a borrow, so a store into it lasts after the body (the stores).
    int keeper_parameter(int place) const {
        int const index = parameter_index(place);
        bool const is_behind_borrow = index >= 0 && places_.has_dereference(place)
                                   && TREE_CODE(places_.root_decl(place)) == PARM_DECL
                                   && borrow_target(TREE_TYPE(places_.root_decl(place))) != NULL_TREE;
        return is_behind_borrow ? index : holder_parameter(place);
    }

    // The body stores VALUE, of a TYPE that holds a borrow, in the object at PLACE.
    // When that object is of the caller, the effect on its parameter keeps each
    // other parameter whose borrow VALUE holds, and each step that a local of VALUE
    // keeps (the stores).  Complexity: linear in the nodes of VALUE.
    void note_stored(int place, tree value, tree type) {
        int const holder = keeper_parameter(place);
        if (holder < 0 || value == NULL_TREE || type == NULL_TREE || !holds_borrow(type)) {
            return;
        }
        std::set<StoreStep> steps;
        std::vector<int> const lent = loans_of_stored(value, type);
        for (int named : read_store_sources(value, steps)) {
            int const source = parameter_index(named);
            Lending const lending = lending_of(named, kNoPlace, lent);
            if (source >= 0 && source != holder) {
                Stores& stores = reading_.effects[parameter_key(function_, holder)].stores;
                stores.add_source(source, lending == Lending::borrow);
            }
            note_closure_store(place, StoreStep{StoreCall{}, source, named, Guess::none, lending});
        }
        add_store_steps(place, steps);
    }

    // ── The borrows of a local ──

    // The loans of the value VALUE that a store writes in an object of TYPE.  A stored
    // address has a loan of the object that it names.
    std::vector<int> loans_of_stored(tree value, tree type) {
        if (is_indirect_type(type)) {
            return loans_of_member_address(value);
        }
        tree const given = TREE_TYPE(value);
        return given != NULL_TREE && is_indirect_type(given) ? loans_at(value) : loans_of_value(value);
    }

    // The loans of the address VALUE: the object that it names, and what that object
    // holds.
    std::vector<int> loans_of_member_address(tree value) {
        std::vector<int> found;
        int const place = place_of_pointee(value);
        if (place != kNoPlace) {
            Loan loan;
            loan.place = place;
            loan.named = place;
            found.push_back(add_loan(std::move(loan)));
        }
        add_indices(found, loans_at(value));
        return found;
    }

    // The type of the object of the parameter or of the capture that NAMED names, with no
    // reference and no pointer.
    tree named_object_type(int named) const {
        tree const capture = capture_at(named);
        tree const type = TREE_TYPE(capture != NULL_TREE ? capture : places_.root_decl(named));
        return is_indirect_type(type) ? TREE_TYPE(type) : type;
    }

    // True when PLACE is a part of the object of the parameter or of the capture that
    // NAMED names, and no pointer or borrow of that object leads to PLACE.
    bool is_own_part_of(int place, int named) const {
        if (place == kNoPlace || places_.root_decl(place) != places_.root_decl(named)
            || capture_at(place) != capture_at(named)) {
            return false;
        }
        tree const capture = capture_at(place);
        int from = places_.ancestor(place, capture != NULL_TREE ? 2 : 0);
        if (is_indirect_type(TREE_TYPE(capture != NULL_TREE ? capture : places_.root_decl(place)))) {
            int const object = places_.ancestor(place, places_.depth(from) + 1);
            if (object == from || places_.kind(object) != StepKind::dereference) {
                return false;
            }
            from = object;
        }
        return !has_dereference_below(place, from);
    }

    // How an argument lends the parameter of NAMED: OBJECT is the place that the argument
    // names, or none, and LOANS are the borrows that it holds.  An object that holds no
    // borrow lends only a borrow of itself.
    Lending lending_of(int named, int object, const std::vector<int>& loans) const {
        if (!holds_borrow(named_object_type(named))) {
            return Lending::borrow;
        }
        if (is_own_part_of(object, named)) {
            return Lending::object;
        }
        bool const is_lent = std::any_of(loans.begin(), loans.end(), [&](int loan) {
            return !loans_[loan].is_guess && is_own_part_of(loans_[loan].place, named);
        });
        return is_lent ? Lending::borrow : Lending::held;
    }

    // True for an object that outlives the frame because the caller has it: behind a
    // parameter by a reference or a pointer, or behind a parameter of a borrow class, as a
    // Ref or a View.
    bool is_object_of_caller(int place) const { return keeper_parameter(place) >= 0; }

    // True for a part of an object that ends with the frame: a local of automatic storage,
    // a temporary or a parameter by value, through no pointer and no borrow.
    bool ends_with_frame(int place) const {
        tree const root = place != kNoPlace ? places_.root_decl(place) : NULL_TREE;
        if (root == NULL_TREE || places_.has_dereference(place) || is_indirect_type(TREE_TYPE(root))) {
            return false;
        }
        return TREE_CODE(root) == PARM_DECL
            || (VAR_P(root) && !TREE_STATIC(root) && !DECL_EXTERNAL(root) && !DECL_THREAD_LOCAL_P(root));
    }

    // The call CALL can store the loans LENT in the object of the caller at TARGET.  Each
    // sure loan of an object that ends with the frame is a finding, when a body of the unit
    // makes the store.  With no call, this body makes it (store_behind_borrow).  OBJECT is
    // the place that the argument names, or none.  PART is the type of an argument that
    // points into the object of a loan at a place that the walk does not know, or null.  A
    // mark on the parameter gives the finding in escape.cpp (the stores into a holder).
    // Complexity: linear in the loans, times the depth of their places.
    void note_frame_loans(int target, const std::vector<int>& lent, int object, tree part, const StoreCall& call) {
        if (!reads_uses_ || !state_.is_reachable || call.is_marked || !is_object_of_caller(target)) {
            return;
        }
        for (int index : lent) {
            int const place = loans_[index].place;
            if (loans_[index].is_guess || is_assumed(index) || !ends_with_frame(place)) {
                continue;
            }
            tree const type = place == object ? places_.type(object) : part;
            bool const needs_object = type != NULL_TREE && holds_borrow(type);
            std::string const holder = capture_at(target) != NULL_TREE
                                         ? "the capture " + places_.text(places_.ancestor(target, 2))
                                         : place_text(places_.root_decl(target));
            reading_.frame_stores.push_back(
                FrameStore{location_, "borrow of " + object_text(places_.root_decl(place)) + " into " + holder, call,
                           loans_[index].store, needs_object});
        }
    }

    // True when the address NODE names a temporary, so its loans are the borrows that the
    // temporary holds.
    static bool names_temporary(tree node) {
        tree const address = strip_value(node);
        tree const object =
            address != NULL_TREE && TREE_CODE(address) == ADDR_EXPR ? strip_value(TREE_OPERAND(address, 0)) : NULL_TREE;
        return object != NULL_TREE && TREE_CODE(object) == TARGET_EXPR;
    }

    // The place of the object that the argument GIVEN names by a reference or a pointer, or
    // none.
    int object_of_argument(const Argument& given) {
        return is_indirect_type(given.parameter) ? place_of_pointee(given.node) : kNoPlace;
    }

    // The call CALL can store the loans LENT of the argument GIVEN in the object of the
    // caller at TARGET (note_frame_loans).  An object that the call takes by an rvalue
    // reference moves to its new owner with its storage, so only the borrows that it holds
    // count.
    void note_frame_stores(int target, std::vector<int> lent, const Argument& given, const StoreCall& call) {
        int const object = object_of_argument(given);
        if (given.is_rvalue && object != kNoPlace) {
            lent.erase(std::remove_if(lent.begin(), lent.end(),
                                      [&](int loan) { return places_.holds(object, loans_[loan].place); }),
                       lent.end());
        }
        bool const is_part = is_indirect_type(given.parameter) && object == kNoPlace && !names_temporary(given.node);
        note_frame_loans(target, lent, object, is_part ? TREE_TYPE(given.parameter) : NULL_TREE, call);
    }

    // The field of the capture that PLACE reads in the body of a closure, or null (the
    // stores of a closure).
    tree capture_at(int place) const {
        if (closure_object_ == NULL_TREE || places_.root_decl(place) != closure_object_ || places_.depth(place) < 2) {
            return NULL_TREE;
        }
        int const member = places_.ancestor(place, 2);
        return places_.kind(member) == StepKind::field ? places_.decl(member) : NULL_TREE;
    }

    // The body of a closure stores in the captured object at HOLDER the borrow of STEP.
    // The effect on the capture keeps where the borrow comes from: an argument of the
    // closure, a capture by value, or the captured object (the stores of a closure).
    void note_closure_store(int holder, const StoreStep& step) {
        tree const kept = capture_at(holder);
        int const index = parameter_index(step.named);
        tree const given = index == 0 ? capture_at(step.named) : NULL_TREE;
        if (kept == NULL_TREE || index < 0 || (index == 0 && (given == NULL_TREE || given == kept))) {
            return;
        }
        int const source = index > 0                          ? kFromArgument
                         : is_indirect_type(TREE_TYPE(given)) ? source_of_capture(DECL_UID(given))
                                                              : kFromValueCapture;
        Stores& stores = reading_.effects[capture_key(closure_, DECL_UID(kept))].stores;
        if (step.call.source < 0 && step.guess == Guess::none) {
            stores.add_source(source, step.lending == Lending::borrow);
        } else {
            stores.steps.insert(StoreStep{step.call, source, kNoPlace, guess_in_closure(step.guess), step.lending});
        }
    }

    // GUESS for a store that goes through a closure (the guessed stores).
    static Guess guess_in_closure(Guess guess) { return guess < Guess::direct ? guess : Guess::closure; }

    // ── The borrow of a sibling ──

    // True when an assignment can replace an object of TYPE: a type with no const
    // and no reference, and for a class an assignment that no rule deletes.  An
    // assignment that the class declares counts also when no assignment can replace a
    // member of the class, such as the one of an Option, whose body ends the owner in
    // it and builds a new one.  An implicit assignment that the front end did not
    // declare yet counts when an assignment can replace each base and each member of
    // the class, and when the class declares no move of its own, which deletes the
    // implicit copy.  The walk makes GCC declare no member and reads no constraint,
    // because GCC keeps those answers for the program (get_class_binding_direct).
    // Complexity: linear in the members of the class, at each depth.
    static bool can_be_assigned(tree type, int depth = 0) {
        if (type == NULL_TREE || TREE_CODE(type) == REFERENCE_TYPE || TYPE_READONLY(strip_array_types(type))) {
            return false;
        }
        tree const object = element_class(type);
        if (object == NULL_TREE || !CLASS_TYPE_P(object) || !COMPLETE_TYPE_P(object) || depth >= kTypeDepth) {
            return true;
        }
        for (ovl_iterator each(get_class_binding_direct(object, assign_op_identifier)); each; ++each) {
            if (!DECL_DELETED_FN(STRIP_TEMPLATE(*each))) {
                return true;
            }
        }
        bool const is_lazy = CLASSTYPE_LAZY_COPY_ASSIGN(object) != 0 || CLASSTYPE_LAZY_MOVE_ASSIGN(object) != 0;
        if (!is_lazy || classtype_has_move_assign_or_move_ctor_p(object, true)) {
            return false;
        }
        for (tree field = TYPE_FIELDS(object); field != NULL_TREE; field = DECL_CHAIN(field)) {
            if (TREE_CODE(field) == FIELD_DECL && !can_be_assigned(TREE_TYPE(field), depth + 1)) {
                return false;
            }
        }
        return true;
    }

    // The member that holds the object at LENT and does not hold the object at
    // TARGET, or kNoPlace when TARGET is the object at LENT or a part of it.  For
    // LENT inside the object at TARGET, it is a member of TARGET.  Complexity: linear
    // in the depth of the two places.
    int sibling_member(int lent, int target) const {
        int const shared = std::min(places_.depth(lent), places_.depth(target));
        int depth = 0;
        while (depth <= shared && places_.ancestor(lent, depth) == places_.ancestor(target, depth)) {
            ++depth;
        }
        bool const has_step = depth > 0 && depth <= places_.depth(lent);
        int const member = has_step ? places_.ancestor(lent, depth) : kNoPlace;
        return member != kNoPlace && places_.kind(member) == StepKind::field ? member : kNoPlace;
    }

    // True when a copy or a move of an object of TYPE writes the bytes of the source
    // into a new object: a copy constructor or a move constructor that no rule
    // deletes.  With IS_OF_COMPILER, only a constructor that the compiler writes
    // counts, because one that the class writes can take the borrow again.  A
    // constructor that the front end did not declare yet counts when each base and
    // each member of the class can move, and when the class declares no move of its
    // own, which deletes the implicit copy.
    static bool can_move_bytes(tree type, bool is_of_compiler, int depth = 0) {
        tree const object = element_class(type);
        if (object == NULL_TREE || !CLASS_TYPE_P(object) || !COMPLETE_TYPE_P(object) || depth >= kTypeDepth) {
            return true;
        }
        bool const is_lazy = CLASSTYPE_LAZY_COPY_CTOR(object) != 0 || CLASSTYPE_LAZY_MOVE_CTOR(object) != 0;
        if (is_lazy && !classtype_has_move_assign_or_move_ctor_p(object, true)) {
            for (tree field = TYPE_FIELDS(object); field != NULL_TREE; field = DECL_CHAIN(field)) {
                if (TREE_CODE(field) == FIELD_DECL && !can_move_bytes(TREE_TYPE(field), false, depth + 1)) {
                    return false;
                }
            }
            return true;
        }
        for (ovl_iterator each(get_class_binding_direct(object, complete_ctor_identifier)); each; ++each) {
            tree const constructor = STRIP_TEMPLATE(*each);
            if ((DECL_COPY_CONSTRUCTOR_P(constructor) || DECL_MOVE_CONSTRUCTOR_P(constructor))
                && !DECL_DELETED_FN(constructor) && (!is_of_compiler || DECL_DEFAULTED_FN(constructor))) {
                return true;
            }
        }
        return false;
    }

    // True when the member KEEPER ends after the member OWNER of the same object: it
    // stands before OWNER in one class, or it is a member of a base of the class of
    // OWNER.  Complexity: linear in the members of the class.
    static bool ends_after(tree keeper, tree owner) {
        tree const context = DECL_CONTEXT(keeper);
        if (context != DECL_CONTEXT(owner)) {
            return DERIVED_FROM_P(context, DECL_CONTEXT(owner));
        }
        for (tree field = TYPE_FIELDS(context); field != NULL_TREE; field = DECL_CHAIN(field)) {
            if (field == keeper || field == owner) {
                return field == keeper;
            }
        }
        return false;
    }

    // True when an element of TYPE in the block of an owner stays where it is, and what
    // it owns stays too, until the owner ends.  Code can write a number, or a class with
    // no end, but the bytes stay.  An owner of the base that keeps its blocks and takes
    // no assignment, such as a BumpArena, keeps what a borrow of a caller names.  Each
    // other class with an end can end a part of itself, and a container can displace its
    // elements.  A class that is only declared tells nothing, so it does not stay.
    static bool stays_in_block(tree type) {
        tree const object = element_class(type);
        if (object == NULL_TREE || !CLASS_TYPE_P(object)) {
            return true;
        }
        if (!COMPLETE_TYPE_P(object) || holds_displaceable_elements(object)) {
            return false;
        }
        return !has_end(object) || (is_block_keeper(object) && !can_be_assigned(object));
    }

    // True for the state of an owner of the base that holds one block for its whole
    // life (the blocks of an owner of foundation/core/Storage.h): its facts are those of
    // one object, or it tells the slots of a count of rows (slots_for).  An owner that
    // grows, and an owner whose doors free single slots, has neither one.
    static bool holds_one_block(tree state) {
        static tree const slots_name = get_identifier("slots_for");
        static tree const facts_name = get_identifier("facts");
        static tree const one_object_name = get_identifier("OneObject");
        for (tree member = TYPE_FIELDS(state); member != NULL_TREE; member = DECL_CHAIN(member)) {
            if (TREE_CODE(member) == FUNCTION_DECL && DECL_NAME(member) == slots_name) {
                return true;
            }
            tree const facts =
                TREE_CODE(member) == TYPE_DECL && DECL_NAME(member) == facts_name ? TREE_TYPE(member) : NULL_TREE;
            if (facts != NULL_TREE && CLASS_TYPE_P(facts) && is_of_base_namespace(TYPE_MAIN_VARIANT(facts))
                && TYPE_IDENTIFIER(TYPE_MAIN_VARIANT(facts)) == one_object_name) {
                return true;
            }
        }
        return false;
    }

    // True for an owner of the base with the word WithHolder that holds one block and
    // whose elements stay in it (the owner of a member of foundation/core/Storage.h).
    // The owner takes no assignment, no door gives its block back before the end of its
    // holder, and a move of the holder leaves the block at its address.  So no code of
    // the holder ends a borrow of it.  The word alone does not prove that: a SlotMap
    // frees single slots, a SmallList moves its elements when it grows, and code can
    // replace an array in a Box.  Complexity: linear in the members of the state and of
    // the elements.
    static bool keeps_each_borrow(tree type) {
        static tree const word_name = get_identifier("WithHolder");
        tree const owner = type != NULL_TREE && CLASS_TYPE_P(type) ? TYPE_MAIN_VARIANT(type) : NULL_TREE;
        if (owner == NULL_TREE || !COMPLETE_TYPE_P(owner) || TYPE_BINFO(owner) == NULL_TREE
            || !is_of_base_namespace(owner)) {
            return false;
        }
        bool has_word = false;
        bool do_elements_stay = true;
        visit_type_arguments(owner, [&](tree argument) {
            tree const named = CLASS_TYPE_P(argument) ? TYPE_MAIN_VARIANT(argument) : NULL_TREE;
            if (named != NULL_TREE && TYPE_IDENTIFIER(named) == word_name && is_of_base_namespace(named)) {
                has_word = true;
            } else {
                do_elements_stay = do_elements_stay && stays_in_block(argument);
            }
        });
        if (!has_word || !do_elements_stay) {
            return false;
        }
        bool is_one_block = false;
        tree base = NULL_TREE;
        for (int index = 0; BINFO_BASE_ITERATE(TYPE_BINFO(owner), index, base); ++index) {
            visit_type_arguments(TYPE_MAIN_VARIANT(BINFO_TYPE(base)), [&](tree argument) {
                is_one_block = is_one_block || (states_its_storage(argument) && holds_one_block(argument));
            });
        }
        return is_one_block;
    }

    // The first object from MEMBER down to the object of LOAN that an assignment can
    // replace and whose assignment ends the loan, or kNoPlace.  Below MEMBER the walk
    // takes only a public member, because the holder can assign no other one, and it
    // stops at a const object.  An object with a trivial end, such as a FixedArray of
    // numbers, owns nothing that an assignment can give back, so its storage stays at
    // its address.  A MEMBER that keeps each borrow until its holder ends has no such
    // part (keeps_each_borrow).  Complexity: linear in the depth of the path, times the
    // members of each class on it.
    int replaceable_part(const Loan& loan, int member) {
        if (keeps_each_borrow(places_.type(member))) {
            return kNoPlace;
        }
        for (int depth = places_.depth(member); depth <= places_.depth(loan.place); ++depth) {
            int const part = places_.ancestor(loan.place, depth);
            tree const field = places_.kind(part) == StepKind::field ? places_.decl(part) : NULL_TREE;
            if (field == NULL_TREE || (part != member && (TREE_PRIVATE(field) || TREE_PROTECTED(field)))) {
                return kNoPlace;
            }
            tree const type = places_.type(part);
            End by_assignment = make_end(EndKind::assignment, part);
            if (has_end(type) && can_be_assigned(type) && ends_loan(loan, part, by_assignment, type)) {
                return part;
            }
            if (TYPE_READONLY(strip_array_types(type))) {
                return kNoPlace;
            }
        }
        return kNoPlace;
    }

    // The way in which the object of LOAN ends or stays behind while the object at
    // TARGET keeps the loan, or no text (the borrow of a sibling).  MEMBER is the
    // member of the object of LOAN that TARGET does not share, or kNoPlace when LOAN
    // names an object that holds TARGET.
    SiblingEnd sibling_end(const Loan& loan, int member, int target) {
        std::string const kept = places_.text(target);
        if (member != kNoPlace) {
            int const replaced = replaceable_part(loan, member);
            if (replaced != kNoPlace) {
                std::string const owner = places_.text(replaced);
                return SiblingEnd{"an assignment of " + owner + " ends the borrow",
                                  "this line is correct today, but any later line that assigns " + owner
                                      + " gives its storage back, and " + kept
                                      + " then names freed storage with no error",
                                  "hold the two in a Paired of foundation/core/Paired.h.  Or keep no borrow in " + kept
                                      + ", and take it from " + owner + " at each use.  Or make " + owner
                                      + " const, so that no line can assign it.  A HeapArray or a Box of plain values "
                                        "can have the word WithHolder in place of const"};
            }
            tree const type = places_.type(member);
            End by_assignment = make_end(EndKind::assignment, member);
            bool const is_ended = ends_loan(loan, member, by_assignment, type);
            End by_scope = make_end(EndKind::scope, member);
            int const depth = places_.depth(member);
            int const keeper = places_.depth(target) >= depth ? places_.ancestor(target, depth) : kNoPlace;
            if (keeper != kNoPlace && places_.kind(keeper) == StepKind::field && has_end(places_.type(keeper))
                && (is_ended || ends_loan(loan, member, by_scope, type))
                && ends_after(places_.decl(keeper), places_.decl(member))) {
                std::string const first = places_.text(member);
                std::string const last = places_.text(keeper);
                return SiblingEnd{
                    first + " ends before " + last + ", whose end runs code",
                    "the members of an object end from the last one to the first one, so the destructor of " + last
                        + " can read " + first + " after its end",
                    "declare " + first + " before " + last + ", so that it ends after it"};
            }
        }
        int const holder = member != kNoPlace ? places_.parent(member) : loan.place;
        tree const object = element_class(places_.type(holder));
        if (object != NULL_TREE && CLASS_TYPE_P(object) && !is_closure_type(object) && names_own_bytes(holder, loan)
            && can_move_bytes(object, true)) {
            std::string const type = type_text(object);
            return SiblingEnd{"a copy or a move of " + type + " leaves the borrow with the old object",
                              "the compiler writes the copy or the move of " + type + ", and it copies the address in "
                                  + kept + ", so the new object reads a member of the old one",
                              "delete the copy and the move of " + type
                                  + ".  When the object must go to a new owner, hold it in a Box and move the Box, so "
                                    "that the object stays in one place"};
        }
        return SiblingEnd{};
    }

    // The object at TARGET, which is of the caller, keeps a value with the loans
    // LOANS (the borrow of a sibling).  A loan of a different member of the same
    // object, or of an object that holds TARGET, is a finding when the borrowed object
    // can end or stay behind while TARGET keeps the loan (sibling_end).  CALL is the
    // call that stores the value, or no call for a store of the body.  Complexity: the
    // loans, times the depth of their places and the members of their classes.
    void note_sibling_borrows(int target, const std::vector<int>& loans, const StoreCall& call = StoreCall{}) {
        if (!reads_uses_ || !state_.is_reachable || holder_parameter(target) < 0) {
            return;
        }
        for (int index : loans) {
            Loan const loan = loans_[index];
            if (is_assumed(index)) {
                continue;
            }
            int const member = loan.place != kNoPlace ? sibling_member(loan.place, target) : kNoPlace;
            bool const is_shared = member != kNoPlace || places_.holds(loan.place, target);
            // A store of the body into an object writes each member of that object.
            if (!is_shared || (call.source < 0 && places_.holds(target, loan.place))) {
                continue;
            }
            int const holder = member != kNoPlace ? places_.parent(member) : loan.place;
            if (places_.kind(target) == StepKind::field && names_own_bytes(holder, loan)) {
                own_borrow_members.insert(DECL_UID(places_.decl(target)));
            }
            SiblingEnd end = sibling_end(loan, member, target);
            if (!end.text.empty()) {
                reading_.sibling_borrows.push_back(
                    SiblingBorrow{location_,
                                  "borrow of " + places_.text(member != kNoPlace ? member : loan.place) + " in "
                                      + places_.text(target) + ": " + end.text,
                                  call, 0, std::move(end.reason), std::move(end.cure)});
                return;
            }
        }
    }

    // The body stores in the member at TARGET of its own object the member at SOURCE,
    // which is the same member of a different object of the class, as a copy or a move
    // that the class writes does.  A borrow of the own bytes of the old object then
    // names the old object.  The end of the unit knows whether the member keeps such a
    // borrow (own_borrow_members).  Complexity: linear in the depth of the two places.
    void note_copied_member(int target, int source) {
        if (!reads_uses_ || source == kNoPlace || target == kNoPlace || places_.kind(target) != StepKind::field
            || places_.depth(source) != places_.depth(target) || holder_parameter(source) < 0
            || !is_object_parameter(places_.root_decl(target)) || is_object_parameter(places_.root_decl(source))) {
            return;
        }
        for (int depth = places_.depth(target); depth > 0; --depth) {
            int const kept = places_.ancestor(target, depth);
            int const given = places_.ancestor(source, depth);
            if (places_.kind(kept) != places_.kind(given) || places_.decl(kept) != places_.decl(given)) {
                return;
            }
        }
        std::string const text = "borrow of an old object in " + places_.text(target) + ": " + places_.text(source)
                               + " names the bytes of its own object";
        std::string const reason = "a constructor of the class stores a borrow of its own object in "
                                 + places_.text(target) + ", so this copy of it names the old object";
        std::string const cure = "delete this copy or move.  When the object must go to a new owner, hold it in a Box "
                                 "and move the Box, so that the object stays in one place";
        reading_.sibling_borrows.push_back(
            SiblingBorrow{location_, text, StoreCall{}, DECL_UID(places_.decl(target)), reason, cure});
    }

    // The effect on the parameter of the object at PLACE keeps each step of STEPS that
    // stores a borrow of a different parameter (the stores of a borrow).  In the body
    // of a closure the effect on the capture keeps the step too.
    void add_store_steps(int place, const std::set<StoreStep>& steps) {
        int const holder = keeper_parameter(place);
        for (const StoreStep& step : steps) {
            if (step.source != holder) {
                reading_.effects[parameter_key(function_, holder)].stores.steps.insert(
                    StoreStep{step.call, step.source, kNoPlace, step.guess, step.lending});
            }
            note_closure_store(place, step);
        }
    }

    // ── The effects ──

    int parameter_index(int place) const {
        if (place == kNoPlace) {
            return -1;
        }
        auto found = parameters_.find(static_cast<int>(DECL_UID(places_.root_decl(place))));
        return found != parameters_.end() ? found->second : -1;
    }

    // Calls VISIT with the effect on the parameter of PLACE, and with the effect on
    // the capture of PLACE.  A local that got an owner of the caller by a move holds
    // the storage of that owner, so an effect on the local is one on the parameter
    // that the owner came from.
    template <typename Visit>
    void visit_effects(int place, Visit visit) {
        int const index = parameter_index(place);
        if (index < 0) {
            auto const found = place != kNoPlace ? state_.held.find(root_id(place)) : state_.held.end();
            if (found != state_.held.end()) {
                for (const HeldOwner& owner : found->second) {
                    visit_effects(owner.place, visit);
                }
            }
            return;
        }
        if (closure_object_ != NULL_TREE && index == 0 && places_.depth(place) >= 2) {
            int const member = places_.ancestor(place, 2);
            if (places_.kind(member) == StepKind::field) {
                visit(reading_.effects[capture_key(closure_, DECL_UID(places_.decl(member)))]);
            }
        }
        visit(reading_.effects[parameter_key(function_, index)]);
    }

    // True when an owner came out of PLACE on each path.
    bool is_taken_out(int place) const {
        return std::any_of(state_.taken_out.begin(), state_.taken_out.end(),
                           [&](int taken) { return places_.overlaps(taken, place); });
    }

    // The body ends the classes OWNERS at PLACE.  An owner that came out of the place
    // does not end there.
    void note_ended(int place, const TypeSet& owners) {
        if (!owners.empty()) {
            for (const HeldOwner& guest : take_guests(place, owners)) {
                note_dropped(guest.place, guest.type);
            }
            bool const is_inner = !is_taken_out(place);
            visit_effects(place, [&](Effect& effect) {
                add_types(effect.all.ended, owners);
                if (is_inner) {
                    add_types(effect.inner.ended, owners);
                }
            });
        }
    }

    void note_ended(int place, tree type) { note_ended(place, ended_parts(type)); }

    // The body lends the object at PLACE to the call operator of a closure, by a
    // parameter of the type LENT (the borrows through a capture).  The lent types
    // are the types that LENT names, the types behind the pointers of each owner
    // that LENT is or owns, and the types of the lent object (add_lent_object_types).
    void note_lent(int place, tree lent) {
        TypeSet types = types_named_by(lent);
        // A unique borrow of an owner reaches the objects that the owner holds
        // behind its pointers, as the elements of an array.
        tree const held = element_class(is_indirect_type(lent) ? TREE_TYPE(lent) : lent);
        if (held != NULL_TREE && CLASS_TYPE_P(held)) {
            for (const OwnerClass& owner : owner_classes(held)) {
                add_types(types, *owner.behind);
            }
        }
        add_lent_object_types(place, types);
        visit_effects(place, [&](Effect& effect) {
            for (Ends* ends : {&effect.all, &effect.inner}) {
                ends->is_lent = true;
                add_types(ends->lent, types);
            }
        });
    }

    // Adds the types of the lent object at PLACE to TYPES: its class, and the
    // typed objects behind the pointers of each owner that it is or owns.  A
    // borrow class, as a Ref, names its target, and a reference to a borrow
    // class names that class, so the object gives the target in each form, and
    // a unique Ref of an array lends its elements.  Raw bytes behind a pointer
    // give no type here, because an erased type meets each borrow (the limits).
    void add_lent_object_types(int place, TypeSet& types) {
        tree placed = places_.type(place);
        placed = placed != NULL_TREE && TREE_CODE(placed) == REFERENCE_TYPE ? TREE_TYPE(placed) : placed;
        tree const object = element_class(placed);
        if (object == NULL_TREE || !CLASS_TYPE_P(object)) {
            return;
        }
        add_types(types, TypeSet{static_cast<unsigned>(TYPE_UID(object))});
        for (const OwnerClass& owner : owner_classes(object)) {
            add_typed_contents(types, *owner.behind);
        }
    }

    // True when PLACE is a member or an element of the object of its root, and not
    // that object itself.  A capture of a closure names the captured object, so it
    // is no member.
    bool is_part(int place) const {
        for (; place != kNoPlace; place = places_.parent(place)) {
            StepKind const kind = places_.kind(place);
            if (kind == StepKind::element || (kind == StepKind::field && !is_capture_field(places_.decl(place)))) {
                return true;
            }
        }
        return false;
    }

    static bool is_capture_field(tree field) {
        tree context = DECL_CONTEXT(field);
        return context != NULL_TREE && TYPE_P(context) && LAMBDA_TYPE_P(context);
    }

    // The body moves the owner of TYPE at PLACE out of its object, into a call or a
    // local.  The body can give the owner back, so the move ends nothing (the borrows
    // through a capture).
    void note_moved_out(int place, tree type) {
        const TypeSet& parts = ended_parts(type);
        if (parts.empty()) {
            return;
        }
        visit_effects(place, [&](Effect& effect) {
            add_types(effect.all.moved, parts);
            add_types(effect.inner.moved, parts);
        });
    }

    // The owner at PLACE ends with a local that holds it, or in its new home.
    void note_dropped(int place, tree type) {
        const TypeSet& parts = ended_parts(type);
        visit_effects(place, [&](Effect& effect) {
            add_types(effect.all.ended, parts);
            add_types(effect.inner.ended, parts);
        });
        note_left_part(place);
    }

    // The part of a parameter at PLACE ends in the body or with the parameter (the left parts).
    void note_left_part(int place) {
        int const whole = places_.depth(place) > 0 ? places_.ancestor(place, 0) : kNoPlace;
        std::vector<unsigned> const path = whole != kNoPlace ? field_path(whole, place) : std::vector<unsigned>{};
        if (!path.empty()) {
            visit_effects(whole, [&](Effect& effect) { effect.inner.left_parts.insert(path); });
        }
    }

    // The call of TAKING takes the object at PLACE.  With GIVES_INNER, its result can
    // get an owner inside the object.
    void note_taking(int place, const Taking& taking, bool gives_inner = false) {
        note_guests_taken(place, taking);
        bool const is_inner = !is_taken_out(place);
        Taking inner = taking;
        inner.is_inner = gives_inner;
        visit_effects(place, [&](Effect& effect) {
            effect.all.takings.insert(taking);
            if (is_inner) {
                effect.inner.takings.insert(inner);
            }
        });
    }

    // The call of TAKING gets the object at PLACE, where owners of other parameters can live (the guests).  Its
    // body can end such an owner, when the object has one owner of the class.  With two, no type tells which one
    // ends (fail open).  Complexity: linear in the guests of the path.
    void note_guests_taken(int place, const Taking& taking) {
        if (place == kNoPlace || state_.guests.empty()) {
            return;
        }
        tree const object = object_type(places_.type(place));
        std::vector<int> owners;
        for (const auto& [home, guests] : state_.guests) {
            for (const HeldOwner& guest : guests) {
                if (places_.overlaps(place, home) && count_owner_parts(object, guest.type) == 1) {
                    owners.push_back(guest.place);
                }
            }
        }
        for (int const owner : owners) {
            visit_effects(owner, [&](Effect& effect) {
                effect.all.takings.insert(taking);
                effect.inner.takings.insert(taking);
            });
        }
    }

    // True for a parameter that the caller gives by a move.
    bool is_given_parameter(int place) const {
        tree decl = places_.root_decl(place);
        return TREE_CODE(decl) == PARM_DECL
            && (!is_indirect_type(TREE_TYPE(decl)) || is_rvalue_reference(TREE_TYPE(decl)));
    }

    // ── The homes of an owner ──

    // The parameters whose owner the object at PLACE has: the parameter of PLACE, or the ones
    // whose owners its local holds.
    std::set<int> owner_parameters(int place) const {
        std::set<int> found;
        int const index = parameter_index(place);
        if (index >= 0) {
            found.insert(index);
        } else if (place != kNoPlace) {
            auto const held = state_.held.find(root_id(place));
            for (std::size_t one = 0; held != state_.held.end() && one < held->second.size(); ++one) {
                found.insert(parameter_index(held->second[one].place));
            }
        }
        return found;
    }

    Homes& homes_of(int index) { return reading_.effects[parameter_key(function_, index)].homes; }

    // The owners of other parameters that live at PLACE, an object of the caller (the guests).  They leave it
    // here, because their owner ends there or goes on.  A guest whose home is only a larger object counts when that
    // object has one owner of its class.  ENDED holds the classes that end, and a null ENDED stands for each class.
    // Complexity: linear in the guests of the path.
    std::vector<HeldOwner> take_guests(int place, const TypeSet& ended) {
        std::vector<HeldOwner> found;
        if (place == kNoPlace) {
            return found;
        }
        for (auto home = state_.guests.begin(); home != state_.guests.end();) {
            std::vector<HeldOwner>& guests = home->second;
            auto const leaves = [&](const HeldOwner& guest) {
                bool const is_there = places_.holds(place, home->first)
                                   || (places_.holds(home->first, place)
                                       && count_owner_parts(object_type(places_.type(home->first)), guest.type) == 1);
                return is_there && have_common_type(ended, ended_parts(guest.type));
            };
            std::copy_if(guests.begin(), guests.end(), std::back_inserter(found), leaves);
            guests.erase(std::remove_if(guests.begin(), guests.end(), leaves), guests.end());
            home = guests.empty() ? state_.guests.erase(home) : std::next(home);
        }
        return found;
    }

    // The owner at PLACE lives at HOME, an object of a different parameter (the guests).
    void add_guests(int home, int place) {
        std::vector<HeldOwner> moved;
        if (parameter_index(place) >= 0) {
            tree const type = object_type(places_.type(place));
            if (type != NULL_TREE) {
                moved = take_guests(place, ended_parts(type));
                moved.push_back(HeldOwner{place, type});
            }
        } else if (place != kNoPlace) {
            auto const held = state_.held.find(root_id(place));
            moved = held != state_.held.end() ? held->second : moved;
        }
        for (const HeldOwner& guest : moved) {
            if (parameter_index(guest.place) != parameter_index(home)) {
                state_.guests[home].push_back(guest);
            }
        }
    }

    // The owner at PLACE goes into the object of the caller at HOME.
    void note_home(int home, int place) {
        int const target = parameter_index(home);
        if (target < 0) {
            return;
        }
        add_guests(home, place);
        if (parameter_index(place) >= 0) {
            state_.given_on.insert(place);
        }
        for (int const index : owner_parameters(place)) {
            if (index != target) {
                homes_of(index).direct.insert(target);
            }
        }
        auto const sent = place != kNoPlace ? state_.sent.find(root_id(place)) : state_.sent.end();
        if (sent != state_.sent.end()) {
            for (const auto& [index, call] : sent->second) {
                if (index != target) {
                    homes_of(index).steps.emplace(target, call);
                }
            }
        }
    }

    // The one home that the callee gives the owner of its parameter at INDEX, among the homes
    // HOMES, when the walk knows it at once: std::exchange, or a function with a body that the
    // unit read before and that asks no further call.  kNoAnswer for each other callee, whose
    // answer the end of the unit gives.  Such an answer needs no form for each home.
    static constexpr int kNoAnswer = -3;
    static int one_home(tree callee, std::size_t index, const std::vector<int>& homes) {
        if (callee == NULL_TREE) {
            return kNoAnswer;
        }
        if (is_std_exchange(callee)) {
            return index == 0 ? kResultHome : 0;
        }
        Taking const taking = taking_of_parameter(callee, index, NULL_TREE);
        auto const effect = unit_effects.find(taking.key);
        if (read_functions.count(taking.callee) == 0 || effect == unit_effects.end()) {
            return kNoAnswer;
        }
        const Homes& given = effect->second.homes;
        bool const asks_more = !given.steps.empty()
                            || std::any_of(given.stays.begin(), given.stays.end(),
                                           [](const std::set<HomeCall>& exit) { return !exit.empty(); });
        int found = kNoAnswer;
        int count = 0;
        for (int const home : homes) {
            bool const is_left = given.is_taken && given.stays.empty() && given.direct.count(kResultHome) != 0;
            if (home == kOwnHome ? !is_left : given.direct.count(home) != 0) {
                found = home;
                ++count;
            }
        }
        return asks_more || count != 1 ? kNoAnswer : found;
    }

    // The callee of CALL gets the owner at PLACE, and it can give it to the object at HOME.
    void note_sent(int home, int place, const HomeCall& call) {
        if (home == kNoPlace) {
            return;
        }
        int const target = parameter_index(home);
        for (int const index : owner_parameters(place)) {
            if (target < 0) {
                state_.sent[root_id(home)].emplace(index, call);
            } else if (index != target) {
                homes_of(index).steps.emplace(target, call);
            }
        }
    }

    // The body ends here: the result has each owner that its object holds, and the object of
    // each parameter by a reference stays there or left it.  Complexity: linear in the
    // parameters and in the places that an owner left.
    void leave_homes() {
        tree const result = DECL_RESULT(function_);
        int const id = result != NULL_TREE ? static_cast<int>(DECL_UID(result)) : -1;
        auto const held = state_.held.find(id);
        for (std::size_t one = 0; held != state_.held.end() && one < held->second.size(); ++one) {
            homes_of(parameter_index(held->second[one].place)).direct.insert(kResultHome);
        }
        auto const sent = state_.sent.find(id);
        if (sent != state_.sent.end()) {
            for (const auto& [index, call] : sent->second) {
                homes_of(index).steps.emplace(kResultHome, call);
            }
        }
        int index = 0;
        for (tree parameter = DECL_ARGUMENTS(function_); parameter != NULL_TREE;
             parameter = DECL_CHAIN(parameter), ++index) {
            tree const type = TREE_TYPE(parameter);
            // The class of a closure is not complete in its own body, and its captures are known there.
            if (!is_indirect_type(type) || is_const_target(type)
                || !(has_end(TREE_TYPE(type)) || is_closure_type(TREE_TYPE(type)))) {
                continue;
            }
            int const whole = places_.dereference(places_.root(parameter));
            tree const given = result != NULL_TREE ? TREE_TYPE(result) : NULL_TREE;
            // Most paths take no owner out, and then the count of the owners tells nothing.
            bool const has_one =
                !state_.taken_out.empty() && given != NULL_TREE && count_owner_parts(TREE_TYPE(type), given) == 1;
            bool const is_taken = std::any_of(state_.taken_out.begin(), state_.taken_out.end(), [&](int taken) {
                return places_.holds(taken, whole)
                    || (has_one && places_.holds(whole, taken) && can_hold_object(given, places_.type(taken)));
            });
            Homes& exits = exits_[index];
            if (is_taken) {
                exits.is_taken = true;
            } else {
                auto const passed = state_.passed.find(whole);
                exits.stays.insert(passed != state_.passed.end() ? passed->second : std::set<HomeCall>{});
            }
        }
    }

    // The most questions of one loan.  An owner that goes through more calls has a home that the
    // walk does not know (fail open).
    static constexpr std::size_t kMostHomes = 8;
    // The most forms of one owner that a call with a question for a turn can make.  Past this number, the
    // loan asks no such question, and the call judges it as each other call does (the turn of a body).
    static constexpr std::size_t kMostTurnForms = 64;

    // The number of the split of the loan LOAN at the call in hand.  A loop comes to a call again
    // with a value that a new pass made at the site of LOAN.  When no name holds a form of the
    // split of the pass before, the value gets a split of its own, with none of the old ends.
    int split_of(int loan) {
        if (loans_[loan].split >= 0) {
            return loans_[loan].split;
        }
        auto const [known, is_new] = splits_.emplace(std::make_pair(loan, location_), split_count_);
        bool is_held = false;
        for (const auto& [local, loans] : state_.loans) {
            is_held =
                is_held || (!is_new && std::any_of(loans.begin(), loans.end(), [&, split = known->second](int one) {
                    return loans_[one].split == split;
                }));
        }
        if (is_new || !is_held) {
            known->second = split_count_++;
        }
        return known->second;
    }

    // The form of the loan LOAN at PLACE, the home that CALL gives the owner of the loan.  The
    // forms of one split SPLIT with the same questions at one place are one loan, with the ends of
    // each, because the judgment reads them as one home.  Else each call in a row would double
    // the forms, one for each history of ends.
    Loan loan_at_home(int loan, int split, int place, const HomeCall& call) {
        Loan made = loans_[loan];
        made.split = split;
        auto const asked =
            std::count_if(made.homes.begin(), made.homes.end(), [](const HomeCall& known) { return !known.is_turn; });
        bool const is_known =
            call.is_turn || made.homes.count(call) != 0 || static_cast<std::size_t>(asked) < kMostHomes;
        made.place = is_known ? place : kNoPlace;
        if (is_known) {
            made.homes.insert(call);
        }
        return made;
    }

    // The local ROOT gets the owner at PLACE by a move.  An object behind a pointer
    // is no local: the storage that the pointer names keeps the owner, and no end
    // of the frame ends it.
    void hold_owner(int root, int place, tree type) {
        if (root != kNoPlace && places_.has_dereference(root)) {
            note_home(root, place);
            if (parameter_index(place) >= 0) {
                state_.taken_out.insert(place);
            } else {
                state_.held.erase(root_id(place));
            }
            return;
        }
        if (root == kNoPlace || parameter_index(place) < 0) {
            move_held(place, root);
            return;
        }
        if (parameter_index(root) >= 0) {
            return;
        }
        state_.taken_out.insert(place);
        std::vector<HeldOwner> moved = take_guests(place, ended_parts(type));
        moved.push_back(HeldOwner{place, type});
        add_owners(state_.held[root_id(root)], moved);
    }

    // Adds each owner of ADDED that KNOWN does not have.
    static void add_owners(std::vector<HeldOwner>& known, const std::vector<HeldOwner>& added) {
        for (const HeldOwner& owner : added) {
            bool const is_known =
                std::any_of(known.begin(), known.end(), [&](const HeldOwner& one) { return one.place == owner.place; });
            if (!is_known) {
                known.push_back(owner);
            }
        }
    }

    int root_id(int place) const { return static_cast<int>(DECL_UID(places_.root_decl(place))); }

    // The owners of the caller in the local of FROM go to the local of TO.
    void move_held(int from, int to) {
        if (from == kNoPlace || to == kNoPlace || root_id(from) == root_id(to)) {
            return;
        }
        auto const sent = state_.sent.find(root_id(from));
        if (sent != state_.sent.end()) {
            std::set<std::pair<int, HomeCall>> const calls = sent->second;
            state_.sent.erase(sent);
            state_.sent[root_id(to)].insert(calls.begin(), calls.end());
        }
        auto found = state_.held.find(root_id(from));
        if (found == state_.held.end()) {
            return;
        }
        std::vector<HeldOwner> const moved = found->second;
        state_.held.erase(found);
        for (const HeldOwner& held : moved) {
            hold_owner(to, held.place, held.type);
        }
    }

    // True when the local of SOURCE holds the owner that PLACE had, so a move of the
    // local to PLACE gives it back.
    bool takes_back(int source, int place) {
        if (source == kNoPlace) {
            return false;
        }
        tree decl = places_.root_decl(source);
        // A name of a structured binding names a part of its hidden object.
        if (VAR_P(decl) && DECL_DECOMPOSITION_P(decl) && !DECL_DECOMP_IS_BASE(decl)
            && DECL_DECOMP_BASE(decl) != NULL_TREE) {
            decl = DECL_DECOMP_BASE(decl);
        }
        auto found = state_.held.find(static_cast<int>(DECL_UID(decl)));
        if (found == state_.held.end()) {
            return false;
        }
        auto& held = found->second;
        auto const back =
            std::find_if(held.begin(), held.end(), [&](const HeldOwner& one) { return one.place == place; });
        if (back == held.end()) {
            return false;
        }
        held.erase(back);
        state_.taken_out.erase(place);
        return true;
    }

    // True when LOCAL is the result, and it holds an owner that came out of OWNER.
    bool is_given_back(int local, const HeldOwner& owner) const {
        tree result = DECL_RESULT(function_);
        return result != NULL_TREE && local == static_cast<int>(DECL_UID(result))
            && can_hold_owner(TREE_TYPE(result), ended_parts(owner.type));
    }

    // The classes with an end of which a part stays in the object at WHOLE, a parameter by value,
    // after the moves of each path.  A part behind a pointer is no part of the object.  A second
    // name of one part, as its member and its index, does not count again.  Complexity: the parts
    // of the class, plus the square of the moved ones.
    TypeSet left_parts(int whole, tree type) const {
        std::map<unsigned, std::uint64_t> counts = count_ended_parts(type);
        std::vector<int> gone;
        for (int const taken : state_.taken_out) {
            bool const is_known = std::any_of(gone.begin(), gone.end(), [&](int known) {
                return places_.holds(known, taken) || places_.holds(taken, known);
            });
            if (taken == whole || !places_.holds(whole, taken) || places_.has_dereference(taken) || is_known) {
                continue;
            }
            gone.push_back(taken);
            for (const auto& [part, count] : count_ended_parts(places_.type(taken))) {
                auto const stays = counts.find(part);
                if (stays != counts.end()) {
                    stays->second -= std::min(stays->second, count);
                }
            }
        }
        TypeSet left;
        for (const auto& [part, count] : counts) {
            if (count != 0) {
                left.push_back(part);
            }
        }
        return left;
    }

    // The body ends here: each owner of the caller that a local still holds, and
    // each parameter by value that the path did not move away, ends with it.
    void leave() {
        leave_moved();
        leave_homes();
        tree result = TREE_TYPE(TREE_TYPE(function_));
        for (const auto& [local, held] : state_.held) {
            for (const HeldOwner& owner : held) {
                if (!can_hold_object(result, owner.type) && !is_given_back(local, owner)) {
                    note_dropped(owner.place, owner.type);
                }
            }
        }
        for (tree parameter = DECL_ARGUMENTS(function_); parameter != NULL_TREE; parameter = DECL_CHAIN(parameter)) {
            if (!is_indirect_type(TREE_TYPE(parameter)) && has_end(TREE_TYPE(parameter))
                && state_.moved.count(static_cast<int>(DECL_UID(parameter))) == 0) {
                // A class with a destructor ends whole.  One with no destructor ends only the rights that
                // no path moved out of it (the right to write).
                tree const type = TREE_TYPE(parameter);
                int const whole = places_.root(parameter);
                note_ended(whole, has_own_end(type) ? ended_parts(type) : left_parts(whole, type));
                note_left_parts(whole, type, 0);
            }
        }
    }

    // Each member of the object at PLACE, a part of a parameter by value, ends with the parameter when no path took
    // its owner out or gave it on, and a path did that with a different part.  Then the caller knows which one of two
    // owners of one class the result has.  Complexity: the members of the class to the depth kMemberDepth, times the
    // parts that left the object.
    void note_left_parts(int place, tree type, std::size_t depth) {
        type = element_class(type);
        auto const has_gone = [&](auto is_there) {
            return std::any_of(state_.taken_out.begin(), state_.taken_out.end(), is_there)
                || std::any_of(state_.given_on.begin(), state_.given_on.end(), is_there);
        };
        auto const is_taken_below = [&](int at) {
            return has_gone([&](int gone) { return gone != at && places_.holds(at, gone); });
        };
        if (type == NULL_TREE || !CLASS_TYPE_P(type) || !COMPLETE_TYPE_P(type) || depth > kMemberDepth
            || !is_taken_below(place)) {
            return;
        }
        for (tree field = TYPE_FIELDS(type); field != NULL_TREE; field = DECL_CHAIN(field)) {
            if (TREE_CODE(field) != FIELD_DECL || !CLASS_TYPE_P(TREE_TYPE(field))
                || ended_parts(TREE_TYPE(field)).empty()) {
                continue;
            }
            int const member = places_.field(place, field);
            if (is_taken_below(member)) {
                note_left_parts(member, TREE_TYPE(field), depth + 1);
            } else if (!has_gone([&](int gone) { return places_.overlaps(gone, member); })) {
                note_left_part(member);
            }
        }
    }

    // ── The ends ──

    // The index of END, which is new or the one of an equal end.  One event asks for each loan of an object, so
    // the search reads only the ends of the same kind at the same location and place.
    int add_end(End end) {
        std::vector<int>& same_event = ends_of_event_[std::make_tuple(end.kind, end.location, end.place)];
        for (int const index : same_event) {
            const End& known = ends_[index];
            if (known.callee == end.callee && known.is_own_bytes == end.is_own_bytes
                && known.is_body_only == end.is_body_only && known.alias == end.alias && known.types == end.types
                && known.elements == end.elements && known.part == end.part && !(known.taking < end.taking)
                && !(end.taking < known.taking)) {
                return index;
            }
        }
        int const index = static_cast<int>(ends_.size());
        same_event.push_back(index);
        ends_.push_back(std::move(end));
        return index;
    }

    End make_end(EndKind kind, int place) const {
        End end;
        end.kind = kind;
        end.location = location_;
        end.place = place;
        return end;
    }

    void end_loan(int loan, const End& end) { add_index(state_.ended[loan], add_end(end)); }

    // The last object behind a pointer or a reference on the way to PLACE, or kNoPlace.
    int pointee_on_path(int place) const {
        while (place != kNoPlace && places_.kind(place) != StepKind::dereference) {
            place = places_.parent(place);
        }
        return place;
    }

    // The class of the object at PLACE with no const, or null.
    tree class_at(int place) const {
        tree const object = place != kNoPlace ? element_class(places_.type(place)) : NULL_TREE;
        return object != NULL_TREE ? TYPE_MAIN_VARIANT(object) : NULL_TREE;
    }

    // The fields from an object of the class WHOLE to each part of the class PART, at
    // most kMemberDepth of them, and no field for one class.  The walk keeps the answer
    // for each pair of classes.  Complexity: the fields of WHOLE to that depth, one
    // time for each pair.
    const std::vector<std::vector<tree>>& part_chains(tree whole, tree part) {
        auto [found, is_new] = part_chains_.try_emplace(std::make_pair(TYPE_UID(whole), TYPE_UID(part)));
        if (is_new) {
            std::vector<tree> chain;
            add_part_chains(whole, part, chain, found->second);
        }
        return found->second;
    }

    static void add_part_chains(tree whole, tree part, std::vector<tree>& chain, std::vector<std::vector<tree>>& out) {
        if (TYPE_MAIN_VARIANT(whole) == part) {
            out.push_back(chain);
            return;
        }
        for (tree field = TYPE_FIELDS(whole); field != NULL_TREE && chain.size() < kMemberDepth;
             field = DECL_CHAIN(field)) {
            tree const held = TREE_CODE(field) == FIELD_DECL ? TREE_TYPE(field) : NULL_TREE;
            if (held != NULL_TREE && CLASS_TYPE_P(held) && COMPLETE_TYPE_P(held)) {
                chain.push_back(field);
                add_part_chains(held, part, chain, out);
                chain.pop_back();
            }
        }
    }

    // The part of the object at PLACE at the end of CHAIN.  PATH gets its fields: a base
    // is no step of a place.
    int part_at(int place, const std::vector<tree>& chain, FieldPath& path) {
        for (tree field : chain) {
            int const part = places_.field(place, field);
            if (part != place) {
                path.push_back(DECL_UID(field));
            }
            place = part;
        }
        return place;
    }

    // The loan LOAN borrows from an object behind a parameter, and END ends an object
    // behind the parameter WRITER.  The two objects can be one object when their classes
    // are one class, or when one class holds the other one as a part.  A caller that
    // gives that object to the two parameters ends the loan, so the loan gets the end
    // with the two parameters and the fields to the part.
    void end_alias_loan(int loan, int writer, int place, const End& end, tree type) {
        int const reader = holder_parameter(loans_[loan].place);
        if (reader < 0 || reader == writer) {
            return;
        }
        int const ended = pointee_on_path(place);
        int const lent = pointee_on_path(loans_[loan].place);
        tree const ended_class = class_at(ended);
        tree const lent_class = class_at(lent);
        if (ended_class == NULL_TREE || lent_class == NULL_TREE || !holds_replaceable_owner(ended_class)
            || !holds_replaceable_owner(lent_class)) {
            return;
        }
        for (const std::vector<tree>& chain : part_chains(ended_class, lent_class)) {
            AliasPair pair{DECL_UID(function_), writer, reader, {}, {}};
            Loan same = loans_[loan];
            same.place = places_.rebase(same.place, lent, part_at(ended, chain, pair.writer_path));
            end_same_loan(loan, same, place, end, type, pair);
        }
        if (ended_class == lent_class) {
            return;
        }
        for (const std::vector<tree>& chain : part_chains(lent_class, ended_class)) {
            AliasPair pair{DECL_UID(function_), writer, reader, {}, {}};
            int const same_place = places_.rebase(place, ended, part_at(lent, chain, pair.reader_path));
            end_same_loan(loan, loans_[loan], same_place, end, type, pair);
        }
    }

    // Gives the loan LOAN the end END for PAIR when END at PLACE ends SAME, which is the
    // loan as the two parameters name it for one object.
    void end_same_loan(int loan, const Loan& same, int place, const End& end, tree type, const AliasPair& pair) {
        if (!places_.overlaps(same.place, place)) {
            return;
        }
        End made = end;
        if (ends_loan(same, place, made, type)) {
            made.alias = pair;
            end_loan(loan, made);
        }
    }

    std::map<std::pair<unsigned, unsigned>, std::vector<std::vector<tree>>> part_chains_;

    // Ends each loan that END of the object at PLACE ends (the ends).  TYPE is the
    // type of that object. The loans of the local THROUGH stay, because the event
    // writes through them.  RESULT is the type of the result that can get an owner
    // inside the object, or null.
    void end_loans(int place, const End& end, tree type, tree through, tree result = NULL_TREE) {
        if (!state_.is_reachable || place == kNoPlace) {
            return;
        }
        std::vector<int> kept;
        if (through != NULL_TREE) {
            auto found = state_.loans.find(static_cast<int>(DECL_UID(through)));
            if (found != state_.loans.end()) {
                kept = found->second;
            }
        }
        int const writer = holder_parameter(place);
        for (std::size_t index = 0; index < loans_.size(); ++index) {
            int const loan = static_cast<int>(index);
            if (writer >= 0) {
                end_alias_loan(loan, writer, place, end, type);
            }
            if (!places_.overlaps(loans_[index].place, place)
                || std::find(kept.begin(), kept.end(), loan) != kept.end()) {
                continue;
            }
            End made = end;
            made.taking.is_inner = is_inner_loan(loans_[index], result);
            if (ends_loan(loans_[index], place, made, type)) {
                end_loan(loan, made);
            }
        }
    }

    // True when END of the object at PLACE ends LOAN.  It gives a call the classes
    // that its body must end.
    bool ends_loan(const Loan& loan, int place, End& end, tree type) {
        switch (end.kind) {
            case EndKind::scope:
                // The object behind a pointer does not end with the pointer.
                return places_.holds(place, loan.place) && !has_dereference_below(loan.place, place);
            case EndKind::assignment:
            case EndKind::move:
            case EndKind::number: {
                if (have_common_type(loan.route, ended_parts(type))
                    || (places_.holds(place, loan.place) && have_common_type(loan.targets, ended_cells(type)))) {
                    return true;
                }
                // An assignment of the object itself writes its bytes in place, as a
                // consume does (ends_own_borrow).  An assignment of an element through
                // a door of a borrow names the whole object as its place, and it is
                // no such assignment.
                tree const assigned = element_class(type);
                bool const is_own = end.kind == EndKind::assignment && assigned != NULL_TREE
                                 && assigned == element_class(places_.type(place)) && places_.holds(place, loan.place)
                                 && ends_own_borrow(place, loan, MoveKind::consume);
                end.is_own_bytes = is_own;
                return is_own;
            }
            case EndKind::call:
                // The result carries the last element, with each loan whose owner it can hold, and each other
                // element stays (the counted lists).
                if (end.is_counted && loan.position != 0
                    && (loan.position != end.leaving || is_inner_loan(loan, end.carrier))) {
                    return false;
                }
                end.types = loan.route;
                add_types(end.types, loan.targets);
                // A call through a reference does not end the object itself, and a base
                // class is the object itself.
                if (type != NULL_TREE && loan.place == place && !is_rvalue_end_) {
                    for (unsigned const id : object_classes(element_class(type))) {
                        if (!std::binary_search(loan.route.begin(), loan.route.end(), id)) {
                            end.types.erase(std::remove(end.types.begin(), end.types.end(), id), end.types.end());
                        }
                    }
                }
                end.elements = borrows_elements(place, loan) ? loan.types : TypeSet{};
                end.part = places_.holds(place, loan.place) ? field_path(place, loan.place) : std::vector<unsigned>{};
                return !end.types.empty() || !end.elements.empty();
            case EndKind::displace:
                // A View of the bytes of the container meets each element.  A View of a
                // text beside the container in one object meets only a text.
                return borrows_elements(place, loan)
                    && (places_.holds(place, loan.place) ? can_name_one_object(loan.types, end.elements)
                                                         : have_common_type(loan.types, end.elements));
        }
        return false;
    }

    // ── The displaced elements ──

    // True when LOAN is a borrow of elements that the object at PLACE can hold in its own
    // bytes: a View or a Ref that a door gave, of a part of that object or of an object
    // that holds it.  A Ref of the whole object reads its new state, so it is no such
    // borrow (ends_own_borrow).
    bool borrows_elements(int place, const Loan& loan) const {
        int const holder = places_.holds(place, loan.place) ? place : loan.place;
        return loan.place != kNoPlace && !loan.types.empty() && places_.holds(holder, place)
            && ends_own_borrow(holder, loan, MoveKind::consume);
    }

    // ── The counted lists ──

    // True when a member of the class TYPE adds a last element (is_adds_last_door).  Complexity: linear in the
    // members, one time for each class.
    static bool has_adds_last_door(tree type) {
        static std::unordered_map<unsigned, bool> answers;
        auto const [answer, is_new] = answers.emplace(TYPE_UID(type), false);
        for (tree member = is_new ? TYPE_FIELDS(type) : NULL_TREE; member != NULL_TREE; member = DECL_CHAIN(member)) {
            answer->second = answer->second || (TREE_CODE(member) == FUNCTION_DECL && is_adds_last_door(member));
        }
        return answer->second;
    }

    // The maximum of a list that keeps its elements in its own bytes, as a FixedList: the one integral argument
    // of its template.  0 for each other type, and for a list whose elements have no end: the front end writes
    // the assignment of such a list as a plain store, which names no address of it.
    static int most_elements(tree type) {
        if (!CLASS_TYPE_P(type) || !CLASSTYPE_TEMPLATE_INFO(type) || !has_end(type)
            || !has_adds_last_door(TYPE_MAIN_VARIANT(type))) {
            return 0;
        }
        tree const arguments = INNERMOST_TEMPLATE_ARGS(CLASSTYPE_TI_ARGS(type));
        int most = 0;
        for (int index = 0; index < TREE_VEC_LENGTH(arguments); ++index) {
            tree const argument = TREE_VEC_ELT(arguments, index);
            if (TREE_CODE(argument) != INTEGER_CST) {
                continue;
            }
            if (most != 0 || !tree_fits_shwi_p(argument) || tree_to_shwi(argument) <= 0
                || tree_to_shwi(argument) > INT_MAX) {
                return 0;
            }
            most = static_cast<int>(tree_to_shwi(argument));
        }
        return most;
    }

    // The local DECL starts here.  A list whose bytes are all zero has no element.
    void start_count(tree decl) {
        tree const value = DECL_INITIAL(decl) != NULL_TREE ? strip_value(DECL_INITIAL(decl)) : NULL_TREE;
        int const id = static_cast<int>(DECL_UID(decl));
        if (value != NULL_TREE && TREE_CODE(value) == CONSTRUCTOR && initializer_zerop(value)
            && most_elements(TREE_TYPE(decl)) != 0) {
            state_.counts[id] = 0;
        } else {
            state_.counts.erase(id);
        }
    }

    // The count of the elements of the list at PLACE, or -1 when the walk does not know it.  The list is a whole
    // local, and its address goes only to the doors that the walk counts and to calls that only read it.
    int count_at(int place) {
        tree const decl = place != kNoPlace && places_.depth(place) == 0 ? places_.root_decl(place) : NULL_TREE;
        auto const count = decl != NULL_TREE && VAR_P(decl) ? state_.counts.find(static_cast<int>(DECL_UID(decl)))
                                                            : state_.counts.end();
        if (count == state_.counts.end()) {
            return -1;
        }
        find_second_names();
        return uncounted_.count(DECL_UID(decl)) == 0 ? count->second : -1;
    }

    // The local whose address the call NODE gives to a door that the walk counts, or null (is_counting_door).
    static tree counted_by(tree node) {
        bool const is_call = TREE_CODE(node) == CALL_EXPR || TREE_CODE(node) == AGGR_INIT_EXPR;
        tree const given = is_call && argument_count(node) > 0 ? strip_value(argument_at(node, 0)) : NULL_TREE;
        bool const is_counted = given != NULL_TREE && TREE_CODE(given) == ADDR_EXPR && VAR_P(TREE_OPERAND(given, 0))
                             && is_counting_door(cp_get_callee_fndecl_nofold(node));
        return is_counted ? TREE_OPERAND(given, 0) : NULL_TREE;
    }

    // The callback of cp_walk_tree that adds the local of each door of a list to the set at DATA.
    static tree add_counted(tree* slot, int* walk_subtrees, void* data) {
        if (TYPE_P(*slot)) {
            *walk_subtrees = 0;
        } else if (tree const list = counted_by(*slot)) {
            static_cast<std::set<int>*>(data)->insert(static_cast<int>(DECL_UID(list)));
        }
        return NULL_TREE;
    }

    // The language does not order the operands OPERANDS of one call or of one operator.  When two of them give
    // one list to a door, the walk does not know which door runs first, so it does not know the count before the
    // two doors either.  Complexity: linear in the nodes of the operands while the path knows a count.
    void forget_unordered(const std::vector<tree>& operands) {
        std::set<int> seen;
        for (std::size_t index = 0; index < operands.size() && !state_.counts.empty(); ++index) {
            tree operand = operands[index];
            std::set<int> lists;
            static_cast<void>(cp_walk_tree_without_duplicates(&operand, add_counted, &lists));
            for (int const list : lists) {
                if (!seen.insert(list).second) {
                    state_.counts.erase(list);
                }
            }
        }
    }

    // The position that the call of CALLEE gives its argument in the list of the first argument.  kFullList when
    // the list is full, and 0 when it has no known count.
    static constexpr int kFullList = -1;
    int position_of_new(tree callee, const std::vector<Argument>& arguments) {
        if (!is_adds_last_door(callee) || arguments.empty() || arguments[0].places.size() != 1) {
            return 0;
        }
        int const place = arguments[0].places[0];
        int const count = count_at(place);
        return count < 0 ? 0 : count < most_elements(places_.type(place)) ? count + 1 : kFullList;
    }

    // The position of the element that the call of CALLEE takes out of the list at PLACE, or 0 when the list is
    // empty or has no known count.
    int position_of_last(tree callee, int place) {
        return is_takes_last_door(callee) ? std::max(count_at(place), 0) : 0;
    }

    // True when the walk knows which elements with a position the call of CALLEE takes out of the list at PLACE:
    // none for a door that only adds one, and the last one for a take from a list with a known count.
    bool knows_which_leaves(tree callee, int place) {
        return is_adds_last_door(callee) || position_of_last(callee, place) != 0;
    }

    // True when a name holds a loan of the element at POSITION of the list at PLACE.  Complexity: linear in the
    // loans of the locals.
    bool has_loan_at(int place, int position) const {
        for (const auto& [local, loans] : state_.loans) {
            for (int const loan : loans) {
                if (position > 0 && loans_[loan].position == position && places_.holds(place, loans_[loan].place)) {
                    return true;
                }
            }
        }
        return false;
    }

    // The call of CALLEE changed the count of the list LIST.  Complexity: linear in the loans of the locals.
    void change_count(tree callee, const Argument& list) {
        bool const is_emptied = is_empties_holder_door(callee);
        bool const is_added = is_adds_last_door(callee);
        if (!is_emptied && !is_added && !is_takes_last_door(callee)) {
            return;
        }
        for (int const place : list.places) {
            tree const decl = places_.depth(place) == 0 ? places_.root_decl(place) : NULL_TREE;
            int const most = decl != NULL_TREE && VAR_P(decl) ? most_elements(TREE_TYPE(decl)) : 0;
            if (most == 0) {
                continue;
            }
            int const id = static_cast<int>(DECL_UID(decl));
            int const count = count_at(place);
            // The result of a take can have no place.  Then the last element keeps its loans in the list.
            bool const is_left = !is_emptied && !is_added && has_loan_at(place, count);
            if (list.places.size() != 1 || is_left || (count < 0 && !is_emptied)) {
                state_.counts.erase(id);
            } else {
                state_.counts[id] = is_emptied ? 0 : is_added ? std::min(count + 1, most) : std::max(count - 1, 0);
            }
        }
    }

    // The member CALLEE ends an element of the container OBJECT or moves one to a
    // different place (is_displacing_door).  So each borrow of an element of it ends.  A
    // container of the caller gives the effect of this body the types of the elements.
    void note_displaced(tree callee, const Argument& object) {
        TypeSet const elements = element_types(object.held);
        for (int place : object.places) {
            End end = make_end(EndKind::displace, place);
            end.callee = callee;
            end.elements = elements;
            end_loans(place, end, object.held, object.through);
            visit_effects(place, [&](Effect& effect) {
                add_types(effect.all.displaced, elements);
                add_types(effect.inner.displaced, elements);
            });
        }
    }

    bool has_dereference_below(int place, int from) const {
        for (int step = place; step != kNoPlace && step != from; step = places_.parent(step)) {
            if (places_.kind(step) == StepKind::dereference) {
                return true;
            }
        }
        return false;
    }

    // True when an owner inside the object of LOAN has its targets, and a value of
    // RESULT can hold that owner.  A null RESULT holds none.
    static bool is_inner_loan(const Loan& loan, tree result) {
        return result != NULL_TREE && !loan.is_erased && can_hold_owner(result, loan.route)
            && can_hold_each_owner(result, loan.direct);
    }

    // True when LOAN, with no owner of the moved object in its route, names the own
    // bytes of the object at FROM: no dereference step leads from FROM to its place,
    // and its types are none or meet the types in the bytes of its place.  So a Ref
    // of the object, a View of an inline FixedArray member and a Ref of a member name
    // them.  A View of a run that a pointer member names, as an arena run, meets no
    // such type.  A place of no known type, and bytes with a run of one-byte elements,
    // which can hold an object of each type, name them (fail closed).  A borrow of an
    // erased type, as a void pointer, meets other bytes only through such a run.
    // The object behind an owner is in no bytes of the owner, but with ENTERS_OWNERS the
    // walk goes on to it.
    bool names_own_bytes(int from, const Loan& loan, bool enters_owners = false) const {
        for (int place = loan.place; place != from; place = places_.parent(place)) {
            if (place == kNoPlace || places_.kind(place) == StepKind::dereference
                || (!enters_owners && places_.owner_route(place) != nullptr)) {
                return false;
            }
        }
        tree const type = places_.type(loan.place);
        if (loan.types.empty() || type == NULL_TREE) {
            return true;
        }
        const TypeSet& own = inline_types(type);
        bool const holds_byte_run = std::binary_search(own.begin(), own.end(), ~0U);
        return holds_byte_run || have_common_type(loan.types, own);
    }

    // True when LOAN names the object at FROM itself, and not only a part of it: its
    // place is FROM, and its types are none or hold the class of that object.
    bool names_whole_object(int from, const Loan& loan) const {
        if (loan.place != from) {
            return false;
        }
        if (loan.types.empty()) {
            return true;
        }
        tree const object = element_class(places_.type(from));
        return object != NULL_TREE
            && std::binary_search(loan.types.begin(), loan.types.end(), static_cast<unsigned>(TYPE_UID(object)));
    }

    // True when the event MOVE of the object at FROM ends LOAN, a borrow of its own
    // bytes (the transfer).  Only a borrow class that a door gave is a loan of the
    // bytes: an address and a reference name the object, and the rule
    // use-after-move judges a use of a moved object by a name.  A whole move leaves
    // a moved-from object, so it ends each such borrow.  A consume and an assignment
    // leave a usable object in place, so a borrow of the whole object reads its new
    // state, and only a borrow of a part, as a View with the count of the old
    // elements, ends.
    // With ENTERS_OWNERS, a borrow of the object behind an owner in FROM counts too.
    bool ends_own_borrow(int from, const Loan& loan, MoveKind move, bool enters_owners = false) const {
        if (move == MoveKind::none || loan.source != LoanSource::call || !loan.is_class_borrow
            || !names_own_bytes(from, loan, enters_owners)) {
            return false;
        }
        return move == MoveKind::whole || !names_whole_object(from, loan);
    }

    // One flag for each loan: true when a name holds it on this path.  Complexity: linear in the loans of the
    // body and of the names.
    std::vector<bool> held_loans() {
        std::vector<bool> held(loans_.size(), false);
        for (const auto& [local, loans] : state_.loans) {
            is_past_bound_ = is_past_bound_ || loans.size() > kMostLoansOfName + room_of_chains();
            for (int const loan : loans) {
                held[static_cast<std::size_t>(loan)] = true;
            }
        }
        return held;
    }

    static tree object_type(tree type) { return is_indirect_type(type) ? TREE_TYPE(type) : type; }

    // The object of the class OBJECT goes to HOME.  An owner in the class of HOME that keeps it behind a
    // pointer, as a Box does, comes on the way of the loan MADE, so the end of that owner ends the loan.
    void add_keepers(Loan& made, int home, tree object) const {
        tree const keeper = home != kNoPlace ? element_class(places_.type(home)) : NULL_TREE;
        if (keeper == NULL_TREE || object == NULL_TREE || !CLASS_TYPE_P(keeper) || keeper == object) {
            return;
        }
        for (const OwnerClass& owner : owner_classes(keeper)) {
            if (has_type(*owner.own_behind, TYPE_UID(object))) {
                add_types(made.route, TypeSet{owner.id});
            }
        }
    }

    // The loan LOAN of the object of the class OBJECT at FROM, or of a part of it, when an owner leaves that object
    // or the object leaves FROM.  Then an owner around FROM, as the Box that kept the object behind its pointer, is
    // no more on the way of the loan, because its end does not end what the object owns.  An owner that the object
    // itself can hold stays on the way, and a loan whose place only matches FROM keeps its way (fail closed).
    // Complexity: the owners of each class around FROM, times the length of the way.
    Loan loan_without_keepers(int loan, int from, tree object) const {
        Loan made = loans_[loan];
        if (object == NULL_TREE || !CLASS_TYPE_P(object) || places_.ancestor(made.place, places_.depth(from)) != from) {
            return made;
        }
        const TypeSet& held = held_types(object, OutsideRuns::read, PartsOfBorrow::enter);
        if (has_type(held, ~0U)) {
            return made;
        }
        for (int around = places_.parent(from); around != kNoPlace; around = places_.parent(around)) {
            tree const keeper = places_.type(around);
            if (keeper == NULL_TREE || is_indirect_type(keeper)) {
                continue;
            }
            for (const OwnerClass& owner : owner_classes(keeper)) {
                if (has_type(held, owner.id)) {
                    continue;
                }
                for (TypeSet* const owners : {&made.route, &made.direct}) {
                    owners->erase(std::remove(owners->begin(), owners->end(), owner.id), owners->end());
                }
            }
        }
        return made;
    }

    // The place that an object of the class OBJECT gets in HOME: the one object that an owner such as a Box has
    // behind its operator* (kOwnedIndex), or HOME itself.  So a move out through that operator finds the loan.
    int place_in(int home, tree object) {
        tree const keeper = home != kNoPlace ? element_class(places_.type(home)) : NULL_TREE;
        if (keeper == NULL_TREE || object == NULL_TREE || !CLASS_TYPE_P(keeper) || keeper == object) {
            return home;
        }
        for (ovl_iterator door(get_class_binding_direct(keeper, ovl_op_identifier(false, INDIRECT_REF))); door;
             ++door) {
            if (is_owned_object_door(*door) && element_class(TREE_TYPE(TREE_TYPE(TREE_TYPE(*door)))) == object) {
                return places_.part(home, kOwnedIndex, object);
            }
        }
        return home;
    }

    // The loans of FROM go to TO with the owner that the route names (the
    // transfer).  A move ends a loan of a part of the moved object.  A move of an
    // object of a class that states linear{} leaves it spent, so it also ends a loan
    // of its own bytes (names_own_bytes): the object itself, as the Ref that to()
    // gives, and a member or an inline array in it.  A class that only holds a
    // linear value, and a sum such as an Option, stay usable after the move of the
    // payload (states_linear of linear.cpp).
    // With RESULT, only an owner inside the object goes into the value of RESULT at TO.
    // A loan whose place only matches FROM, as a part matches a member of the same
    // object, can name a different object (the parts).  So the local keeps that loan
    // on its place, and it holds the loan at TO beside it (fail closed).
    // A loan that no name holds gives no use, so it gets no copy at TO.  Without this, a View that takes
    // turns between two owners in a loop would copy each older loan again at each turn.
    // The right to write a run is no storage, so its loans stay on the place that the right leaves for no
    // known place: the run ends with that place at the latest (the right to write).
    // With HOMES, the callee gives the owner one of these homes in place of TO, and each loan gets
    // a form at each home (the homes of an owner).  IS_CARRIED tells the same of TO alone, and POSITION is the
    // position of the owner in the list at TO, or 0 (the counted lists).
    void transfer_loans(int from, int to, tree type, tree result = NULL_TREE, MoveKind move = MoveKind::none,
                        const std::vector<std::pair<int, HomeCall>>& homes = {}, bool is_carried = false,
                        int position = 0) {
        if (!state_.is_reachable || from == kNoPlace) {
            return;
        }
        const TypeSet& parts = ended_parts(type);
        tree object = element_class(type);
        unsigned const object_id = object != NULL_TREE ? TYPE_UID(object) : 0U;
        // The moved value is the object at FROM itself, and not a payload that a
        // consume moves out of it.
        tree const moved_class = element_class(places_.type(from));
        bool const is_moved_object = object != NULL_TREE && CLASS_TYPE_P(object) && moved_class == object;
        bool const is_linear_object = is_moved_object && states_linear(object);
        std::map<int, std::vector<int>> moved;
        std::map<int, std::vector<int>> matched;
        std::size_t const count = loans_.size();
        std::vector<bool> const is_held = held_loans();
        std::set<int> fresh;
        bool const has_no_home = to == kNoPlace && result == NULL_TREE;
        bool const stays_here = has_no_home && holds_write_right(object);
        TypeSet const rights = has_no_home ? right_owners_in(object) : TypeSet{};
        // A door gives a part by its index, and a loan can stand at a field.  A door of a named object matches
        // each field, and a loan of the whole object stays there (fail closed).  The hidden object of a binding
        // has no other name: when it has one such owner, the part is that field, and else a name of the binding
        // tells no field (fail open).
        bool const is_bound_part = places_.is_door_part(from) && VAR_P(places_.root_decl(from))
                                && DECL_DECOMPOSITION_P(places_.root_decl(from));
        bool const is_sole =
            is_bound_part && count_owner_parts(object_type(places_.type(places_.parent(from))), type) == 1;
        for (std::size_t index = 0; index < count; ++index) {
            int const loan = static_cast<int>(index);
            // A part leaves the hidden object of a binding, which holds the owner somewhere.
            bool const is_around = is_bound_part && !places_.holds(from, loans_[index].place)
                                && places_.holds(loans_[index].place, from)
                                && have_common_type(loans_[index].route, parts);
            if (!places_.holds(from, loans_[index].place) && !is_around) {
                continue;
            }
            bool const is_exact = places_.ancestor(loans_[index].place, places_.depth(from)) == from;
            bool const is_open = !is_exact && !is_sole && is_bound_part;
            auto const place_at = [&](int home) {
                return home == kNoPlace || is_open ? kNoPlace
                     : is_around                   ? home
                                                   : places_.rebase(loans_[index].place, from, home);
            };
            if (!have_common_type(loans_[index].route, parts)) {
                bool names_part = false;
                for (unsigned target : loans_[index].targets) {
                    names_part =
                        names_part || (target != object_id && std::binary_search(parts.begin(), parts.end(), target));
                }
                if (names_part || (is_linear_object && names_own_bytes(from, loans_[index]))) {
                    end_loan(loan, make_end(EndKind::move, from));
                } else if (is_moved_object && ends_own_borrow(from, loans_[index], move)) {
                    End end = make_end(EndKind::move, from);
                    end.is_own_bytes = true;
                    end_loan(loan, end);
                }
                continue;
            }
            if (!is_held[index] || stays_here || have_common_type(loans_[index].route, rights)) {
                continue;
            }
            bool const is_on_path = is_exact || is_sole || is_open;
            std::vector<int>& forms = (is_on_path ? moved : matched)[loan];
            int const split = homes.empty() ? -1 : split_of(loan);
            Loan const leaving = loan_without_keepers(loan, from, object);
            for (const auto& [home, call] : homes) {
                Loan at_home = loan_at_home(loan, split, place_at(place_in(home, object)), call);
                at_home.is_moved = true;
                at_home.is_carried = true;
                at_home.position = 0;
                at_home.route = leaving.route;
                at_home.direct = leaving.direct;
                add_keepers(at_home, home, object);
                forms.push_back(add_moved_loan(std::move(at_home), loan, is_held, fresh));
            }
            if (!homes.empty()) {
                continue;
            }
            Loan made = leaving;
            if (result != NULL_TREE) {
                made.place = is_inner_loan(made, result) ? to : kNoPlace;
            } else {
                made.place = place_at(place_in(to, object));
            }
            made.is_moved = true;
            add_keepers(made, to, object);
            made.is_carried = made.is_carried || is_carried;
            made.position = position;
            forms.push_back(add_moved_loan(std::move(made), loan, is_held, fresh));
        }
        if (moved.empty() && matched.empty()) {
            return;
        }
        for (auto& [local, loans] : state_.loans) {
            std::vector<int> kept;
            std::vector<int> added;
            for (int const loan : loans) {
                auto const found = moved.find(loan);
                if (found != moved.end()) {
                    add_indices(kept, found->second);
                } else {
                    add_index(kept, loan);
                }
                auto const beside = matched.find(loan);
                if (beside != matched.end()) {
                    add_indices(added, beside->second);
                }
            }
            add_indices(kept, added);
            loans = std::move(kept);
        }
        renumber_emptied([&](int loan) {
            auto const found = moved.find(loan);
            auto const beside = matched.find(loan);
            std::vector<int> forms = found != moved.end() ? found->second : std::vector<int>{loan};
            add_indices(forms, beside != matched.end() ? beside->second : std::vector<int>{});
            return forms;
        });
    }

    // A transfer of an owner gave the loans of each holder new numbers, and FORMS_OF gives the ones of a loan.  The
    // emptied locals follow.  Complexity: the loans of the emptied locals.
    template <class FormsOf>
    void renumber_emptied(FormsOf forms_of) {
        for (auto& [local, loans] : state_.emptied) {
            std::set<int> renumbered;
            for (int const loan : loans) {
                std::vector<int> const forms = forms_of(loan);
                renumbered.insert(forms.begin(), forms.end());
            }
            loans = std::move(renumbered);
        }
    }

    // The temporary that initializes the object at TO is that object, so it does not
    // end with its full expression.
    void transfer_temporary(tree value, int to) {
        value = strip_value(value);
        if (value == NULL_TREE) {
            return;
        }
        if (TREE_CODE(value) == COND_EXPR) {
            transfer_temporary(TREE_OPERAND(value, 1), to);
            transfer_temporary(TREE_OPERAND(value, 2), to);
            return;
        }
        if (TREE_CODE(value) == COMPOUND_EXPR) {
            transfer_temporary(TREE_OPERAND(value, 1), to);
            return;
        }
        tree slot = TREE_CODE(value) == TARGET_EXPR    ? TARGET_EXPR_SLOT(value)
                  : TREE_CODE(value) == AGGR_INIT_EXPR ? AGGR_INIT_EXPR_SLOT(value)
                                                       : NULL_TREE;
        if (slot == NULL_TREE || !DECL_P(slot)) {
            return;
        }
        temporaries_.erase(std::remove(temporaries_.begin(), temporaries_.end(), slot), temporaries_.end());
        int const from = places_.root(slot);
        if (to == kNoPlace || from == to) {
            return;
        }
        transfer_loans(from, to, TREE_TYPE(slot));
        move_held(from, to);
    }

    // True when LOAN ends with the temporary at PLACE (the temporaries): a move took its
    // owner into the temporary, or a call proves that it names storage of the temporary,
    // which is its own bytes or the storage of an owner in it.  A temporary that only holds
    // a borrow, as a View or a CText, ends no storage of a loan that goes on through it.
    bool ends_with_temporary(int place, const Loan& loan) {
        if (!places_.holds(place, loan.place)) {
            return false;
        }
        return loan.is_moved
            || (loan.is_lent && !has_dereference_below(loan.place, place)
                && (names_own_bytes(place, loan) || have_common_type(loan.route, ended_parts(places_.type(place)))));
    }

    // The temporaries of a full expression end with it.
    void end_temporaries() {
        for (tree temporary : temporaries_) {
            int const place = places_.root(temporary);
            for (std::size_t index = 0; state_.is_reachable && index < loans_.size(); ++index) {
                if (ends_with_temporary(place, loans_[index])) {
                    end_loan(static_cast<int>(index), make_end(EndKind::scope, place));
                }
            }
            if (is_closure_type(TREE_TYPE(temporary))) {
                state_.loans.erase(root_id(place));
            }
        }
    }

    // ── The uses ──

    std::string end_text(const End& end) const {
        switch (end.kind) {
            case EndKind::scope:
                return "the end of the scope of " + places_.text(end.place);
            case EndKind::assignment:
                return "an assignment of " + places_.text(end.place);
            case EndKind::move:
                return "a move of " + places_.text(end.place);
            case EndKind::number:
                return (DECL_CONSTRUCTOR_P(end.callee) ? "a constructor of " + type_text(DECL_CONTEXT(end.callee))
                                                       : "a call of " + qualified_name(end.callee))
                     + " with " + places_.text(end.place) + ", which ends the number of the resource that it owns";
            case EndKind::call:
            case EndKind::displace:
                break;
        }
        if (end.is_closure) {
            return "a call of a closure that captures " + places_.text(end.place);
        }
        // The end of a guard at the end of its scope (run_guards).
        if (end.callee != NULL_TREE && DECL_DESTRUCTOR_P(end.callee)) {
            return "the destructor of " + type_text(DECL_CONTEXT(end.callee)) + " with " + places_.text(end.place);
        }
        return "a call of " + (end.callee != NULL_TREE ? qualified_name(end.callee) : std::string("a function pointer"))
             + " with " + places_.text(end.place);
    }

    // The record of END for the end of the unit, with its text and no tree.
    JudgedEnd judged_end(const End& end) const {
        return JudgedEnd{end.kind,  end.location,     end_text(end), end.taking,
                         end.types, end.is_body_only, end.elements,  end.part};
    }

    // The record of END, which ends the loan LOAN, with the objects that live after it.
    JudgedEnd judged_end_of(const End& end, const Loan& loan) const {
        JudgedEnd judged = judged_end(end);
        judged.living = living_after(end, loan);
        return judged;
    }

    // The classes of the objects that live after END of LOAN, and their bases: a move or a new value leaves the object
    // itself and the object around it in place.  The end of a scope ends the object, and so does the end of an owner
    // whose pointer leads to it.  Complexity: linear in the steps between the two places.
    TypeSet living_after(const End& end, const Loan& loan) const {
        TypeSet living;
        if (end.kind == EndKind::scope || end.place == kNoPlace || loan.place == kNoPlace) {
            return living;
        }
        bool const is_end_around = places_.holds(end.place, loan.place);
        int const outer = is_end_around ? end.place : loan.place;
        int const inner = is_end_around ? loan.place : end.place;
        if (!places_.holds(outer, inner)) {
            return living;
        }
        for (int step = inner; step != outer; step = places_.parent(step)) {
            if (places_.kind(step) != StepKind::field) {
                return living;
            }
        }
        add_types(living, class_ids(places_.type(outer)));
        add_types(living, class_ids(places_.type(inner)));
        return living;
    }

    // The other forms of the owner of the loan LOAN that a name holds, one time each (the homes of an owner).
    // Complexity: linear in the loans of the names.
    std::set<int> forms_of(int loan) const {
        std::set<int> found;
        int const split = loans_[loan].split;
        for (auto held = state_.loans.begin(); split >= 0 && held != state_.loans.end(); ++held) {
            for (int const form : held->second) {
                if (form != loan && loans_[form].split == split) {
                    found.insert(form);
                }
            }
        }
        return found;
    }

    // Gives USE the homes of the owner of the loan LOAN, whose form here has the ends ENDS: this
    // one first, and then each other form that a name holds.  Complexity: linear in the loans of
    // the names.
    void add_homes(StaleUse& use, int loan, const std::vector<int>& ends) const {
        int const split = loans_[loan].split;
        if (split < 0) {
            return;
        }
        auto const add_home = [&](int form, const std::vector<int>& of_form) {
            HomeOfLoan home;
            home.calls = loans_[form].homes;
            home.is_of_many = loans_[form].is_of_many;
            for (int const index : of_form) {
                if (ends_[index].alias.function == 0) {
                    home.ends.push_back(judged_end_of(ends_[index], loans_[form]));
                }
            }
            use.homes.push_back(std::move(home));
        };
        add_home(loan, ends);
        for (int const form : forms_of(loan)) {
            auto const ended = state_.ended.find(form);
            add_home(form, ended != state_.ended.end() ? ended->second : std::vector<int>{});
        }
    }

    // Records a use of NAME, whose loan LOAN has an end (the records).  HOLDER is the local of the name, by its
    // DECL_UID, or 0.  With DESTRUCTOR, the use is the run of this destructor, and each destructor of one object has a
    // record of its own (the uses of a destructor).
    void record_use(const std::string& name, int loan, const std::vector<int>& ends, int holder = 0,
                    tree destructor = NULL_TREE) {
        unsigned const runner = destructor != NULL_TREE ? DECL_UID(destructor) : 0U;
        std::string key = name + ":" + std::to_string(loan) + ":" + std::to_string(static_cast<unsigned>(location_))
                        + ":" + std::to_string(runner);
        for (int end : ends) {
            key += "," + std::to_string(end);
        }
        // The second pass over a loop can end a different home of the owner than the first one, and then the
        // use is a new one.
        for (int const form : forms_of(loan)) {
            auto const ended = state_.ended.find(form);
            key += "|" + std::to_string(form);
            for (std::size_t each = 0; ended != state_.ended.end() && each < ended->second.size(); ++each) {
                key += "," + std::to_string(ended->second[each]);
            }
        }
        if (!recorded_.insert(key).second) {
            return;
        }
        StaleUse use;
        use.location = location_;
        use.borrow = "borrow of " + places_.text(loans_[loan].named) + " in " + name;
        use.store = loans_[loan].store;
        use.carriers = loans_[loan].carriers;
        use.is_bound = is_of_bound_call(loans_[loan]);
        use.stored_at = loans_[loan].stored_at;
        add_homes(use, loan, ends);
        use.pair = loans_[loan].pair;
        use.destructor = runner;
        use.read_types = loans_[loan].types;
        use.held = {holder, loans_[loan].named};
        for (int index : ends) {
            const End& end = ends_[index];
            JudgedEnd judged = judged_end_of(end, loans_[loan]);
            if (end.alias.function == 0) {
                use.ends.push_back(std::move(judged));
                continue;
            }
            StaleUse alias;
            alias.location = location_;
            alias.store = loans_[loan].store;
            alias.carriers = loans_[loan].carriers;
            alias.is_bound = is_of_bound_call(loans_[loan]);
            alias.pair = loans_[loan].pair;
            alias.destructor = runner;
            alias.read_types = loans_[loan].types;
            alias.alias = end.alias;
            alias.ends.push_back(std::move(judged));
            reading_.uses.push_back(std::move(alias));
        }
        if (!use.ends.empty()) {
            reading_.uses.push_back(std::move(use));
        }
    }

    // A use of the capture at PLACE, or of a part of it, when the walk assumes loans for it (the
    // order in a body).
    void read_lender(int place) {
        int const id = lender_at(place);
        if (id >= 0) {
            read_loans(id, places_.text(places_.ancestor(place, 2)));
        }
    }

    // A use of the local DECL by the name NAME, or of its member FIELD alone.
    void read_use(tree decl, tree name, tree field = NULL_TREE) {
        std::string const text = DECL_ARTIFICIAL(name) ? "the cursor of a loop" : identifier_text(DECL_NAME(name));
        field = field != NULL_TREE && tells_members(decl) ? field : NULL_TREE;
        read_loans(static_cast<int>(DECL_UID(decl)), text, field);
        if (TREE_CODE(decl) == PARM_DECL) {
            read_loans(assumed_id(decl), text, field);
        }
    }

    // A use of the name NAME, whose loans stand at ID.
    void read_loans(int id, const std::string& name, tree field = NULL_TREE) {
        if (!reads_uses_ || !state_.is_reachable) {
            return;
        }
        auto found = state_.loans.find(id);
        if (found == state_.loans.end()) {
            return;
        }
        // One record holds each home of an owner.
        std::set<int> splits;
        for (int loan : found->second) {
            auto ended = state_.ended.find(loan);
            if (ended != state_.ended.end() && !ended->second.empty() && is_of_member(loan, field)
                && (loans_[loan].split < 0 || splits.insert(loans_[loan].split).second)) {
                record_use(name, loan, ended->second, id);
            }
        }
    }

    void read_name(tree decl, tree field = NULL_TREE) {
        if (DECL_NAME(decl) == NULL_TREE) {
            return;
        }
        read_moved(decl);
        if (VAR_P(decl) && DECL_HAS_VALUE_EXPR_P(decl)) {
            if (!lenders_.empty()) {
                read_lender(place_of_lvalue(DECL_VALUE_EXPR(decl)));
            }
            // A name of a structured binding reads its hidden object.
            if (DECL_DECOMPOSITION_P(decl) && DECL_DECOMP_BASE(decl) != NULL_TREE && holds_borrow(TREE_TYPE(decl))) {
                tree const part = strip_value(DECL_VALUE_EXPR(decl));
                read_use(DECL_DECOMP_BASE(decl), decl,
                         part != NULL_TREE && TREE_CODE(part) == COMPONENT_REF ? TREE_OPERAND(part, 1) : NULL_TREE);
            }
            return;
        }
        if (!DECL_ARTIFICIAL(decl) || reads_cursors_) {
            read_use(decl, decl, field);
        }
    }

    // ── The moves ──

    // True when DECL is the object parameter of the body: this, or the closure of a
    // call operator.
    bool is_object_parameter(tree decl) const {
        return decl == closure_object_ || (TREE_CODE(decl) == PARM_DECL && DECL_NAME(decl) == this_identifier);
    }

    // True when the walk can name the object at PLACE as one object: each
    // dereference on its path goes through a reference, through the object
    // parameter, through a pointer parameter itself, or through a borrow class
    // that names one object (names_one_object).  A pointer parameter names the
    // object at the place that the argument of the caller names, as a reference
    // does (the pointer parameters).  A pointer local and pointer arithmetic can
    // name an element of a run, and so can a View, and a run of the walk is one
    // place.
    bool is_named_object(int place) const {
        for (; place != kNoPlace && places_.depth(place) > 0; place = places_.parent(place)) {
            if (places_.kind(place) != StepKind::dereference) {
                continue;
            }
            int const pointer = places_.parent(place);
            tree const type = places_.type(pointer);
            tree const root = places_.depth(pointer) == 0 ? places_.root_decl(pointer) : NULL_TREE;
            bool const is_object = root != NULL_TREE
                                && (is_object_parameter(root)
                                    || (TREE_CODE(root) == PARM_DECL && TREE_CODE(TREE_TYPE(root)) == POINTER_TYPE));
            bool const is_one_object =
                type != NULL_TREE && (TREE_CODE(type) == REFERENCE_TYPE || names_one_object(type));
            if (!is_object && !is_one_object && !is_member_object(place)) {
                return false;
            }
        }
        return true;
    }

    // True when the dereference at PLACE goes behind a member that names one
    // object: a pointer, a reference, or a borrow class with the mark
    // names_one_object, as a Ref (the members).
    bool is_member_object(int place) const {
        if (place == kNoPlace || places_.depth(place) < 2 || places_.kind(place) != StepKind::dereference) {
            return false;
        }
        int const member = places_.parent(place);
        tree const type = places_.kind(member) == StepKind::field ? places_.type(member) : NULL_TREE;
        return type != NULL_TREE
            && (TREE_CODE(type) == POINTER_TYPE || TREE_CODE(type) == REFERENCE_TYPE || names_one_object(type));
    }

    // True when PLACE is an object that a parameter gives the body as a whole: the
    // object of a parameter by a reference or by a pointer, const too, of this, of
    // a capture by a reference, or a parameter by value (the members).
    bool is_object_of_parameter(int place) const {
        if (place == kNoPlace || is_whole_of_caller(place)) {
            return place != kNoPlace;
        }
        tree const root = places_.root_decl(place);
        if (TREE_CODE(root) != PARM_DECL || root == closure_object_) {
            return false;
        }
        bool const is_indirect = is_indirect_type(TREE_TYPE(root));
        return places_.depth(place) == (is_indirect ? 1 : 0)
            && (!is_indirect || places_.kind(place) == StepKind::dereference);
    }

    // The object of a parameter that PLACE is behind, and the path to it: the
    // DECL_UID of each field and kPointeeStep for each dereference behind a member
    // that names one object.  False when the path has no such dereference, or
    // when it has a step of a different kind (the members).  The object behind an
    // owner counts too when the owner is an object of the caller.
    bool member_path_of_parameter(int place, int& whole, std::vector<unsigned>& path) const {
        path.clear();
        int step = place;
        while (step != kNoPlace && !is_object_of_parameter(step)) {
            if (places_.depth(step) == 0) {
                return false;
            }
            if (places_.path_step(step) != kNoStep) {
                path.push_back(places_.path_step(step));
            } else if (is_member_object(step)) {
                path.push_back(kPointeeStep);
            } else {
                return false;
            }
            step = places_.parent(step);
        }
        std::reverse(path.begin(), path.end());
        whole = step;
        return step != kNoPlace
            && (std::find(path.begin(), path.end(), kPointeeStep) != path.end()
                || (is_whole_of_caller(step) && std::find(path.begin(), path.end(), kOwnerStep) != path.end()));
    }

    // True when the object at PLACE is of the class of HELD, and not of a class
    // that derives from it: a move of a base moves only that part of the object.
    bool is_whole_of(int place, tree held) const {
        tree type = places_.type(place);
        type = type != NULL_TREE && TREE_CODE(type) == REFERENCE_TYPE ? TREE_TYPE(type) : type;
        return type != NULL_TREE && element_class(type) == element_class(held);
    }

    // The event MOVE can leave the object at PLACE moved from.  A move of the whole
    // object of this member function counts only for the effect, because a body
    // that moves its own object builds it again through its members.
    void note_move(int place, MoveEvent&& move) {
        if (place == kNoPlace || !state_.is_reachable || !is_named_object(place)) {
            return;
        }
        tree const root = places_.root_decl(place);
        if (root != closure_object_ && is_object_parameter(root) && is_whole_of_caller(place)) {
            move.is_effect_only = true;
        }
        // The body of a closure moves a captured object, so the closure itself has run.
        if (root == closure_object_) {
            note_own_run(RunNode::Kind::own_move);
        }
        auto const head = state_.moved_from.find(place);
        HistoryNode node;
        node.previous = head != state_.moved_from.end() ? head->second : -1;
        node.event = std::move(move);
        state_.moved_from[place] = add_history_node(std::move(node));
        for (auto built = state_.built.begin(); built != state_.built.end();) {
            built = places_.overlaps(*built, place) ? state_.built.erase(built) : std::next(built);
        }
    }

    // A store or a declaration builds the object at PLACE again, with each part of
    // it.
    void note_built(int place) {
        if (place == kNoPlace) {
            return;
        }
        state_.emptied.erase(root_id(place));
        for (auto moved = state_.moved_from.begin(); moved != state_.moved_from.end();) {
            moved = places_.holds(place, moved->first) ? state_.moved_from.erase(moved) : std::next(moved);
        }
        // A store of a part of a moved place ends the events of that place for a
        // use of the part (the parts of the moves).
        for (auto& [moved, head] : state_.moved_from) {
            std::vector<unsigned> path;
            if (places_.holds(moved, place) && fields_between(moved, place, path)) {
                HistoryNode node;
                node.kind = HistoryKind::part_built;
                node.previous = head;
                node.path = std::move(path);
                head = add_history_node(std::move(node));
            }
        }
        if (is_whole_of_caller(place)) {
            state_.built.insert(place);
            built_wholes_.insert(place);
            return;
        }
        // A store of an object behind a member of an object of a parameter builds
        // an object of the caller (the members).
        int holder = kNoPlace;
        std::vector<unsigned> path;
        if (member_path_of_parameter(place, holder, path)) {
            state_.built.insert(place);
            built_pointees_.insert(place);
        }
    }

    // A call of TAKING can build the object at PLACE again: each event of the path
    // on the object or a part of it holds only when the body of the call does not
    // store the whole object (the moves).  Complexity: linear in the moved places.
    void note_rebuild(int place, const Taking& taking) {
        for (auto& [moved, head] : state_.moved_from) {
            if (places_.holds(place, moved)) {
                HistoryNode node;
                node.kind = HistoryKind::rebuild;
                node.previous = head;
                node.event.taking = taking;
                head = add_history_node(std::move(node));
                // The body can store the object behind an owner and keep the owner.
                std::vector<unsigned> path;
                if (moved != place && fields_between(place, moved, path)
                    && std::find(path.begin(), path.end(), kOwnerStep) != path.end()) {
                    HistoryNode behind;
                    behind.kind = HistoryKind::rebuild;
                    behind.previous = head;
                    behind.event.taking = taking;
                    behind.event.pointee = std::move(path);
                    head = add_history_node(std::move(behind));
                }
            }
        }
    }

    // A door that empties a binding, as unbind() of ChannelBinding, ends the whole
    // object that holds the binding: the object stays nameable, and a later use of
    // it reads an empty binding (the unbinds).  The whole object is the place with
    // each field step taken off.
    void note_unbind(tree callee, const Argument& object) {
        for (int place : object.places) {
            int const whole = whole_of_parts(place);
            MoveEvent move;
            move.location = location_;
            move.text = "a call of " + qualified_name(callee) + " that empties a binding of " + places_.text(whole);
            move.is_unbind = true;
            note_move(whole, std::move(move));
        }
    }

    // A member that ends each element of its object (empties_holder) leaves a
    // whole local that it takes with no element, so the local keeps no loan, as a
    // store of an empty value gives (the stores of a borrow).  The call reads the
    // loans before it drops them, so a call after the end of a borrowed object is
    // a use.  A part of a local keeps the loans of the local, because a loan names
    // no part of its holder (fail closed).
    void drop_held_loans(const Argument& object) {
        for (int place : object.places) {
            if (places_.depth(place) == 0) {
                state_.loans.erase(root_id(place));
                note_replaced(root_id(place));
            }
        }
    }

    // A call of CALLEE takes the object at PLACE by a reference that writes it, or
    // as the object of a member function, at the parameter INDEX of the type HELD.
    // Its body can move the whole object, or store it whole again.  With
    // IS_RVALUE, the call takes it by an rvalue reference, and the event counts
    // only for the effect of this body, unless the body unbinds the whole object
    // and the callee is no try_ door.  NAME is the name that such a call moves.
    void note_move_call(tree callee, std::size_t index, tree held, int place, bool is_rvalue, unsigned name = 0) {
        if (!has_complex_move(held)) {
            return;
        }
        MoveEvent move;
        move.location = location_;
        // A finding names a call by an rvalue reference only when its body unbinds
        // the object, so the text of such a call names the unbind.  The judgment
        // gives a consuming call of a callee with no body in the unit the end of
        // its own text after the call part (the hidden moves).
        move.text = "a call of " + (callee != NULL_TREE ? qualified_name(callee) : std::string("a function pointer"))
                  + " with " + places_.text(place);
        move.call_text_size = move.text.size();
        move.text += is_rvalue ? ", which can unbind it" : ", which can move it";
        move.is_call = true;
        move.is_effect_only = is_rvalue;
        // A consuming call that unbinds the object counts for a use (the unbinds).
        // A use by the name that the call moves stays with the rule use-after-move.
        move.is_consuming_call = is_rvalue && !is_try_door(callee);
        move.name = is_rvalue ? name : 0U;
        move.taking = taking_of_parameter(callee, index, held);
        if (!is_rvalue) {
            note_rebuild(place, move.taking);
        }
        // A consuming call of a part that unbinds the part unbinds the whole object,
        // as a handle that holds an end closes it (the unbinds).
        int const whole = whole_of_parts(place);
        if (move.is_consuming_call && whole != place) {
            MoveEvent lifted = move;
            lifted.is_lifted = true;
            lifted.name = 0;
            note_move(whole, std::move(lifted));
        }
        note_move(place, std::move(move));
    }

    // A call that takes a holder, by a reference, by a pointer or by value, can move
    // each object behind a member of the holder that names one object: the event of
    // the call on the place of that object holds when the body leaves the object
    // behind the member moved from (the members).  Complexity: the member chains of
    // the class of the holder times the loans of each member.
    void note_member_calls(tree callee, const Argument& argument, std::size_t index) {
        if (!state_.is_reachable || argument.parameter == NULL_TREE || callee == NULL_TREE || fndecl_built_in_p(callee)
            || DECL_DESTRUCTOR_P(callee)) {
            return;
        }
        std::vector<int> holders = argument.places;
        if (!is_indirect_type(argument.parameter) && CLASS_TYPE_P(argument.parameter)) {
            int const source = copied_place(value_of_argument(argument.node));
            if (source != kNoPlace) {
                holders.push_back(source);
            }
        }
        for (int holder : holders) {
            tree held = places_.type(holder);
            held = held != NULL_TREE && TREE_CODE(held) == REFERENCE_TYPE ? TREE_TYPE(held) : held;
            // A borrow class gives the object behind it through its doors (the
            // places), and a class of a system header is no holder of the tree.
            if (held == NULL_TREE || !CLASS_TYPE_P(held) || borrow_target(held) != NULL_TREE
                || (TYPE_NAME(held) != NULL_TREE && DECL_IN_SYSTEM_HEADER(TYPE_NAME(held)))) {
                continue;
            }
            for (const std::vector<tree>& chain : member_chains(held)) {
                int member = holder;
                std::vector<unsigned> path;
                for (tree field : chain) {
                    member = places_.field(member, field);
                    if (!DECL_FIELD_IS_BASE(field)) {
                        path.push_back(DECL_UID(field));
                    }
                }
                path.push_back(kPointeeStep);
                std::vector<int> pointees = member_pointees(member);
                if (pointees.empty()) {
                    pointees.push_back(places_.dereference(member));
                }
                Taking const taking = taking_of_parameter(callee, index, argument.held);
                // A use of a holder that a move left moved from reads that holder
                // already, so no object behind its member adds a second read.
                bool const is_moved_holder = is_in_moved_object(holder);
                for (int pointee : pointees) {
                    // A callee that cannot write the holder reads the object behind
                    // its member, and each callee can store that object again.
                    tree const owner = places_.root_decl(pointee);
                    if (!argument.is_write && !is_moved_holder && (VAR_P(owner) || TREE_CODE(owner) == PARM_DECL)
                        && DECL_NAME(owner) != NULL_TREE) {
                        read_moved(owner, pointee, 0, false);
                    }
                    MoveEvent move;
                    move.location = location_;
                    move.text = "a call of " + qualified_name(callee) + " with " + places_.text(holder)
                              + ", which can move the object behind " + places_.text(member);
                    move.taking = taking;
                    move.pointee = path;
                    take_behind(pointee, std::move(move));
                }
            }
        }
    }

    // A call that MOVE describes takes the object at PLACE through a holder of it.  The body
    // of the call can move the object, and it can store it again, so each earlier event of the
    // object ends when it does.  Complexity: linear in the moved places.
    void take_behind(int place, MoveEvent&& move) {
        move.call_text_size = move.text.size();
        move.is_call = true;
        for (auto& [moved, head] : state_.moved_from) {
            if (places_.holds(place, moved)) {
                HistoryNode node;
                node.kind = HistoryKind::rebuild;
                node.previous = head;
                node.event = move;
                node.event.text.clear();
                head = add_history_node(std::move(node));
            }
        }
        note_move(place, std::move(move));
    }

    // The object at PLACE with each field step taken off: the whole object that
    // holds the part (the unbinds).
    int whole_of_parts(int place) const {
        while (place != kNoPlace && places_.depth(place) > 0 && places_.kind(place) == StepKind::field) {
            place = places_.parent(place);
        }
        return place;
    }

    // The place of the object that a use of the name DECL reads: the local or
    // the parameter itself, or the object that a reference or a pointer names.
    // The front end gives a capture a name of its own, and that name reads the
    // captured object.
    int read_place(tree decl) {
        if (DECL_HAS_VALUE_EXPR_P(decl)) {
            int place = closure_object_ != NULL_TREE ? place_of_lvalue(DECL_VALUE_EXPR(decl)) : kNoPlace;
            if (place == kNoPlace || places_.root_decl(place) != closure_object_) {
                return kNoPlace;
            }
            return is_indirect_type(places_.type(place)) ? places_.dereference(place) : place;
        }
        if (!is_indirect_type(TREE_TYPE(decl))) {
            return places_.root(decl);
        }
        auto found = state_.names.find(static_cast<int>(DECL_UID(decl)));
        return found != state_.names.end() ? found->second : places_.dereference(places_.root(decl));
    }

    // The local or the parameter that NODE names through its members, elements,
    // dereferences, addresses and the identity calls of std, or null.  With ENTERS_OWNERS,
    // the object behind an owner has the name of the owner, as *box has the name box.  The
    // rule use-after-move has a key for such an object, so it judges a use by that name.
    static tree named_root(tree node, bool enters_owners = false) {
        for (int depth = 0; node != NULL_TREE && depth < kTypeDepth; ++depth) {
            node = strip_value(node);
            if (node == NULL_TREE) {
                return NULL_TREE;
            }
            switch (TREE_CODE(node)) {
                case COMPONENT_REF:
                case ARRAY_REF:
                case INDIRECT_REF:
                case ADDR_EXPR:
                    node = TREE_OPERAND(node, 0);
                    continue;
                case CALL_EXPR:
                    if (enters_owners && is_owned_object_door(cp_get_callee_fndecl_nofold(node))) {
                        node = CALL_EXPR_ARG(node, 0);
                        continue;
                    }
                    if (identity_call(node) == NULL_TREE) {
                        return NULL_TREE;
                    }
                    node = identity_argument(node);
                    continue;
                case VAR_DECL:
                case PARM_DECL:
                    return node;
                default:
                    return NULL_TREE;
            }
        }
        return NULL_TREE;
    }

    // A use of a member or an element NODE of a named object reads the place of
    // NODE, so a move of that member is a move of the object that the use reads.
    // The name of the object of the outermost access then reads no more than the
    // access, which reads each history that the name reads.  A member of the
    // object of a borrow through a door, as the arrow of a Ref, reads the part of
    // the object of the borrow that the door names, and the walk of the call of
    // the door reads the name itself (the parts of the moves).
    void read_moved_part(tree node) {
        if (!reads_uses_ || !state_.is_reachable || state_.moved_from.empty()) {
            return;
        }
        tree const base = named_root(node);
        int const place = place_of_lvalue(node);
        if (base != NULL_TREE && DECL_NAME(base) != NULL_TREE) {
            read_moved(base, place);
            // A read of a pointer member or of a reference member reads the object behind
            // it, as a read of a pointer local does, apart from the pointer of a store
            // (the members).
            if (!is_access_base_ && place != kNoPlace && is_indirect_type(TREE_TYPE(node))
                && places_.kind(place) == StepKind::field) {
                read_member_pointees(base, place);
            }
            if (!is_access_base_) {
                access_base_decl_ = base;
            }
            return;
        }
        tree const borrower = place != kNoPlace ? places_.root_decl(place) : NULL_TREE;
        if (borrower != NULL_TREE && (VAR_P(borrower) || TREE_CODE(borrower) == PARM_DECL)
            && DECL_NAME(borrower) != NULL_TREE) {
            read_moved(borrower, place, door_depth(place), true, named_root(node, true));
        }
    }

    // A use of the object that the door CALL of a borrow gives, as *ref, reads the
    // place of that object.  The walk of the call reads the name of the borrow and
    // its loans, so this read reads no loan (the parts of the moves).
    void read_door_object(tree call) {
        if (!reads_uses_ || !state_.is_reachable || state_.moved_from.empty()) {
            return;
        }
        int const place = place_of_pointee(call);
        tree const borrower = place != kNoPlace ? places_.root_decl(place) : NULL_TREE;
        if (borrower != NULL_TREE && (VAR_P(borrower) || TREE_CODE(borrower) == PARM_DECL)
            && DECL_NAME(borrower) != NULL_TREE) {
            // The door of a borrow member of a local can name the object of its
            // loans itself, with no dereference (the members).
            int const least = door_depth(place) == kNoDoor ? 0 : door_depth(place);
            read_moved(borrower, place, least, false, named_root(call, true), call == target_door_);
        }
    }

    // True for the field of a closure that captures this of a member function.
    static bool is_capture_of_this(tree field) {
        static tree const name = get_identifier("__this");
        return DECL_NAME(field) == name && TREE_CODE(TREE_TYPE(field)) == POINTER_TYPE && is_capture_field(field);
    }

    // The body of a closure starts with an entry on each object of a class with a move that a
    // capture by a reference names, and on the object of a captured this, because the caller
    // can have moved the object or a member of it before the call (the reads of a capture).
    // Complexity: linear in the captures.
    void enter_captures() {
        if (reads_uses_ && DECL_DESTRUCTOR_P(function_)) {
            enter_members();
        }
        if (reads_uses_) {
            assume_parameter_loans();
        }
        if (closure_object_ == NULL_TREE || !reads_uses_) {
            return;
        }
        assume_capture_loans();
        int const closure = places_.dereference(places_.root(closure_object_));
        for (tree field = TYPE_FIELDS(DECL_CONTEXT(function_)); field != NULL_TREE; field = DECL_CHAIN(field)) {
            if (TREE_CODE(field) != FIELD_DECL || !is_capture_field(field)
                || !(is_capture_of_this(field)
                     || (TREE_CODE(TREE_TYPE(field)) == REFERENCE_TYPE
                         && has_complex_move(TREE_TYPE(TREE_TYPE(field)))))) {
                continue;
            }
            HistoryNode node;
            node.event.location = location_;
            node.event.is_entry = true;
            state_.moved_from.emplace(places_.dereference(places_.field(closure, field)),
                                      add_history_node(std::move(node)));
        }
    }

    // ── The order in a body ──

    // True for a capture by value of an owner.
    static bool is_owner_capture(tree field) {
        return TREE_CODE(field) == FIELD_DECL && is_capture_field(field) && !is_indirect_type(TREE_TYPE(field))
            && !is_closure_type(TREE_TYPE(field)) && has_end(TREE_TYPE(field));
    }

    static bool has_owner_capture(tree closure) {
        for (tree field = TYPE_FIELDS(closure); field != NULL_TREE; field = DECL_CHAIN(field)) {
            if (is_owner_capture(field)) {
                return true;
            }
        }
        return false;
    }

    // The body of the closure does not see if a borrow in one capture names an owner in a different
    // one.  So the walk assumes a loan for each such pair whose types agree, and a read of the
    // borrow after an end of the owner is a fact of the body.  The call of the closure knows the
    // borrow, and it asks for that fact.  Complexity: the square of the captures.
    void assume_capture_loans() {
        int const closure = places_.dereference(places_.root(closure_object_));
        tree const type = DECL_CONTEXT(function_);
        for (tree lender = TYPE_FIELDS(type); lender != NULL_TREE; lender = DECL_CHAIN(lender)) {
            if (TREE_CODE(lender) != FIELD_DECL || !is_capture_field(lender)) {
                continue;
            }
            tree const held = is_indirect_type(TREE_TYPE(lender)) ? TREE_TYPE(TREE_TYPE(lender)) : TREE_TYPE(lender);
            if (!CLASS_TYPE_P(held) || is_closure_type(held) || !holds_borrow(held)) {
                continue;
            }
            std::vector<int> loans;
            for (tree owner = TYPE_FIELDS(type); owner != NULL_TREE; owner = DECL_CHAIN(owner)) {
                if (owner == lender || !is_owner_capture(owner)) {
                    continue;
                }
                const BorrowRoute& route = borrow_route(held, TREE_TYPE(owner));
                if (route.reach != Reach::into) {
                    continue;
                }
                Loan loan;
                loan.place = places_.field(closure, owner);
                loan.named = loan.place;
                loan.source = LoanSource::call;
                loan.is_erased = route.is_erased;
                loan.is_class_borrow = true;
                loan.route = route.route;
                loan.direct = route.direct;
                loan.targets = route.targets;
                loan.types = types_named_by(held);
                loan.pair = OrderPair{capture_key(closure_, DECL_UID(lender)), capture_key(closure_, DECL_UID(owner))};
                add_index(loans, add_loan(std::move(loan)));
            }
            if (!loans.empty()) {
                lenders_.insert(static_cast<int>(DECL_UID(lender)));
                state_.loans.emplace(static_cast<int>(DECL_UID(lender)), std::move(loans));
            }
        }
    }

    // The body does not see if a borrow in one parameter names an owner in a different one, and only the
    // caller knows that.  So the walk assumes a loan for each such pair whose types agree, as for two
    // captures.  A parameter by a reference to const can not end.  Complexity: the square of the parameters.
    void assume_parameter_loans() {
        int index = 0;
        for (tree lender = DECL_ARGUMENTS(function_); lender != NULL_TREE; lender = DECL_CHAIN(lender), ++index) {
            tree const held = is_indirect_type(TREE_TYPE(lender)) ? TREE_TYPE(TREE_TYPE(lender)) : TREE_TYPE(lender);
            if (lender == closure_object_ || !CLASS_TYPE_P(held) || is_closure_type(held) || !holds_borrow(held)) {
                continue;
            }
            std::vector<int> loans;
            int other = 0;
            for (tree owner = DECL_ARGUMENTS(function_); owner != NULL_TREE; owner = DECL_CHAIN(owner), ++other) {
                bool const is_reference = is_indirect_type(TREE_TYPE(owner));
                tree const object = is_reference ? TREE_TYPE(TREE_TYPE(owner)) : TREE_TYPE(owner);
                if (owner == lender || owner == closure_object_ || is_const_target(TREE_TYPE(owner))
                    || !has_end(object)) {
                    continue;
                }
                const BorrowRoute& route = borrow_route(held, object);
                if (route.reach != Reach::into) {
                    continue;
                }
                Loan loan;
                loan.place = is_reference ? places_.dereference(places_.root(owner)) : places_.root(owner);
                loan.named = loan.place;
                loan.source = LoanSource::call;
                loan.is_erased = route.is_erased;
                loan.is_class_borrow = true;
                loan.route = route.route;
                loan.direct = route.direct;
                loan.targets = route.targets;
                loan.types = types_named_by(held);
                loan.pair = OrderPair{parameter_key(function_, index), parameter_key(function_, other)};
                add_index(loans, add_loan(std::move(loan)));
            }
            if (!loans.empty()) {
                state_.loans.emplace(assumed_id(lender), std::move(loans));
            }
        }
    }

    // The capture that PLACE is, or that holds it, when the walk assumes loans for it, or -1.
    int lender_at(int place) const {
        if (lenders_.empty() || place == kNoPlace || places_.depth(place) < 2
            || places_.root_decl(place) != closure_object_) {
            return -1;
        }
        int const member = places_.ancestor(place, 2);
        int const id = places_.kind(member) == StepKind::field ? static_cast<int>(DECL_UID(places_.decl(member))) : -1;
        return lenders_.count(id) != 0 ? id : -1;
    }

    // The body stores LOANS in the object at PLACE of a capture: they replace the assumed loans of
    // the whole capture, and they stand beside them for a part.
    void store_in_lender(int place, const std::vector<int>& loans) {
        int const id = lender_at(place);
        if (id < 0) {
            return;
        }
        tree const field = places_.decl(places_.ancestor(place, 2));
        if (places_.depth(place) == (is_indirect_type(TREE_TYPE(field)) ? 3 : 2)) {
            state_.loans[id].clear();
        }
        add_indices(state_.loans[id], loans);
    }

    // The body of a destructor starts with an entry on each object behind a member of its own
    // object, because the function of a guard can move that object before the end of the
    // scope (the uses of a destructor).  Complexity: the member chains of the class.
    void enter_members() {
        int const object = places_.dereference(places_.root(DECL_ARGUMENTS(function_)));
        for (const std::vector<tree>& chain : member_chains(DECL_CONTEXT(function_))) {
            HistoryNode node;
            node.event.location = location_;
            node.event.is_entry = true;
            state_.moved_from.emplace(places_.dereference(place_of_chain(object, chain)),
                                      add_history_node(std::move(node)));
        }
    }

    // The place of the member at the end of CHAIN in the object at PLACE.
    int place_of_chain(int place, const std::vector<tree>& chain) {
        for (tree field : chain) {
            place = places_.field(place, field);
        }
        return place;
    }

    // Keeps READ of the object at MOVED in the effect of the body: of the capture that names
    // the object, or of the object of a destructor with the object behind a member.  The body
    // of a closure reads it after each closure that the path ran before.
    void note_given_read(int moved, CapturedRead&& read) {
        int const pointer = places_.depth(moved) == 3 ? places_.parent(moved) : kNoPlace;
        bool const is_captured_this = pointer != kNoPlace && places_.root_decl(moved) == closure_object_
                                   && places_.kind(pointer) == StepKind::field
                                   && is_capture_of_this(places_.decl(pointer));
        if (is_captured_this || is_whole_of_caller(moved)) {
            effect_of_whole(moved).reads.insert(std::move(read));
            note_own_run(RunNode::Kind::own_read);
            return;
        }
        int holder = kNoPlace;
        if (member_path_of_parameter(moved, holder, read.prefix)) {
            effect_of_whole(holder).reads.insert(std::move(read));
        }
    }

    // True when an event of the body can leave an object moved from in the history at HEAD.
    static bool has_move(int head) { return history_nodes[static_cast<std::size_t>(head)].has_move; }

    // True when the history at HEAD goes back to the entry of the body.
    static bool has_entry(int head) { return history_nodes[static_cast<std::size_t>(head)].has_entry; }

    // True when a move of the body leaves the object at PLACE, or an object that holds it,
    // moved from.
    bool is_in_moved_object(int place) const {
        return std::any_of(state_.moved_from.begin(), state_.moved_from.end(), [&](const auto& moved) {
            return has_move(moved.second) && places_.holds(moved.first, place);
        });
    }

    // A call that can run the closure of the capture READER, which names the object at PLACE,
    // is a use of each part of the object that the body reads before it stores the part (the
    // reads of a capture).  READ_OF_CALL has the call when only its other closures count.
    // Complexity: linear in the moved places.
    void read_by_closure(int place, const Taking& reader, const HistoryRead& read_of_call) {
        MovedUse use;
        use.location = location_;
        use.name = places_.text(place) + " in the body of a closure";
        read_by_body(place, reader, read_of_call, use);
    }

    // The body of READER uses each part of the object at PLACE that it reads before it stores
    // the part.  GIVEN has the text and the place of the use, and BELOW of it is the path from
    // the object of READER to the object at PLACE.  Complexity: linear in the moved places.
    void read_by_body(int place, const Taking& reader, const HistoryRead& read_of_call, const MovedUse& given) {
        if (!reads_uses_ || !state_.is_reachable) {
            return;
        }
        for (const auto& [moved, head] : state_.moved_from) {
            MovedUse use = given;
            std::vector<unsigned> within;
            HistoryRead history = read_of_call;
            history.head = head;
            if (places_.holds(moved, place)) {
                // A move of a holder moves no object behind its pointer.
                if (has_dereference_below(place, moved)) {
                    continue;
                }
                history.part = field_path(moved, place);
            } else if (!places_.holds(place, moved) || !fields_between(place, moved, within)) {
                continue;
            }
            use.below.insert(use.below.end(), within.begin(), within.end());
            if (history.call == 0 && has_entry(head) && given.below.empty() && given.run_closure == 0) {
                CapturedRead read;
                read.head = head;
                read.part = history.part;
                read.is_closure_call = true;
                read.reader = reader;
                note_given_read(moved, std::move(read));
            }
            std::string const key = "closure:" + std::to_string(static_cast<unsigned>(use.location)) + ","
                                  + std::to_string(place) + "," + std::to_string(head) + ","
                                  + std::to_string(history.argument) + "," + std::to_string(reader.key) + ","
                                  + std::to_string(use.runner);
            if (!has_move(head) || !recorded_.insert(key).second) {
                continue;
            }
            use.reads.push_back(std::move(history));
            use.is_closure_call = true;
            use.reader = reader;
            reading_.moved_uses.push_back(std::move(use));
        }
    }

    // A read of the member MEMBER of BASE, or of a holder BASE whose member it is,
    // reads each object behind the member (the members).
    void read_member_pointees(tree base, int member) {
        // A read of a member of a moved holder reads the moved holder already.
        if (is_in_moved_object(member)) {
            return;
        }
        std::vector<int> pointees = member_pointees(member);
        if (pointees.empty() && is_named_object(places_.dereference(member))) {
            pointees.push_back(places_.dereference(member));
        }
        for (int pointee : pointees) {
            tree const owner = places_.root_decl(pointee);
            bool const is_other = owner != places_.root_decl(member) && (VAR_P(owner) || TREE_CODE(owner) == PARM_DECL)
                               && DECL_NAME(owner) != NULL_TREE;
            read_moved(is_other ? owner : base, pointee, 0, !is_other);
        }
    }

    // The paths of fields from an object of the class TYPE to each member that names
    // one object of a class whose move runs code, through the members of a class
    // type and the bases, to the depth kMemberDepth (the members).  Complexity: the
    // fields of the class to that depth, one time for each class of the walk.
    static constexpr std::size_t kMemberDepth = 4;
    const std::vector<std::vector<tree>>& member_chains(tree type) {
        static std::vector<std::vector<tree>> const none;
        type = type != NULL_TREE ? TYPE_MAIN_VARIANT(type) : NULL_TREE;
        if (type == NULL_TREE || !CLASS_TYPE_P(type) || !COMPLETE_TYPE_P(type) || is_closure_type(type)) {
            return none;
        }
        auto [found, is_new] = member_chains_of_classes.try_emplace(TYPE_UID(type));
        if (is_new) {
            std::vector<tree> chain;
            add_member_chains(type, chain, found->second);
        }
        return found->second;
    }

    static void add_member_chains(tree type, std::vector<tree>& chain, std::vector<std::vector<tree>>& out) {
        if (chain.size() >= kMemberDepth) {
            return;
        }
        for (tree field = TYPE_FIELDS(type); field != NULL_TREE; field = DECL_CHAIN(field)) {
            if (TREE_CODE(field) != FIELD_DECL) {
                continue;
            }
            tree const held = TREE_TYPE(field);
            chain.push_back(field);
            if (names_one_object_member(held)) {
                tree const target = member_target(held);
                if (target != NULL_TREE && CLASS_TYPE_P(target) && has_complex_move(target)) {
                    out.push_back(chain);
                }
            } else if (CLASS_TYPE_P(held) && COMPLETE_TYPE_P(held) && !is_closure_type(held)) {
                add_member_chains(TYPE_MAIN_VARIANT(held), chain, out);
            }
            chain.pop_back();
        }
    }

    // The depth of the dereference that the door of a borrow adds below the
    // borrow on the way to PLACE, or kNoDoor when no dereference ends the fields
    // and the elements of PLACE.
    static constexpr int kNoDoor = 1 << 30;
    int door_depth(int place) const {
        for (; place != kNoPlace && places_.depth(place) > 0; place = places_.parent(place)) {
            if (places_.kind(place) == StepKind::dereference) {
                return places_.depth(place);
            }
            if (places_.is_door_part(place)) {
                return 0;
            }
        }
        return kNoDoor;
    }

    // A use of the name DECL, after an event that can leave its object moved from.
    // The name reads its own object, or PART of it, or the object that it names as
    // a reference or a pointer.  A borrow of the own bytes of an object, as the Ref
    // that to() gives, reads that object too.  The kind stale-borrow judges such a
    // borrow after a move that the body makes itself, so only a call event counts
    // for it.  A use of a part reads the path of its fields from the moved place,
    // and a use through a borrow reads the part that the borrow names and the
    // fields below its dereference (the parts of the moves).  A use through the
    // door of a borrow reads the history of a moved place only at LEAST_DEPTH or
    // below, the object behind the door, because the walk of the call of the door
    // reads the name itself, and with no READS_LOANS it reads no loan of the name.
    // SPELLED is the name that the use spells, when it differs from DECL, as a
    // reference to an element of a run of owners does.  With IS_TARGET, the call in
    // hand takes the object by a reference that writes it.  Complexity: the moved
    // places times the loans of the name.
    void read_moved(tree decl, int part = kNoPlace, int least_depth = 0, bool reads_loans = true,
                    tree spelled = NULL_TREE, bool is_target = false) {
        if (!reads_uses_ || !state_.is_reachable || state_.moved_from.empty() || is_unread_object_
            || (!VAR_P(decl) && TREE_CODE(decl) != PARM_DECL)
            || (part == kNoPlace && is_access_base_ && decl == access_base_decl_)) {
            return;
        }
        int const read = part != kNoPlace ? part : read_place(decl);
        auto const found_loans = state_.loans.find(static_cast<int>(DECL_UID(decl)));
        std::vector<int> const no_loans;
        const std::vector<int>& loans =
            reads_loans && found_loans != state_.loans.end() ? found_loans->second : no_loans;
        std::vector<unsigned> below;
        bool const has_below = part != kNoPlace && fields_below_dereference(part, below);
        // The rule use-after-move judges a use by the name that a move into a named
        // object reads, and the kind stale-borrow judges a borrow of the own bytes
        // after a move that the body makes itself.
        std::set<HistoryRead> reads;
        for (const auto& [moved, head] : state_.moved_from) {
            if (places_.depth(moved) >= least_depth && places_.holds(moved, read)) {
                HistoryRead history{head, DECL_UID(spelled != NULL_TREE ? spelled : decl), false, false};
                if (moved != read) {
                    history.part = field_path(moved, read);
                }
                // A use through the door of an owner reads the owner too, and a name of
                // the object behind the owner does not.
                std::vector<HistoryRead> histories;
                for (std::size_t step = 0; part != kNoPlace && step < history.part.size(); ++step) {
                    if (history.part[step] == kOwnerStep) {
                        histories.push_back(history);
                        histories.back().part.resize(step);
                    }
                }
                histories.push_back(std::move(history));
                for (HistoryRead& each : histories) {
                    if (has_entry(head)) {
                        CapturedRead captured;
                        captured.head = head;
                        captured.part = each.part;
                        captured.has_target = is_target || decl == target_name_;
                        captured.target = target_;
                        note_given_read(moved, std::move(captured));
                    }
                    if (has_move(head)) {
                        reads.insert(std::move(each));
                    }
                }
            }
            for (int loan : loans) {
                if (!has_move(head) || !ends_own_borrow(moved, loans_[loan], MoveKind::whole, true)) {
                    continue;
                }
                HistoryRead history{head, 0, true, false};
                int const loan_place = loans_[loan].place;
                history.part = field_path(moved, loan_place);
                bool const is_all_fields =
                    history.part.size() == static_cast<std::size_t>(places_.depth(loan_place) - places_.depth(moved));
                if (has_below && is_all_fields) {
                    history.part.insert(history.part.end(), below.begin(), below.end());
                }
                reads.insert(std::move(history));
            }
        }
        if (reads.empty()) {
            return;
        }
        MovedUse use;
        use.location = location_;
        use.name = part != kNoPlace ? places_.text(part) : identifier_text(DECL_NAME(decl));
        use.has_target = is_target || decl == target_name_;
        use.target = target_;
        std::string key = "moved:" + std::to_string(static_cast<unsigned>(location_));
        for (const HistoryRead& history : reads) {
            use.reads.push_back(history);
            key += "," + std::to_string(history.head);
        }
        if (recorded_.insert(key).second) {
            reading_.moved_uses.push_back(std::move(use));
        }
    }

    // True when PLACE is the whole object of the caller that a parameter by a
    // reference or this names, or that a capture by a reference names.
    bool is_whole_of_caller(int place) const {
        if (place == kNoPlace || places_.kind(place) != StepKind::dereference) {
            return false;
        }
        tree const decl = places_.root_decl(place);
        if (places_.depth(place) == 1) {
            return TREE_CODE(decl) == PARM_DECL && is_indirect_type(TREE_TYPE(decl))
                && !is_const_target(TREE_TYPE(decl)) && decl != closure_object_;
        }
        int const field = places_.parent(place);
        return closure_object_ != NULL_TREE && decl == closure_object_ && places_.depth(place) == 3
            && places_.kind(field) == StepKind::field && is_capture_field(places_.decl(field))
            && TREE_CODE(TREE_TYPE(places_.decl(field))) == REFERENCE_TYPE;
    }

    // The effect of the body on the whole object WHOLE of a parameter or of a
    // capture of the caller.
    Effect& effect_of_whole(int whole) {
        return places_.depth(whole) <= 1
                 ? reading_.effects[parameter_key(function_, parameter_index(whole))]
                 : reading_.effects[capture_key(closure_, DECL_UID(places_.decl(places_.parent(whole))))];
    }

    // The body has ended: each exit follows a store of each whole object of the
    // caller that the body stores, or not.  Complexity: the exits times the stored
    // objects times the stores of an exit.
    void note_exit_builds() {
        for (int whole : built_wholes_) {
            Effect& effect = effect_of_whole(whole);
            for (const std::set<int>& built : exit_builts_) {
                bool const is_built =
                    std::any_of(built.begin(), built.end(), [&](int place) { return places_.holds(place, whole); });
                for (Ends* ends : {&effect.all, &effect.inner}) {
                    (is_built ? ends->has_built_exit : ends->has_unbuilt_exit) = true;
                }
            }
        }
        for (int pointee : built_pointees_) {
            int holder = kNoPlace;
            std::vector<unsigned> path;
            if (!member_path_of_parameter(pointee, holder, path)) {
                continue;
            }
            Effect& effect = effect_of_whole(holder);
            for (const std::set<int>& built : exit_builts_) {
                bool const is_built =
                    std::any_of(built.begin(), built.end(), [&](int place) { return places_.holds(place, pointee); });
                for (Ends* ends : {&effect.all, &effect.inner}) {
                    (is_built ? ends->built_parts : ends->unbuilt_parts).insert(path);
                }
            }
        }
    }

    // The body ends here.  Each whole object of the caller that a path leaves moved
    // from goes into the effect, and so does each part of such an object by the path
    // of its fields.  The exit keeps its stores of whole objects for
    // note_exit_builds.  Complexity: linear in the moved places.
    void leave_moved() {
        exit_builts_.push_back(state_.built);
        for (const auto& [place, head] : state_.moved_from) {
            if (!has_move(head)) {
                continue;
            }
            if (is_whole_of_caller(place)) {
                Effect& effect = effect_of_whole(place);
                effect.all.moving.insert(head);
                effect.inner.moving.insert(head);
                continue;
            }
            int whole = place;
            while (places_.depth(whole) > 0 && places_.path_step(whole) != kNoStep) {
                whole = places_.parent(whole);
            }
            if (whole != place && is_whole_of_caller(whole)) {
                std::vector<unsigned> const path = field_path(whole, place);
                Effect& effect = effect_of_whole(whole);
                effect.all.moving_parts[path].insert(head);
                effect.inner.moving_parts[path].insert(head);
                if (is_open_part(whole, place)) {
                    effect.all.open_parts.insert(path);
                }
                continue;
            }
            // An object behind a member of an object of a parameter is an object of
            // the caller, also when the parameter is const or by value (the members).
            int holder = kNoPlace;
            std::vector<unsigned> path;
            if (member_path_of_parameter(place, holder, path)) {
                Effect& effect = effect_of_whole(holder);
                effect.all.moving_parts[path].insert(head);
                effect.inner.moving_parts[path].insert(head);
            }
        }
    }

    // True when a caller can use the part at PLACE of its object at WHOLE: each member on the
    // way is public.  A class builds its private members again itself, and so does a member
    // function of its own object, so neither gives an open part (the hidden moves).
    // Complexity: linear in the depth of PLACE.
    bool is_open_part(int whole, int place) const {
        if (is_object_parameter(places_.root_decl(whole))) {
            return false;
        }
        for (int step = place; step != whole; step = places_.parent(step)) {
            tree const field = places_.kind(step) == StepKind::field ? places_.decl(step) : NULL_TREE;
            if (field != NULL_TREE && (TREE_PRIVATE(field) || TREE_PROTECTED(field))) {
                return false;
            }
        }
        return true;
    }

    // The DECL_UID of each field step from the place FROM down to the place TO, which
    // FROM holds, up to the first step that is no field: a use of an element or of
    // the pointee of a member reads that member (the parts of the moves).
    std::vector<unsigned> field_path(int from, int to) const {
        std::vector<unsigned> path;
        for (int step = to; step != from && step != kNoPlace && places_.depth(step) > 0; step = places_.parent(step)) {
            unsigned const taken = places_.path_step(step);
            if (taken != kNoStep) {
                path.push_back(taken);
            } else {
                path.clear();
            }
        }
        std::reverse(path.begin(), path.end());
        return path;
    }

    // True when each step from the place FROM down to the place TO is a field, and
    // then PATH holds the DECL_UID of each of them.
    bool fields_between(int from, int to, std::vector<unsigned>& path) const {
        path.clear();
        for (int step = to; step != from; step = places_.parent(step)) {
            if (step == kNoPlace || places_.depth(step) == 0 || places_.path_step(step) == kNoStep) {
                path.clear();
                return false;
            }
            path.push_back(places_.path_step(step));
        }
        std::reverse(path.begin(), path.end());
        return true;
    }

    // The path of the fields below the dereference of the root of the place READ,
    // as a use through the arrow of a Ref reads: the part of the object of a borrow
    // that the use reads, up to the first step that is no field.  False when no
    // dereference of the root starts the place.
    bool fields_below_dereference(int read, std::vector<unsigned>& path) const {
        path.clear();
        int step = read;
        for (; step != kNoPlace && places_.depth(step) > 0 && places_.kind(step) != StepKind::dereference;
             step = places_.parent(step)) {
            unsigned const taken = places_.path_step(step);
            if (taken != kNoStep) {
                path.push_back(taken);
            } else {
                path.clear();
            }
        }
        if (step == kNoPlace || places_.depth(step) != 1) {
            path.clear();
            return false;
        }
        std::reverse(path.begin(), path.end());
        return true;
    }

    // ── The statements ──

    // The loans that a local or a member holds on PATH, by the index of the loan.
    std::vector<bool> held_loans(const FlowState& path) const {
        std::vector<bool> found(loans_.size());
        for (const auto* holders : {&path.loans, &path.members}) {
            for (const auto& [holder, loans] : *holders) {
                for (int loan : loans) {
                    found[static_cast<std::size_t>(loan)] = true;
                }
            }
        }
        return found;
    }

    // Takes the ends of OTHER into INTO, before the join of the holders.  A use after the
    // join reads a loan through a name of one of the two paths.  So an end of a loan that
    // no name holds on its own path, while a name of the other path holds the loan, is an
    // end that no use can follow (the order).  An end of a loan that no name holds on
    // each path stays, because an argument of a call around the join can hold the loan.
    // Complexity: linear in the loans that the two paths hold and end.
    void join_ends(FlowState& into, const FlowState& other) const {
        if (into.ended.empty() && other.ended.empty()) {
            return;
        }
        std::vector<bool> const here = held_loans(into);
        std::vector<bool> const there = held_loans(other);
        for (auto ended = into.ended.begin(); ended != into.ended.end();) {
            auto const loan = static_cast<std::size_t>(ended->first);
            ended = there[loan] && !here[loan] ? into.ended.erase(ended) : std::next(ended);
        }
        for (const auto& [loan, ends] : other.ended) {
            auto const index = static_cast<std::size_t>(loan);
            if (there[index] || !here[index]) {
                add_indices(into.ended[loan], ends);
            }
        }
    }

    void join(FlowState& into, const FlowState& other) {
        if (!other.is_reachable) {
            return;
        }
        if (!into.is_reachable) {
            into = other;
            return;
        }
        join_ends(into, other);
        join_emptied(into, other);
        for (const auto& [local, loans] : other.loans) {
            add_indices(into.loans[local], loans);
        }
        // A member that one path does not store reads the loans of its holder by
        // their type on the joined path (the members).
        for (auto member = into.members.begin(); member != into.members.end();) {
            auto const found = other.members.find(member->first);
            if (found == other.members.end()) {
                member = into.members.erase(member);
                continue;
            }
            add_indices(member->second, found->second);
            ++member;
        }
        for (auto name = into.names.begin(); name != into.names.end();) {
            auto found = other.names.find(name->first);
            bool const is_same = found != other.names.end() && found->second == name->second;
            name = is_same ? std::next(name) : into.names.erase(name);
        }
        for (const auto& [local, held] : other.held) {
            add_owners(into.held[local], held);
        }
        for (const auto& [home, guests] : other.guests) {
            add_owners(into.guests[home], guests);
        }
        for (const auto& [local, calls] : other.sent) {
            into.sent[local].insert(calls.begin(), calls.end());
        }
        for (auto one = into.passed.begin(); one != into.passed.end();) {
            auto const found = other.passed.find(one->first);
            std::set<HomeCall> common;
            if (found != other.passed.end()) {
                std::set_intersection(one->second.begin(), one->second.end(), found->second.begin(),
                                      found->second.end(), std::inserter(common, common.begin()));
            }
            one->second = std::move(common);
            one = one->second.empty() ? into.passed.erase(one) : std::next(one);
        }
        into.replaced.insert(other.replaced.begin(), other.replaced.end());
        into.replaced_parts.insert(other.replaced_parts.begin(), other.replaced_parts.end());
        keep_common(into.moved, other.moved);
        keep_common(into.taken_out, other.taken_out);
        keep_common(into.given_on, other.given_on);
        // An object that one path leaves moved from stays moved from: the joined
        // history reads each path, so a call builds the object again only on the
        // paths that make it (the moves).
        for (const auto& [place, head] : other.moved_from) {
            auto const known = into.moved_from.find(place);
            if (known == into.moved_from.end()) {
                into.moved_from.emplace(place, head);
            } else if (known->second != head) {
                HistoryNode node;
                node.kind = HistoryKind::join;
                node.previous = known->second;
                node.other = head;
                known->second = add_history_node(std::move(node));
            }
        }
        keep_common(into.built, other.built);
        // A list with a different count on the two paths has no known count.
        for (auto count = into.counts.begin(); count != into.counts.end();) {
            auto const found = other.counts.find(count->first);
            bool const is_same = found != other.counts.end() && found->second == count->second;
            count = is_same ? std::next(count) : into.counts.erase(count);
        }
        if (into.ran < 0 || other.ran < 0) {
            into.ran = std::max(into.ran, other.ran);
        } else if (into.ran != other.ran) {
            RunNode node;
            node.kind = RunNode::Kind::join;
            node.other = other.ran;
            into.ran = add_run_node(std::move(node), into.ran);
        }
    }

    static void keep_common(std::set<int>& into, const std::set<int>& other) {
        for (auto one = into.begin(); one != into.end();) {
            one = other.count(*one) != 0 ? std::next(one) : into.erase(one);
        }
    }

    // True when the local LOCAL can still read LOAN at its end on the path of STATE: it holds the loan, and no event
    // emptied the local after it got the loan.
    static bool can_read_at_the_end(const FlowState& state, int local, int loan) {
        auto const held = state.loans.find(local);
        auto const emptied = state.emptied.find(local);
        bool const is_held = held != state.loans.end()
                          && std::find(held->second.begin(), held->second.end(), loan) != held->second.end();
        return is_held && (emptied == state.emptied.end() || emptied->second.count(loan) == 0);
    }

    // Joins the emptied locals of two paths, before the join of their loans: a loan that one path can still read at
    // the end of its local counts.  Complexity: the loans of the emptied locals.
    static void join_emptied(FlowState& into, const FlowState& other) {
        for (const auto& [local, loans] : other.emptied) {
            for (int const loan : loans) {
                if (!can_read_at_the_end(into, local, loan)) {
                    into.emptied[local].insert(loan);
                }
            }
        }
        for (auto& [local, loans] : into.emptied) {
            for (auto loan = loans.begin(); loan != loans.end();) {
                loan = can_read_at_the_end(other, local, *loan) ? loans.erase(loan) : std::next(loan);
            }
        }
    }

    // An event of the path leaves the local at PLACE empty, as a move out of it does, so its destructor reads no
    // borrow that the local holds now.  A class with a copy in place of a move keeps its members.
    void note_emptied(int place, tree held) {
        if (place == kNoPlace || places_.depth(place) != 0 || !has_complex_move(held)) {
            return;
        }
        int const local = root_id(place);
        auto const loans = state_.loans.find(local);
        if (loans != state_.loans.end()) {
            state_.emptied[local].insert(loans->second.begin(), loans->second.end());
        }
    }

    // The end of the scope of VARIABLE is a use of each object that its destructor reads: an
    // object behind a member, and an object that a closure in its bytes captures (the uses of
    // a destructor).  The use has the place of the variable.  Complexity: the member chains
    // and the loans of the variable, times the moved places.
    void use_by_destructor(tree variable) {
        tree const type = TREE_TYPE(variable);
        if (!reads_uses_ || !state_.is_reachable || state_.moved_from.empty() || DECL_NAME(variable) == NULL_TREE
            || !has_end(type)) {
            return;
        }
        std::vector<std::pair<int, tree>> parts;
        add_ended_parts(places_.root(variable), type, 0, parts);
        for (const auto& [part, ended] : parts) {
            use_by_part(variable, part, ended);
        }
    }

    // Adds the object at PLACE of the class TYPE to PARTS, and each base and member of it
    // whose destructor runs at its end.  The parts stand in the order of their ends: the
    // object, and then its members from the last one to the first one.  Complexity: the
    // members of the class to the depth kMemberDepth.
    void add_ended_parts(int place, tree type, std::size_t depth, std::vector<std::pair<int, tree>>& parts) {
        type = element_class(type);
        if (type == NULL_TREE || !CLASS_TYPE_P(type) || !COMPLETE_TYPE_P(type) || !has_end(type)
            || depth > kMemberDepth) {
            return;
        }
        parts.emplace_back(place, type);
        std::vector<tree> fields;
        for (tree field = TYPE_FIELDS(type); field != NULL_TREE; field = DECL_CHAIN(field)) {
            if (TREE_CODE(field) == FIELD_DECL && CLASS_TYPE_P(strip_array_types(TREE_TYPE(field)))) {
                fields.push_back(field);
            }
        }
        for (auto field = fields.rbegin(); field != fields.rend(); ++field) {
            add_ended_parts(places_.field(place, *field), TREE_TYPE(*field), depth + 1, parts);
        }
    }

    // The part of VARIABLE at OBJECT of the class TYPE ends (use_by_destructor).  An implicit
    // destructor uses nothing itself.
    void use_by_part(tree variable, int object, tree type) {
        if (CLASSTYPE_DESTRUCTOR(type) == NULL_TREE || DECL_ARTIFICIAL(CLASSTYPE_DESTRUCTOR(type))) {
            return;
        }
        MovedUse use;
        use.location = DECL_SOURCE_LOCATION(variable);
        std::string const suffix = " in the destructor of " + identifier_text(DECL_NAME(variable));
        Taking const runner = taking_of_parameter(CLASSTYPE_DESTRUCTOR(type), 0, type);
        for (const std::vector<tree>& chain : member_chains(type)) {
            int const member = place_of_chain(object, chain);
            for (int pointee : member_pointees(member)) {
                use.name = places_.text(pointee) + suffix;
                use.below = field_path(object, member);
                use.below.push_back(kPointeeStep);
                read_by_body(pointee, runner, HistoryRead{}, use);
                MoveEvent move;
                move.location = use.location;
                move.text = "the end of the scope of " + places_.text(object) + ", whose destructor can move it";
                move.taking = runner;
                move.pointee = use.below;
                take_behind(pointee, std::move(move));
            }
        }
        auto const held = state_.loans.find(static_cast<int>(DECL_UID(variable)));
        if (held == state_.loans.end()) {
            return;
        }
        const TypeSet& own = inline_types(type);
        for (int index : std::vector<int>{held->second}) {
            Loan const loan = loans_[index];
            if (loan.source == LoanSource::capture && loan.place != kNoPlace
                && std::binary_search(own.begin(), own.end(), loan.closure)) {
                use.name = places_.text(loan.place) + suffix;
                use.below.clear();
                use.runner = runner.callee;
                use.run_closure = loan.closure;
                Taking const reader = taking_of_capture(loan.closure, loan.field);
                read_by_body(loan.place, reader, HistoryRead{}, use);
                tree captured = places_.type(loan.place);
                captured = captured != NULL_TREE && is_indirect_type(captured) ? TREE_TYPE(captured) : captured;
                if (has_complex_move(captured)) {
                    MoveEvent move;
                    move.location = use.location;
                    move.text = "the end of the scope of " + places_.text(object) + ", whose destructor can move it";
                    move.taking = reader;
                    move.runner = runner.callee;
                    move.run_closure = loan.closure;
                    take_behind(loan.place, std::move(move));
                }
            }
        }
    }

    // The end of the scope of VARIABLE runs each closure of the caller that its destructor, or
    // the one of a member, runs (the reads of a capture).  Complexity: the members of the
    // class to the depth kMemberDepth.
    void run_by_destructor(tree variable) {
        tree const type = TREE_TYPE(variable);
        if (given_closures_.empty() || !CLASS_TYPE_P(type) || !has_end(type) || closures_in(type).empty()) {
            return;
        }
        std::vector<std::pair<int, tree>> parts;
        add_ended_parts(places_.root(variable), type, 0, parts);
        for (const auto& [part, ended] : parts) {
            Argument object;
            object.held = ended;
            if (CLASSTYPE_DESTRUCTOR(ended) != NULL_TREE) {
                note_runs(CLASSTYPE_DESTRUCTOR(ended), NULL_TREE, {object});
            }
        }
    }

    // The destructor of each local of BLOCK can end the object of a borrow that the local
    // holds, as a guard does that clears a list at the end of its scope.  So the end of the
    // local is a call of the destructor, and then of the one of each member and base, and
    // the bodies of the unit judge them.  A member gets the loans that it can have, and where
    // the local does not tell its members, it gets all of them (fail closed).
    // The locals end in the reverse order of their declarations.
    void run_guards(tree block) {
        std::vector<tree> variables;
        for (tree variable = BIND_EXPR_VARS(block); variable != NULL_TREE; variable = DECL_CHAIN(variable)) {
            variables.push_back(variable);
        }
        std::reverse(variables.begin(), variables.end());
        for (tree variable : variables) {
            if (!VAR_P(variable) || TREE_STATIC(variable) || DECL_EXTERNAL(variable)) {
                continue;
            }
            run_guard(variable);
            end_variable(variable);
        }
    }

    // The destructors of the local VARIABLE and of its parts run (run_guards).
    void run_guard(tree variable) {
        use_by_destructor(variable);
        run_by_destructor(variable);
        auto const held = state_.loans.find(static_cast<int>(DECL_UID(variable)));
        if (held == state_.loans.end()) {
            return;
        }
        std::vector<std::pair<int, tree>> parts;
        add_ended_parts(places_.root(variable), TREE_TYPE(variable), 0, parts);
        bool const has_known_members = tells_members(variable);
        for (const auto& [part, ended] : parts) {
            tree const destructor = CLASSTYPE_DESTRUCTOR(ended);
            // A destructor that the compiler writes ends nothing itself, and its members stand in the list too.
            bool const is_plain_part = destructor != NULL_TREE && places_.depth(part) >= 1
                                    && !user_provided_p(destructor) && !ends_only_elements(ended);
            if (destructor == NULL_TREE || is_plain_part) {
                continue;
            }
            bool const is_known = has_known_members && places_.depth(part) >= 1;
            tree const member = is_known ? places_.decl(places_.ancestor(part, 1)) : NULL_TREE;
            CallFacts facts;
            facts.callee = destructor;
            Argument guard;
            guard.held = ended;
            guard.loans = loans_of_member_of(held->second, member);
            if (!is_inside_container(part)) {
                // The end of a part before this one can give the loans new numbers.
                std::vector<int> readable;
                std::copy_if(held->second.begin(), held->second.end(), std::back_inserter(readable),
                             [&](int loan) { return can_read_at_the_end(state_, held->first, loan); });
                read_by_destructor(variable, reading_destructor(ended), loans_of_member_of(readable, member));
            }
            end_borrowed_objects(facts, guard, 0);
        }
    }

    // True when the class of an object around PLACE ends only its elements.  Then the destructor of that object stands
    // for each one inside of it, which reads the own storage.  Complexity: linear in the steps of the place.
    bool is_inside_container(int place) const {
        for (int around = places_.parent(place); around != kNoPlace; around = places_.parent(around)) {
            tree const type = element_class(places_.type(around));
            if (type != NULL_TREE && CLASS_TYPE_P(type) && ends_only_elements(type)) {
                return true;
            }
        }
        return false;
    }

    // The destructor DESTRUCTOR of a part of VARIABLE can read each borrow of LOANS, as an object that writes its
    // last record at its end does.  So the end of the scope is a use of a loan that ended before, at the place of
    // the variable.  The end of the unit knows which borrows the body reads (keep_read_ends).
    void read_by_destructor(tree variable, tree destructor, const std::vector<int>& loans) {
        if (!reads_uses_ || !state_.is_reachable || DECL_NAME(variable) == NULL_TREE || destructor == NULL_TREE) {
            return;
        }
        note_declared_reads(destructor);
        location_t const outer = std::exchange(location_, DECL_SOURCE_LOCATION(variable));
        std::string const name = "the destructor of " + identifier_text(DECL_NAME(variable));
        for (int const loan : loans) {
            // A pointer to bytes can name each object.  So when only the types tell that a call carried the borrow on,
            // they tell nothing of the owner of a mapping.
            bool const is_known = !loans_[loan].is_guess || !loans_[loan].is_erased;
            auto const ended = state_.ended.find(loan);
            if (!is_known || ended == state_.ended.end() || ended->second.empty()) {
                continue;
            }
            record_use(name, loan, std::vector<int>{ended->second}, static_cast<int>(DECL_UID(variable)), destructor);
        }
        location_ = outer;
    }

    // Ends the object of the local VARIABLE.  A reference and a variable of the front end, as the hidden cursor
    // of a range loop, have no object whose end counts.
    void end_variable(tree variable) {
        bool const is_hidden = DECL_DECOMPOSITION_P(variable) && DECL_DECOMP_IS_BASE(variable);
        if ((is_hidden || (!DECL_ARTIFICIAL(variable) && DECL_NAME(variable) != NULL_TREE))
            && TREE_CODE(TREE_TYPE(variable)) != REFERENCE_TYPE && !DECL_HAS_VALUE_EXPR_P(variable)) {
            int const place = places_.root(variable);
            end_loans(place, make_end(EndKind::scope, place), TREE_TYPE(variable), NULL_TREE);
        }
    }

    // Ends the scope of each variable of BLOCK.  Each name ends, so it holds no loan after the scope.
    void end_scope(tree block) {
        run_guards(block);
        for (tree variable = BIND_EXPR_VARS(block); variable != NULL_TREE; variable = DECL_CHAIN(variable)) {
            if (VAR_P(variable) && !TREE_STATIC(variable) && !DECL_EXTERNAL(variable)) {
                state_.loans.erase(static_cast<int>(DECL_UID(variable)));
                state_.emptied.erase(static_cast<int>(DECL_UID(variable)));
            }
        }
    }

    // Jumps out of the loop or of the switch TARGET.
    void jump(JumpTarget& target, bool is_break) {
        if (!state_.is_reachable) {
            return;
        }
        FlowState const here = state_;
        for (std::size_t index = scopes_.size(); index > target.scopes; --index) {
            end_scope(scopes_[index - 1]);
        }
        (is_break ? target.breaks : target.continues).push_back(state_);
        state_ = here;
        state_.is_reachable = false;
    }

    void walk_statement(tree node) {
        if (node == NULL_TREE || node == error_mark_node || is_past_bound_) {
            return;
        }
        switch (TREE_CODE(node)) {
            case STATEMENT_LIST:
                for (tree_stmt_iterator item = tsi_start(node); !tsi_end_p(item); tsi_next(&item)) {
                    walk_statement(tsi_stmt(item));
                }
                return;
            case BIND_EXPR:
                scopes_.push_back(node);
                walk_statement(BIND_EXPR_BODY(node));
                scopes_.pop_back();
                end_scope(node);
                return;
            case DECL_EXPR:
                walk_declaration(DECL_EXPR_DECL(node));
                return;
            case IF_STMT:
                walk_branches(IF_COND(node), THEN_CLAUSE(node), ELSE_CLAUSE(node));
                return;
            case FOR_STMT:
                walk_statement(FOR_INIT_STMT(node));
                walk_loop(FOR_COND(node), FOR_BODY(node), FOR_EXPR(node), false);
                return;
            case WHILE_STMT:
                walk_loop(WHILE_COND(node), WHILE_BODY(node), NULL_TREE, false);
                return;
            case DO_STMT:
                walk_loop(DO_COND(node), DO_BODY(node), NULL_TREE, true);
                return;
            case SWITCH_STMT:
                walk_switch(node);
                return;
            case CASE_LABEL_EXPR:
                if (!jumps_.empty()) {
                    JumpTarget& target = jumps_.back();
                    target.has_default = target.has_default || CASE_LOW(node) == NULL_TREE;
                    join(state_, target.entry);
                }
                return;
            case RETURN_EXPR:
                walk_expression(TREE_OPERAND(node, 0));
                if (state_.is_reachable) {
                    for (std::size_t index = scopes_.size(); index > 0; --index) {
                        run_guards(scopes_[index - 1]);
                    }
                    note_refused_exit(TREE_OPERAND(node, 0));
                    leave();
                }
                state_.is_reachable = false;
                return;
            case BREAK_STMT:
                if (!jumps_.empty()) {
                    jump(jumps_.back(), true);
                }
                return;
            case CONTINUE_STMT:
                for (std::size_t index = jumps_.size(); index > 0; --index) {
                    if (jumps_[index - 1].is_loop) {
                        jump(jumps_[index - 1], false);
                        break;
                    }
                }
                return;
            case LABEL_EXPR:
                state_.is_reachable = true;
                return;
            case CLEANUP_STMT:
                walk_statement(CLEANUP_BODY(node));
                return;
            case EXPR_STMT:
                walk_expression(EXPR_STMT_EXPR(node));
                return;
            case TRY_BLOCK:
                walk_statement(TRY_STMTS(node));
                return;
            case USING_STMT:
                return;
            default:
                break;
        }
        if (STATEMENT_CLASS_P(node)) {
            for (int index = 0; index < TREE_OPERAND_LENGTH(node); ++index) {
                walk_statement(TREE_OPERAND(node, index));
            }
            return;
        }
        walk_expression(node);
    }

    void walk_declaration(tree decl) {
        if (VAR_P(decl) && !TREE_STATIC(decl) && !state_.moved_from.empty()) {
            note_built(places_.root(decl));
        }
        if (VAR_P(decl) && !TREE_STATIC(decl)) {
            start_count(decl);
        }
        if (!VAR_P(decl) || TREE_STATIC(decl) || DECL_INITIAL(decl) == NULL_TREE
            || DECL_INITIAL(decl) == error_mark_node) {
            return;
        }
        tree value = DECL_INITIAL(decl);
        // The copy of an element of a range loop reads the cursor of the loop.
        bool const outer = std::exchange(reads_cursors_, !DECL_ARTIFICIAL(decl) && !holds_borrow(TREE_TYPE(decl)));
        walk_expression(value);
        reads_cursors_ = outer;
        end_trivial_move(value, places_.root(decl));
        transfer_temporary(value, places_.root(decl));
        store_local(decl, value);
        note_parameter_copies(places_.root(decl), value);
    }

    // The path goes on where CONDITION gave VALUE (the refused calls).  Complexity: linear in
    // the nodes of the condition, times the moved places.
    void assume(tree condition, bool value) {
        tree const node = strip_value(condition);
        if (node == NULL_TREE || state_.moved_from.empty()) {
            return;
        }
        switch (TREE_CODE(node)) {
            case TRUTH_NOT_EXPR:
                assume(TREE_OPERAND(node, 0), !value);
                return;
            case TRUTH_ANDIF_EXPR:
            case TRUTH_ORIF_EXPR:
                if (value == (TREE_CODE(node) == TRUTH_ANDIF_EXPR)) {
                    assume(TREE_OPERAND(node, 0), value);
                    assume(TREE_OPERAND(node, 1), value);
                }
                return;
            case CALL_EXPR:
                if (!value) {
                    refuse(node);
                }
                return;
            default:
                return;
        }
    }

    // The call CALL gave false, so its newest event on each place counts only at the exits of
    // the body that can give false.  A try_ door keeps an argument by an rvalue reference
    // when it gives false.  Complexity: linear in the moved places.
    void refuse(tree call) {
        auto const nodes = nodes_of_calls_.find(call);
        if (nodes == nodes_of_calls_.end()) {
            return;
        }
        bool const is_try = is_try_door(cp_get_callee_fndecl_nofold(call));
        std::map<int, int> heads;
        for (const auto& [place, head] : state_.moved_from) {
            // The object of a member function is no argument of the door.
            tree const root = places_.root_decl(place);
            bool const is_own_object =
                root != closure_object_ && is_object_parameter(root) && is_whole_of_caller(place);
            int const refused = refused_head(head, nodes->second, is_try && !is_own_object);
            if (refused >= 0) {
                heads.emplace(place, refused);
            }
        }
        state_.moved_from = std::move(heads);
    }

    // The history at HEAD where the call that made NODES gave false, or -1 when it has no
    // event.  With KEEPS_ARGUMENT, an event that counts for the effect only is none then.  A
    // join after the call, as a && makes one, keeps its two paths.  Complexity: the joins
    // after the call.
    int refused_head(int head, std::pair<int, int> nodes, bool keeps_argument) {
        if (head < nodes.first) {
            return head;
        }
        HistoryNode node = history_nodes[static_cast<std::size_t>(head)];
        if (head >= nodes.second) {
            if (node.kind != HistoryKind::join) {
                return head;
            }
            HistoryNode joined;
            joined.kind = HistoryKind::join;
            joined.previous = refused_head(node.previous, nodes, keeps_argument);
            joined.other = refused_head(node.other, nodes, keeps_argument);
            return std::min(joined.previous, joined.other) < 0 ? std::max(joined.previous, joined.other)
                                                               : add_history_node(std::move(joined));
        }
        if (node.kind != HistoryKind::event || !node.event.is_call) {
            return head;
        }
        if (keeps_argument && node.event.is_effect_only) {
            return node.previous;
        }
        node.event.taking.is_refused = true;
        return add_history_node(std::move(node));
    }

    // Joins the path where CONDITION gave VALUE to INTO, and goes on with the state before it.
    void join_assumed(FlowState& into, tree condition, bool value) {
        std::map<int, int> const heads = state_.moved_from;
        assume(condition, value);
        join(into, state_);
        state_.moved_from = heads;
    }

    // An exit of a function with the result bool gives RETURNED.  Keeps the history of each
    // place there when the exit gives false.  An exit that gives true keeps none (the
    // refused calls).  Complexity: linear in the moved places.
    void note_refused_exit(tree returned) {
        if (state_.moved_from.empty() || TREE_CODE(TREE_TYPE(TREE_TYPE(function_))) != BOOLEAN_TYPE) {
            return;
        }
        tree value = strip_value(returned);
        if (value != NULL_TREE && (TREE_CODE(value) == INIT_EXPR || TREE_CODE(value) == MODIFY_EXPR)) {
            value = strip_value(TREE_OPERAND(value, 1));
        }
        if (value != NULL_TREE && integer_nonzerop(value)) {
            return;
        }
        std::map<int, int> const heads = state_.moved_from;
        assume(value, false);
        for (const auto& [place, head] : heads) {
            auto const kept = state_.moved_from.find(place);
            if (kept != state_.moved_from.end()) {
                refused_heads[head].insert(kept->second);
            }
        }
        state_.moved_from = heads;
    }

    void walk_branches(tree condition, tree first, tree second) {
        walk_expression(condition);
        // The condition of an if constexpr or of an if consteval is a constant.
        tree value = condition != NULL_TREE ? tree_strip_any_location_wrapper(condition) : NULL_TREE;
        if (value != NULL_TREE && (integer_nonzerop(value) || integer_zerop(value))) {
            walk_statement(integer_nonzerop(value) ? first : second);
            return;
        }
        FlowState const entry = state_;
        assume(condition, true);
        walk_statement(first);
        FlowState const after = std::exchange(state_, entry);
        assume(condition, false);
        walk_statement(second);
        join(state_, after);
    }

    // True when STEP is the step of a range loop, and after it the hidden cursor names no element.  A member
    // with the annotation empties_holder of foundation/Linear.h states that, so the loop has at most one turn.
    static bool is_last_step(tree step) {
        tree const call = step != NULL_TREE ? strip_value(step) : NULL_TREE;
        if (call == NULL_TREE || TREE_CODE(call) != CALL_EXPR || call_expr_nargs(call) != 1
            || !is_empties_holder_door(cp_get_callee_fndecl_nofold(call))) {
            return false;
        }
        tree const cursor = object_of(CALL_EXPR_ARG(call, 0));
        return cursor != NULL_TREE && VAR_P(cursor) && DECL_ARTIFICIAL(cursor);
    }

    // A loop: two passes, so a use reads an end of the pass before.  A state leaves
    // the loop where its condition is false and at each break.
    void walk_loop(tree condition, tree body, tree step, bool is_condition_last) {
        FlowState head = state_;
        FlowState exits;
        exits.is_reachable = false;
        // A do-while loop with a false condition, as the body of a macro, runs its
        // body one time.  A range loop over an Option runs it at most one time.
        tree const value = condition != NULL_TREE ? tree_strip_any_location_wrapper(condition) : NULL_TREE;
        bool const is_macro_body = is_condition_last && value != NULL_TREE && integer_zerop(value);
        int const passes = is_macro_body || is_last_step(step) ? 1 : 2;
        for (int pass = 0; pass < passes; ++pass) {
            state_ = head;
            if (!is_condition_last) {
                walk_expression(condition);
                if (!is_always_true(condition)) {
                    join_assumed(exits, condition, false);
                    assume(condition, true);
                }
            }
            jumps_.push_back(JumpTarget{});
            jumps_.back().is_loop = true;
            jumps_.back().scopes = scopes_.size();
            walk_statement(body);
            JumpTarget const target = std::move(jumps_.back());
            jumps_.pop_back();
            for (const FlowState& jumped : target.continues) {
                join(state_, jumped);
            }
            walk_expression(step);
            if (is_condition_last) {
                walk_expression(condition);
                if (!is_always_true(condition)) {
                    join_assumed(exits, condition, false);
                    assume(condition, true);
                }
            }
            for (const FlowState& jumped : target.breaks) {
                join(exits, jumped);
            }
            join(head, state_);
        }
        if (!is_condition_last && !is_always_true(condition)) {
            state_ = head;
            walk_expression(condition);
            join_assumed(exits, condition, false);
        }
        state_ = exits;
    }

    void walk_switch(tree node) {
        walk_expression(SWITCH_STMT_COND(node));
        jumps_.push_back(JumpTarget{});
        jumps_.back().scopes = scopes_.size();
        jumps_.back().entry = state_;
        state_.is_reachable = false;
        walk_statement(SWITCH_STMT_BODY(node));
        JumpTarget const target = std::move(jumps_.back());
        jumps_.pop_back();
        for (const FlowState& jumped : target.breaks) {
            join(state_, jumped);
        }
        if (!target.has_default && !SWITCH_STMT_ALL_CASES_P(node)) {
            join(state_, target.entry);
        }
    }

    // ── The expressions ──

    // The mark of the object of an access, which the end of a node of the walk
    // gives back (the parts of the moves).
    struct AccessMark {
        bool& is_base;
        tree& decl;
        bool const outer_base = is_base;
        tree const outer_decl = decl;

        ~AccessMark() {
            is_base = outer_base;
            decl = outer_decl;
        }
    };

    // True when NODE can stand in a chain of member accesses, elements,
    // dereferences and conversions down to a name.
    static bool is_access_chain(tree node) {
        switch (TREE_CODE(node)) {
            case VAR_DECL:
            case PARM_DECL:
            case COMPONENT_REF:
            case ARRAY_REF:
            case INDIRECT_REF:
            case NOP_EXPR:
            case CONVERT_EXPR:
            case VIEW_CONVERT_EXPR:
            case NON_LVALUE_EXPR:
                return true;
            default:
                return false;
        }
    }

    // Reads the name of the object of the access NODE to a member, as a use of this member alone (the
    // loans of a member).  Returns false when no name is the object.
    bool read_member(tree node) {
        tree const operand = TREE_OPERAND(node, 0);
        tree object = strip_value(operand);
        if (object != NULL_TREE && TREE_CODE(object) == INDIRECT_REF
            && TREE_CODE(TREE_TYPE(TREE_OPERAND(object, 0))) == REFERENCE_TYPE) {
            object = strip_value(TREE_OPERAND(object, 0));
        }
        if (object == NULL_TREE || (!VAR_P(object) && TREE_CODE(object) != PARM_DECL)) {
            return false;
        }
        if (EXPR_P(operand) && EXPR_HAS_LOCATION(operand)) {
            location_ = EXPR_LOCATION(operand);
        }
        bool const outer = std::exchange(is_access_base_, true);
        read_name(object, TREE_OPERAND(node, 1));
        is_access_base_ = outer;
        return true;
    }

    void walk_expression(tree node) {
        if (node == NULL_TREE || node == error_mark_node || TYPE_P(node) || is_past_bound_) {
            return;
        }
        if (EXPR_P(node) && EXPR_HAS_LOCATION(node)) {
            location_ = EXPR_LOCATION(node);
        }
        // The walk of a call reads no name of its callee, so this is no direct call.
        if (tree const function = function_value(node)) {
            note_function_value(function);
        }
        // Only a chain of accesses keeps the mark of the object of an access.
        AccessMark const mark{is_access_base_, access_base_decl_};
        if (!is_access_chain(node)) {
            is_access_base_ = false;
            access_base_decl_ = NULL_TREE;
        }
        tree const slot = std::exchange(result_slot_, NULL_TREE);
        switch (TREE_CODE(node)) {
            case VAR_DECL:
            case PARM_DECL:
                read_name(node);
                return;
            case CALL_EXPR:
            case AGGR_INIT_EXPR:
                // The object behind the door of a borrow, as *ref, is a use of
                // that object when no access reads a part of it.
                if (TREE_CODE(node) == CALL_EXPR && !mark.outer_base
                    && (is_target_door(node) || named_part_index_of(cp_get_callee_fndecl_nofold(node)) >= 0)) {
                    read_door_object(node);
                }
                result_slot_ = slot;
                walk_call(node);
                return;
            case INIT_EXPR:
            case MODIFY_EXPR:
                walk_store(node);
                return;
            case TARGET_EXPR:
                result_slot_ = TARGET_EXPR_SLOT(node);
                walk_expression(TARGET_EXPR_INITIAL(node));
                result_slot_ = NULL_TREE;
                if (TARGET_EXPR_SLOT(node) != NULL_TREE && DECL_P(TARGET_EXPR_SLOT(node))) {
                    name_pointer_slot(TARGET_EXPR_SLOT(node), TARGET_EXPR_INITIAL(node));
                    end_trivial_move(TARGET_EXPR_INITIAL(node), places_.root(TARGET_EXPR_SLOT(node)));
                    transfer_temporary(TARGET_EXPR_INITIAL(node), places_.root(TARGET_EXPR_SLOT(node)));
                    // An empty object has no byte that a borrow can read.
                    tree const type = TREE_TYPE(TARGET_EXPR_SLOT(node));
                    if (has_end(type) || !is_empty_class(type)) {
                        temporaries_.push_back(TARGET_EXPR_SLOT(node));
                    }
                }
                return;
            case CLEANUP_POINT_EXPR: {
                std::vector<tree> outer = std::exchange(temporaries_, {});
                walk_expression(TREE_OPERAND(node, 0));
                end_temporaries();
                temporaries_ = std::move(outer);
                return;
            }
            case COND_EXPR:
                walk_branches(TREE_OPERAND(node, 0), TREE_OPERAND(node, 1), TREE_OPERAND(node, 2));
                return;
            case COMPOUND_EXPR: {
                // The address that a placement new takes is no use of a moved-from
                // object: the new writes the storage and reads no object there, and
                // the constructor through its result builds the object again (the
                // moves).  The front end keeps that address in the slot of a
                // temporary before the call of the new.
                std::vector<tree> const operands = comma_operands(node);
                for (std::size_t index = 0; index < operands.size(); ++index) {
                    bool const outer =
                        std::exchange(is_unread_object_, is_unread_object_ || is_placement_address(operands, index));
                    walk_expression(operands[index]);
                    is_unread_object_ = outer;
                }
                return;
            }
            case TRUTH_ANDIF_EXPR:
            case TRUTH_ORIF_EXPR: {
                walk_expression(TREE_OPERAND(node, 0));
                FlowState const entry = state_;
                assume(TREE_OPERAND(node, 0), TREE_CODE(node) == TRUTH_ANDIF_EXPR);
                walk_expression(TREE_OPERAND(node, 1));
                join(state_, entry);
                return;
            }
            case STMT_EXPR:
                walk_statement(STMT_EXPR_STMT(node));
                return;
            case CONVERT_EXPR:
            case NOP_EXPR:
                // A cast of a name to void reads nothing.
                if (VOID_TYPE_P(TREE_TYPE(node))) {
                    tree value = strip_value(TREE_OPERAND(node, 0));
                    if (value != NULL_TREE
                        && (DECL_P(value)
                            || (TREE_CODE(value) == INDIRECT_REF && DECL_P(strip_value(TREE_OPERAND(value, 0)))))) {
                        return;
                    }
                }
                walk_expression(TREE_OPERAND(node, 0));
                return;
            case BIND_EXPR:
            case STATEMENT_LIST:
            case DECL_EXPR:
            case RETURN_EXPR:
            case IF_STMT:
            case CLEANUP_STMT:
            case EXPR_STMT:
                walk_statement(node);
                return;
            case LAMBDA_EXPR:
            case SIZEOF_EXPR:
            case ALIGNOF_EXPR:
            case NOEXCEPT_EXPR:
            case REQUIRES_EXPR:
                return;
            case CONSTRUCTOR: {
                // The object that the initializer builds: the slot of a temporary, or the
                // member or base part that the initializer around this one gives.
                int const built_part = std::exchange(built_part_, kNoPlace);
                int const object = slot != NULL_TREE && DECL_P(slot) ? places_.root(slot) : built_part;
                bool const is_closure_slot = slot != NULL_TREE && DECL_P(slot) && is_closure_type(TREE_TYPE(node));
                if (is_closure_slot) {
                    state_.loans.erase(static_cast<int>(DECL_UID(slot)));
                }
                unsigned position = 0;
                tree field = NULL_TREE;
                tree value = NULL_TREE;
                FOR_EACH_CONSTRUCTOR_ELT(CONSTRUCTOR_ELTS(node), position, field, value) {
                    bool const is_member = object != kNoPlace && field != NULL_TREE && TREE_CODE(field) == FIELD_DECL;
                    int const member = is_member ? places_.field(object, field) : kNoPlace;
                    tree const inner = strip_value(value);
                    built_part_ = inner != NULL_TREE && TREE_CODE(inner) == CONSTRUCTOR ? member : kNoPlace;
                    // A capture by a reference reads nothing of its object (the moves).
                    bool const is_reference_capture = field != NULL_TREE && TREE_CODE(field) == FIELD_DECL
                                                   && is_capture_field(field)
                                                   && TREE_CODE(TREE_TYPE(field)) == REFERENCE_TYPE;
                    bool const outer = std::exchange(is_unread_object_, is_unread_object_ || is_reference_capture);
                    walk_expression(value);
                    is_unread_object_ = outer;
                    built_part_ = kNoPlace;
                    end_trivial_move(value, member);
                    transfer_temporary(value, member);
                    // A temporary closure holds the loans of a capture from here on, so the
                    // move of the owner into a later capture takes them along.
                    if (is_closure_slot && is_member) {
                        std::vector<int> const lent = loans_of_member(field, value, TREE_TYPE(node));
                        if (!lent.empty()) {
                            add_indices(state_.loans[static_cast<int>(DECL_UID(slot))], lent);
                        }
                    }
                }
                return;
            }
            case TREE_LIST:
                for (tree item = node; item != NULL_TREE; item = TREE_CHAIN(item)) {
                    walk_expression(TREE_VALUE(item));
                }
                return;
            case COMPONENT_REF:
            case ARRAY_REF:
                read_moved_part(node);
                if (!lenders_.empty()) {
                    read_lender(place_of_lvalue(node));
                }
                if (TREE_CODE(node) == COMPONENT_REF && read_member(node)) {
                    return;
                }
                break;
            default:
                break;
        }
        if (EXPR_P(node) || STATEMENT_CLASS_P(node)) {
            bool const is_access = TREE_CODE(node) == COMPONENT_REF || TREE_CODE(node) == ARRAY_REF;
            bool const outer_base = is_access_base_;
            if (BINARY_CLASS_P(node) || COMPARISON_CLASS_P(node)) {
                forget_unordered({TREE_OPERAND(node, 0), TREE_OPERAND(node, 1)});
            }
            for (int index = 0; index < TREE_OPERAND_LENGTH(node); ++index) {
                is_access_base_ = is_access ? index == 0 : outer_base;
                walk_expression(TREE_OPERAND(node, index));
            }
        }
    }

    // The names that the target of a store reads: the pointer of each dereference
    // and each index.
    void walk_target(tree target) {
        for (int depth = 0; target != NULL_TREE && depth < kTypeDepth; ++depth) {
            target = strip_value(target);
            if (target == NULL_TREE) {
                return;
            }
            switch (TREE_CODE(target)) {
                case COMPONENT_REF:
                    target = TREE_OPERAND(target, 0);
                    continue;
                case ARRAY_REF:
                    walk_expression(TREE_OPERAND(target, 1));
                    target = TREE_OPERAND(target, 0);
                    continue;
                case INDIRECT_REF:
                    walk_stored_pointer(TREE_OPERAND(target, 0));
                    return;
                case VAR_DECL:
                case PARM_DECL:
                case RESULT_DECL:
                    return;
                default:
                    walk_stored_pointer(target);
                    return;
            }
        }
    }

    // The pointer of the object that a store writes.  The object that the door of
    // a borrow gives there, as *ref, is the target of the store and no use of it
    // (the parts of the moves).
    void walk_stored_pointer(tree pointer) {
        bool const outer = std::exchange(is_access_base_, true);
        walk_expression(pointer);
        is_access_base_ = outer;
    }

    void walk_store(tree node) {
        tree target = TREE_OPERAND(node, 0);
        tree value = TREE_OPERAND(node, 1);
        // The store of a capture by a reference reads nothing of its object (the
        // moves).
        tree const member = strip_value(target);
        bool const is_reference_capture = member != NULL_TREE && TREE_CODE(member) == COMPONENT_REF
                                       && TREE_CODE(TREE_OPERAND(member, 1)) == FIELD_DECL
                                       && is_capture_field(TREE_OPERAND(member, 1))
                                       && TREE_CODE(TREE_TYPE(TREE_OPERAND(member, 1))) == REFERENCE_TYPE;
        bool const outer = std::exchange(is_unread_object_, is_unread_object_ || is_reference_capture);
        // The front end initializes a scalar with a store of its own, and not in its declaration.  So the
        // copy of an element of a range loop into a scalar reads the cursor of the loop here.
        bool const is_copy = TREE_CODE(node) == INIT_EXPR && member != NULL_TREE && VAR_P(member)
                          && !DECL_ARTIFICIAL(member) && !holds_borrow(TREE_TYPE(member));
        bool const outer_cursors = std::exchange(reads_cursors_, reads_cursors_ || is_copy);
        walk_expression(value);
        reads_cursors_ = outer_cursors;
        is_unread_object_ = outer;
        walk_target(target);
        int const place = place_of_lvalue(target);
        note_parameter_copies(place, value);
        note_stored(place, value, TREE_TYPE(target));
        if (member != NULL_TREE && TREE_CODE(member) == COMPONENT_REF && value != NULL_TREE
            && TREE_CODE(TREE_OPERAND(member, 1)) == FIELD_DECL && holds_borrow(TREE_TYPE(target))) {
            note_sibling_borrows(place, loans_of_member(TREE_OPERAND(member, 1), value, NULL_TREE));
            note_copied_member(place, copied_place(value));
        }
        end_trivial_move(value, place);
        // A clobber builds nothing: the clobber before the constructor of a
        // placement new starts the life of the storage, and the constructor builds
        // the object after it reads its arguments (the moves).
        if (value == NULL_TREE || !TREE_CLOBBER_P(value)) {
            note_built(place);
        }
        if (TREE_CODE(node) == INIT_EXPR) {
            transfer_temporary(value, place);
        } else {
            end_loans(place, make_end(EndKind::assignment, place), TREE_TYPE(target), naming_local(target));
            note_ended(place, TREE_TYPE(target));
            note_state_store(target, place);
        }
        if (lender_at(place) >= 0) {
            store_in_lender(place, loans_of_value(value));
        }
        tree stripped = strip_value(target);
        if (stripped == NULL_TREE) {
            return;
        }
        if ((VAR_P(stripped) || TREE_CODE(stripped) == PARM_DECL) && !DECL_HAS_VALUE_EXPR_P(stripped)) {
            store_local(stripped, value);
        } else if (TREE_CODE(stripped) == COMPONENT_REF) {
            store_member(stripped, value);
            bool const is_behind = place == kNoPlace || places_.has_dereference(place);
            if (is_behind && holds_borrow(TREE_TYPE(target))) {
                store_behind_borrow(lenders_behind(stripped, place, loans_at(stripped)), value, TREE_TYPE(target),
                                    loans_of_value(value));
            }
        } else if (TREE_CODE(stripped) == INDIRECT_REF
                   && place_through_pointer(TREE_OPERAND(stripped, 0)) != kNoPlace) {
            store_through_pointer(place, loans_of_value(value));
        }
    }

    // A store to a pointer of the state of an owner replaces the storage behind the
    // owner.  It is an effect only: the body that writes the state is of the owner,
    // and its own pointers can keep the storage.  The constructor of the owner has no
    // storage to replace.
    void note_state_store(tree target, int place) {
        tree stripped = strip_value(target);
        if (stripped == NULL_TREE || TREE_CODE(stripped) != COMPONENT_REF || place == kNoPlace
            || DECL_CONSTRUCTOR_P(function_)) {
            return;
        }
        tree field = TREE_OPERAND(stripped, 1);
        if (TREE_CODE(field) != FIELD_DECL || !holds_pointer(TREE_TYPE(field))) {
            return;
        }
        TypeSet owners;
        tree object = stripped;
        for (int depth = 0; object != NULL_TREE && depth < kTypeDepth; ++depth) {
            object = strip_value(object);
            if (object == NULL_TREE) {
                break;
            }
            add_releasing_classes(element_class(TREE_TYPE(object)), owners);
            if (!owners.empty()) {
                break;
            }
            if (TREE_CODE(object) == COMPONENT_REF || TREE_CODE(object) == ARRAY_REF
                || TREE_CODE(object) == INDIRECT_REF) {
                object = TREE_OPERAND(object, 0);
                if (is_indirect_type(TREE_TYPE(object)) && TREE_CODE(strip_value(object)) != COMPONENT_REF) {
                    add_releasing_classes(element_class(TREE_TYPE(TREE_TYPE(object))), owners);
                }
            } else if (VAR_P(object) && state_.names.count(static_cast<int>(DECL_UID(object))) != 0) {
                add_owners_above(state_.names[static_cast<int>(DECL_UID(object))], owners);
                break;
            } else {
                break;
            }
        }
        note_ended(place, owners);
    }

    // Adds the innermost owner that holds the object at PLACE to OWNERS.
    void add_owners_above(int place, TypeSet& owners) {
        for (int step = place; step != kNoPlace && owners.empty(); step = places_.parent(step)) {
            tree decl = places_.decl(step);
            tree type = decl != NULL_TREE ? TREE_TYPE(decl) : NULL_TREE;
            if (is_indirect_type(type)) {
                type = TREE_TYPE(type);
            }
            add_releasing_classes(element_class(type), owners);
            if (owners.empty() && decl != NULL_TREE && TREE_CODE(decl) == FIELD_DECL) {
                add_releasing_classes(element_class(DECL_CONTEXT(decl)), owners);
            }
        }
    }

    // True when an object of TYPE is a pointer or holds one.
    static bool holds_pointer(tree type) {
        type = element_class(type);
        if (type == NULL_TREE || is_indirect_type(type)) {
            return type != NULL_TREE;
        }
        if (!RECORD_OR_UNION_TYPE_P(type) || !COMPLETE_TYPE_P(type)) {
            return false;
        }
        for (tree field = TYPE_FIELDS(type); field != NULL_TREE; field = DECL_CHAIN(field)) {
            if (TREE_CODE(field) == FIELD_DECL && holds_pointer(TREE_TYPE(field))) {
                return true;
            }
        }
        return false;
    }

    // Adds TYPE and its bases to OWNERS when one of them has a destructor that a
    // person wrote.
    static bool add_releasing_classes(tree type, TypeSet& owners) {
        if (type == NULL_TREE || !has_end(type) || keeps_its_blocks(type)) {
            return false;
        }
        tree destructor = CLASSTYPE_DESTRUCTOR(type);
        bool is_releasing = destructor != NULL_TREE && user_provided_p(destructor);
        for (tree field = TYPE_FIELDS(type); field != NULL_TREE; field = DECL_CHAIN(field)) {
            if (TREE_CODE(field) == FIELD_DECL && DECL_FIELD_IS_BASE(field)) {
                is_releasing = add_releasing_classes(element_class(TREE_TYPE(field)), owners) || is_releasing;
            }
        }
        if (is_releasing) {
            add_types(owners, TypeSet{TYPE_UID(type)});
        }
        return is_releasing;
    }

    // ── The calls ──

    // The places that a take of PLACE takes: PLACE, and the place of each loan of a
    // local that PLACE goes through.
    std::vector<int> taken_places(int place) {
        std::vector<int> found;
        if (place == kNoPlace) {
            return found;
        }
        found.push_back(place);
        // A place behind a member of a local that names more than one object takes
        // each of them (the members).
        for (int step = place; step != kNoPlace && places_.depth(step) > 1; step = places_.parent(step)) {
            if (is_member_object(step) && is_member_of_local(places_.parent(step))) {
                for (int pointee : member_pointees(places_.parent(step))) {
                    add_index(found, places_.rebase(place, step, pointee));
                }
                break;
            }
        }
        if (places_.depth(place) == 0 || places_.kind(places_.ancestor(place, 1)) != StepKind::dereference) {
            return found;
        }
        int const pointer = places_.ancestor(place, 1);
        auto known = state_.loans.find(root_id(place));
        if (known != state_.loans.end()) {
            for (int loan : known->second) {
                if (loans_[loan].place != kNoPlace) {
                    add_index(found, places_.rebase(place, pointer, loans_[loan].place));
                }
            }
        }
        return found;
    }

    // Adds to FOUND the places that a take of the object behind NODE takes (taken_places).
    // A conditional operator can give the object of each of its two arms.
    void add_arm_places(tree node, std::vector<int>& found) {
        tree chosen = strip_value(node);
        while (chosen != NULL_TREE && identity_call(chosen) != NULL_TREE) {
            chosen = strip_value(identity_argument(chosen));
        }
        if (chosen == NULL_TREE || TREE_CODE(chosen) != COND_EXPR || TREE_OPERAND(chosen, 1) == NULL_TREE) {
            add_indices(found, taken_places(place_of_pointee(node)));
            return;
        }
        add_arm_places(TREE_OPERAND(chosen, 1), found);
        add_arm_places(TREE_OPERAND(chosen, 2), found);
    }

    // Moves the assumed loans of ARGUMENT to a list of their own.  The body does not see if such a loan is
    // real, so it is no fact for a check of the arguments, but for the ends beside a borrow, where the order
    // in the callee gives a fact of this body (the order in a body).
    void keep_assumed_apart(Argument& argument) const {
        auto const first = std::stable_partition(argument.loans.begin(), argument.loans.end(),
                                                 [&](int loan) { return !is_assumed(loan); });
        argument.assumed.assign(first, argument.loans.end());
        argument.loans.erase(first, argument.loans.end());
    }

    Argument read_argument(tree node, tree parameter, bool is_consumed_object) {
        Argument argument;
        argument.node = node;
        argument.parameter = parameter;
        argument.held = is_indirect_type(parameter) ? TREE_TYPE(parameter) : parameter;
        tree object = object_of(node);
        argument.is_closure = object != NULL_TREE && is_closure_type(TREE_TYPE(object));
        if (is_indirect_type(parameter)) {
            argument.is_rvalue = is_consumed_object || is_rvalue_reference(parameter);
            argument.is_write = argument.is_rvalue || !is_const_target(parameter);
            argument.loans = loans_at(node);
            keep_assumed_apart(argument);
            add_arm_places(node, argument.places);
            argument.is_named = !argument.places.empty();
            if (argument.places.empty()) {
                for (int loan : argument.loans) {
                    if (loans_[loan].place != kNoPlace) {
                        add_index(argument.places, loans_[loan].place);
                    }
                }
            }
            argument.through = naming_local(node);
            argument.is_borrow = !argument.is_closure && !argument.is_rvalue && is_const_target(parameter)
                              && CLASS_TYPE_P(element_class(argument.held)) && holds_borrow(argument.held);
            return argument;
        }
        tree value = value_of_argument(node);
        argument.loans = loans_of_value(value);
        keep_assumed_apart(argument);
        argument.is_rvalue = has_end(parameter);
        argument.is_write = argument.is_rvalue;
        if (argument.is_rvalue) {
            // The object of the parameter holds the owner that the caller moves in.
            if (TREE_CODE(value) == TARGET_EXPR && TARGET_EXPR_SLOT(value) != NULL_TREE
                && DECL_P(TARGET_EXPR_SLOT(value))) {
                argument.places.push_back(places_.root(TARGET_EXPR_SLOT(value)));
            }
        }
        // A class that only holds a right in its bytes can hold a borrow beside it, so it counts as both.
        argument.is_borrow =
            !has_own_end(parameter) && !argument.is_closure && CLASS_TYPE_P(parameter) && holds_borrow(parameter);
        return argument;
    }

    void walk_call(tree call) {
        tree callee = cp_get_callee_fndecl_nofold(call);
        if (callee != NULL_TREE && TREE_CODE(callee) != FUNCTION_DECL) {
            callee = NULL_TREE;
        }
        tree const slot = TREE_CODE(call) == AGGR_INIT_EXPR ? AGGR_INIT_EXPR_SLOT(call) : result_slot_;
        result_slot_ = NULL_TREE;
        int const count = argument_count(call);
        bool const is_constructor = callee != NULL_TREE && DECL_CONSTRUCTOR_P(callee);
        bool const is_assignment = callee != NULL_TREE && DECL_ASSIGNMENT_OPERATOR_P(callee) && count == 2;
        bool const is_refill = is_refill_door(callee) && count >= 1;
        // The object of a state test, as is_bound() of a binding, is no use of a
        // moved-from or unbound object: the test reads only the state (the unbinds).
        bool const is_state_read = count >= 1 && is_state_test(callee);
        // The address of a placement new is no use either: the new writes the
        // storage and reads no object there, and the constructor through its
        // result builds the object again (the moves).
        bool const is_placement = count == 2 && is_placement_new(callee);
        bool const is_try = is_try_door(callee);
        location_t const here = EXPR_HAS_LOCATION(call) ? EXPR_LOCATION(call) : location_;
        if (callee == NULL_TREE) {
            walk_expression(callee_of(call));
        }
        tree const walked_type = type_of_callee(call, callee);
        tree walked_parameter = walked_type != NULL_TREE ? TYPE_ARG_TYPES(walked_type) : NULL_TREE;
        // A call with braces runs its arguments in their order.
        bool const is_ordered = TREE_CODE(call) == CALL_EXPR && CALL_EXPR_ORDERED_ARGS(call);
        if (!state_.counts.empty() && count > 1 && !is_ordered) {
            std::vector<tree> operands;
            for (int index = 0; index < count; ++index) {
                operands.push_back(argument_at(call, index));
            }
            forget_unordered(operands);
        }
        for (int index = 0; index < count; ++index) {
            tree const parameter_type = walked_parameter != NULL_TREE ? TREE_VALUE(walked_parameter) : NULL_TREE;
            walked_parameter = walked_parameter != NULL_TREE ? TREE_CHAIN(walked_parameter) : NULL_TREE;
            // The object of a refill door and the address of a placement new are no
            // use of a moved-from object, and the object of a parameter by value of a
            // try_ door is no named object (the moves).
            bool const outer =
                std::exchange(is_unread_object_, is_unread_object_ || ((is_refill || is_state_read) && index == 0)
                                                     || (is_placement && index == 1));
            tree const value = is_try && parameter_type != NULL_TREE && !is_indirect_type(parameter_type)
                                 ? object_of(argument_at(call, index))
                                 : NULL_TREE;
            bool const is_try_slot = value != NULL_TREE && TREE_CODE(value) == TARGET_EXPR
                                  && TARGET_EXPR_SLOT(value) != NULL_TREE && DECL_P(TARGET_EXPR_SLOT(value));
            if (is_try_slot) {
                try_slots_.push_back(TARGET_EXPR_SLOT(value));
            }
            // An argument by a reference that writes its object is no use when the
            // body of the call stores the whole object again (the moves).
            bool const is_target = !state_.moved_from.empty() && parameter_type != NULL_TREE
                                && is_indirect_type(parameter_type) && !is_rvalue_reference(parameter_type)
                                && !is_const_target(parameter_type) && has_complex_move(parameter_type);
            tree const outer_name =
                std::exchange(target_name_, is_target ? named_root(argument_at(call, index)) : NULL_TREE);
            tree const outer_door =
                std::exchange(target_door_, is_target ? object_of(argument_at(call, index)) : NULL_TREE);
            Taking const outer_target =
                std::exchange(target_, is_target ? taking_of_parameter(callee, static_cast<std::size_t>(index),
                                                                       TREE_TYPE(parameter_type))
                                                 : Taking{});
            // The target of an assignment is a store.
            if (is_assignment && index == 0) {
                walk_target(object_of(argument_at(call, index)));
            } else if (!is_built_object_argument(callee, index)) {
                walk_expression(argument_at(call, index));
            }
            target_name_ = outer_name;
            target_door_ = outer_door;
            target_ = outer_target;
            if (is_try_slot) {
                try_slots_.pop_back();
            }
            is_unread_object_ = outer;
        }
        location_ = here;
        int const first_node = static_cast<int>(history_nodes.size());
        if (is_identity_call(callee)) {
            return;
        }
        tree type = type_of_callee(call, callee);
        if (type == NULL_TREE) {
            return;
        }
        std::vector<Argument> arguments;
        tree parameter = TYPE_ARG_TYPES(type);
        for (int index = 0; index < count; ++index) {
            tree parameter_type = parameter != NULL_TREE ? TREE_VALUE(parameter) : NULL_TREE;
            parameter = parameter != NULL_TREE ? TREE_CHAIN(parameter) : NULL_TREE;
            if (parameter_type == NULL_TREE || VOID_TYPE_P(parameter_type) || is_built_object_argument(callee, index)) {
                arguments.emplace_back();
                continue;
            }
            if (!is_indirect_type(parameter_type)) {
                end_trivial_move(argument_at(call, index), kNoPlace);
            }
            arguments.push_back(
                read_argument(argument_at(call, index), parameter_type,
                              index == 0 && TREE_CODE(type) == METHOD_TYPE && FUNCTION_RVALUE_QUALIFIED(type)));
        }
        // A door of a part gives a reference to one part of its object, also when it
        // takes the object by an rvalue reference, so the call moves nothing (the parts).
        if (!arguments.empty() && arguments[0].is_rvalue && bound_part_index_of(callee) >= 0) {
            arguments[0].is_rvalue = false;
        }
        int built = kNoPlace;
        if (is_constructor && count >= 1) {
            built = TREE_CODE(call) == AGGR_INIT_EXPR ? (slot != NULL_TREE ? place_of_lvalue(slot) : kNoPlace)
                                                      : place_of_pointee(argument_at(call, 0));
        }
        check_ends_beside(callee, arguments);
        check_two_names(callee, arguments);
        end_numbers(callee, arguments,
                    (is_constructor || is_assignment) && is_number_owner_class(DECL_CONTEXT(callee)));
        CallFacts facts;
        facts.callee = callee;
        facts.result = is_constructor ? DECL_CONTEXT(callee) : TREE_TYPE(type);
        facts.built = built;
        facts.result_place = slot != NULL_TREE && DECL_P(slot) ? places_.root(slot) : kNoPlace;
        facts.is_constructor = is_constructor;
        facts.is_assignment = is_assignment;
        facts.is_copy = is_assignment && is_copy_of_class(callee);
        facts.is_body_call = callee != NULL_TREE && LAMBDA_FUNCTION_P(callee) && !arguments.empty()
                          && !arguments[0].places.empty() && parameter_index(arguments[0].places[0]) >= 0;
        for (std::size_t index = 0; index < arguments.size(); ++index) {
            take_argument(facts, arguments, index);
            note_member_calls(callee, arguments[index], index);
        }
        if (!arguments.empty() && is_unbind_door(callee)) {
            note_unbind(callee, arguments[0]);
        }
        if (!arguments.empty() && is_empties_holder_door(callee)) {
            drop_held_loans(arguments[0]);
        }
        if (!arguments.empty() && is_empties_door(callee)) {
            for (int const place : arguments[0].places) {
                note_emptied(place, arguments[0].held);
            }
        }
        if (!arguments.empty() && is_displacing_door(callee)) {
            note_displaced(callee, arguments[0]);
        }
        // An argument that keeps a moved object gets its loans after the call takes
        // the argument itself, so a change of its old value ends none of them.
        give_to_keepers(std::exchange(exchanges_, {}));
        if (!arguments.empty()) {
            change_count(callee, arguments[0]);
        }
        for (const KeptObject& kept : std::exchange(kept_objects_, {})) {
            transfer_loans(kept.from, kept.to, kept.type, NULL_TREE, MoveKind::whole, kept.homes, kept.is_carried,
                           kept.position);
            // An owner of the caller that the result can hold does not leave its place for
            // sure, so the effect of this body does not name it.
            if (kept.homes.empty()) {
                note_kept(kept.from, kept.to, kept.type);
            }
        }
        read_captures(arguments, 0, callee);
        ++calls_;
        std::set<std::pair<std::size_t, unsigned>> closures;
        for (std::size_t index = 0; index < arguments.size(); ++index) {
            for (int loan : arguments[index].loans) {
                if (loans_[loan].source == LoanSource::capture) {
                    take_capture(loan, arguments[index], static_cast<int>(index));
                    closures.emplace(index, loans_[loan].closure);
                }
            }
        }
        if (closures.size() > 1) {
            read_captures(arguments, calls_, callee);
        }
        note_runs(callee, facts.result, arguments);
        note_stores(facts, arguments);
        note_closure_stores(arguments);
        if (is_assignment && arguments.size() == 2) {
            for (int place : arguments[0].places) {
                note_stored(place, arguments[1].node, arguments[0].held);
                note_sibling_borrows(place, arguments[1].loans);
                note_copied_member(place, place_of_pointee(arguments[1].node));
            }
        }
        if (is_assignment) {
            store_assigned_object(facts, arguments);
        } else {
            store_built_object(call, slot, is_constructor);
        }
        if (is_refill) {
            note_built(place_of_pointee(argument_at(call, 0)));
        }
        int const last_node = static_cast<int>(history_nodes.size());
        if (last_node > first_node && TREE_CODE(TREE_TYPE(type)) == BOOLEAN_TYPE) {
            nodes_of_calls_.insert_or_assign(call, std::make_pair(first_node, last_node));
        }
        if (callee != NULL_TREE && TREE_THIS_VOLATILE(callee)) {
            state_.is_reachable = false;
        }
    }

    struct CallFacts {
        tree callee = NULL_TREE;
        tree result = NULL_TREE;
        int built = kNoPlace;
        int result_place = kNoPlace;
        bool is_constructor = false;
        bool is_assignment = false;
        bool is_copy = false;  // an assignment that copies or moves a value of its class
        bool is_body_call = false;  // a call of a closure that the function got by a parameter or a capture
    };

    // ── The ends beside a borrow ──

    // An object that one argument of a call binds: its place, the loan that gives
    // it, and whether the callee can write or end it through this argument.
    struct Binding {
        int place = kNoPlace;
        int loan = -1;
        bool is_write = false;
        bool is_capture = false;
        bool is_value = false;  // the object of a parameter by value, which got the owner
    };

    // The source of the value that a move constructor builds for a parameter by
    // value, or kNoPlace.
    int moved_source(tree node) {
        tree value = strip_value(value_of_argument(node));
        if (value != NULL_TREE && TREE_CODE(value) == TARGET_EXPR) {
            value = strip_value(TARGET_EXPR_INITIAL(value));
        }
        if (value == NULL_TREE || (TREE_CODE(value) != AGGR_INIT_EXPR && TREE_CODE(value) != CALL_EXPR)) {
            return kNoPlace;
        }
        tree constructor = cp_get_callee_fndecl_nofold(value);
        if (constructor == NULL_TREE || !DECL_CONSTRUCTOR_P(constructor) || argument_count(value) != 2) {
            return kNoPlace;
        }
        tree source = argument_at(value, 1);
        tree type = TREE_TYPE(source);
        if (type == NULL_TREE || !is_rvalue_reference(type)) {
            return kNoPlace;
        }
        return place_of_pointee(source);
    }

    // The objects that ARGUMENT binds.
    void add_bindings(const Argument& argument, std::vector<Binding>& out) {
        if (argument.parameter == NULL_TREE) {
            return;
        }
        // A CallRef stands for the closure that it runs, so it binds what the closure
        // captures.
        if (argument.is_closure || is_erased_call_class(element_class(argument.held))) {
            for (int loan : argument.loans) {
                if (loans_[loan].place != kNoPlace && loans_[loan].source == LoanSource::capture) {
                    out.push_back(Binding{loans_[loan].place, loan, loans_[loan].is_unique, true});
                }
            }
            return;
        }
        if (is_indirect_type(argument.parameter)) {
            for (int place : argument.places) {
                out.push_back(Binding{place, -1, argument.is_write, false});
                // A plain reference to an object behind an owner borrows this owner, as a capture of it does.
                if (argument.is_named && !owner_types_of(place).empty()) {
                    Loan behind;
                    behind.place = place;
                    behind.named = place;
                    behind.is_unique = argument.is_write;
                    out.push_back(Binding{place, add_loan(std::move(behind)), argument.is_write, false});
                }
            }
            for (int loan : argument.loans) {
                if (loans_[loan].place != kNoPlace) {
                    out.push_back(Binding{loans_[loan].place, loan, argument.is_write, false});
                }
            }
            return;
        }
        if (has_end(argument.parameter)) {
            int const source = moved_source(argument.node);
            if (source != kNoPlace) {
                out.push_back(Binding{source, -1, true, false});
            }
            for (int const place : argument.places) {
                out.push_back(Binding{place, -1, true, false, true});
            }
        }
        for (int loan : argument.loans) {
            if (loans_[loan].place != kNoPlace) {
                out.push_back(Binding{loans_[loan].place, loan, loans_[loan].is_unique, false});
            }
        }
    }

    // True when the argument at INDEX of the member function CALLEE, of the type PARAMETER, is a position of its
    // container of the standard library, as each one of erase() is.  The contract of the container reads the
    // position before the element ends.  The function must declare the iterator of the container.  A range that
    // a template takes is no such position, because the container reads it while it writes.
    static bool is_own_position(tree callee, int index, tree parameter) {
        tree const container =
            callee != NULL_TREE && DECL_OBJECT_MEMBER_FUNCTION_P(callee) ? DECL_CONTEXT(callee) : NULL_TREE;
        if (container == NULL_TREE || parameter == NULL_TREE || is_indirect_type(parameter)
            || TYPE_MAIN_DECL(container) == NULL_TREE || !is_std_scope(TYPE_MAIN_DECL(container))) {
            return false;
        }
        if (DECL_TEMPLATE_INFO(callee) != NULL_TREE) {
            tree const general = DECL_TEMPLATE_RESULT(most_general_template(DECL_TI_TEMPLATE(callee)));
            tree declared = TYPE_ARG_TYPES(TREE_TYPE(general));
            for (int at = 0; at < index && declared != NULL_TREE; ++at) {
                declared = TREE_CHAIN(declared);
            }
            if (declared == NULL_TREE || TREE_CODE(TREE_VALUE(declared)) == TEMPLATE_TYPE_PARM) {
                return false;
            }
        }
        for (const char* const name : {"const_iterator", "iterator"}) {
            tree const found = lookup_member(container, get_identifier(name), 0, true, tf_none);
            if (found != NULL_TREE && TREE_CODE(found) == TYPE_DECL
                && same_type_p(TYPE_MAIN_VARIANT(TREE_TYPE(found)), TYPE_MAIN_VARIANT(parameter))) {
                return true;
            }
        }
        return false;
    }

    // The callee can use the borrow BORROW of the argument at BORROW_INDEX after the
    // argument at WRITER_INDEX ends its object.  The use is at the call.  A plain
    // borrow gets the judge of a borrow through a capture too: a move of an owner of
    // the borrow changes it when the callee captures the parameter of the borrow in
    // a closure, which can read it while the owner is away.
    void note_end_beside(const Binding& borrow, const Argument& borrow_argument, std::size_t borrow_index,
                         const Binding& writer, const Argument& writer_argument, std::size_t writer_index,
                         tree callee) {
        End end = make_end(EndKind::call, writer.place);
        end.callee = callee;
        if (writer.is_capture) {
            end.is_closure = true;
            end.taking = taking_of_capture(loans_[writer.loan].closure, loans_[writer.loan].field);
        } else {
            end.taking = taking_of_parameter(callee, writer_index, writer_argument.held);
        }
        tree const type = writer.is_capture ? places_.type(writer.place) : writer_argument.held;
        is_rvalue_end_ = writer_argument.is_rvalue && !writer.is_capture;
        bool const is_ended = ends_loan(loans_[borrow.loan], writer.place, end, type);
        is_rvalue_end_ = false;
        if (!is_ended) {
            return;
        }
        tree const named = strip_value(object_of(borrow_argument.node));
        bool const is_named = named != NULL_TREE && DECL_P(named) && DECL_NAME(named) != NULL_TREE;
        std::size_t const recorded = reading_.uses.size();
        record_use(is_named ? identifier_text(DECL_NAME(named)) : std::string("an argument of the call"), borrow.loan,
                   {add_end(end)});
        if (reading_.uses.size() != recorded) {
            StaleUse& use = reading_.uses.back();
            use.is_through = true;
            use.is_plain = true;
            use.named = loans_[borrow.loan].types;
            use.borrow_taking = taking_of_parameter(callee, borrow_index, borrow_argument.held);
            // An owner by a value can end after each read, and an assumed loan is a guess of this body.  So
            // only a late read that the walk of the callee found counts for them (the order in a body).
            if (!writer.is_capture && (writer.is_value || is_assumed(borrow.loan))) {
                use.needs = OrderPair{use.borrow_taking.key, end.taking.key};
                use.needs_fact = writer.is_value;
            }
        }
    }

    // True when an owner between the object at OUTER and the one at INNER keeps INNER behind a pointer of its
    // own, as a Box keeps its object (owner_route).  Then a plain reference to INNER borrows this owner, and it
    // is no second name of OUTER.  Complexity: linear in the depth of INNER.
    bool is_behind_owner(int inner, int outer) const {
        if (!places_.holds(outer, inner)) {
            return false;
        }
        for (int step = inner; places_.depth(step) > places_.depth(outer); step = places_.parent(step)) {
            if (places_.owner_route(step) != nullptr) {
                return true;
            }
        }
        return false;
    }

    // True when the callee can end an object through END and then read it through BORROW.
    // A borrow class, such as a View, a Ref or a walk, is a borrow also when its argument
    // can write: the callee takes the walk by an rvalue reference, or the View comes from
    // an owner that is not const.  A reference that can write is only a second name of the
    // object, so it is no borrow here, but for a reference to an object that an owner in the
    // object of END keeps behind its pointer (is_behind_owner).  Two borrow classes that can write the same types at
    // one place name two parts of one run, as the halves of a ViewMut, or one whole object,
    // so neither one ends the other.  A Ref of the owner names a different place or a
    // different type, so it ends the borrow.  HELD is the class of the argument of BORROW.
    // When only the types take the argument for a borrow (is_guess) and the object of END
    // can hold a HELD, the argument is an element that left the object, as an exchange
    // gives it, and no borrow.
    bool is_read_beside(const Binding& borrow, tree held, const Binding& end) const {
        if (borrow.loan < 0 || !end.is_write) {
            return false;
        }
        if (!borrow.is_write) {
            return true;
        }
        const Loan& read = loans_[borrow.loan];
        if (is_behind_owner(read.place, end.place)) {
            return true;
        }
        if (!read.is_class_borrow || (read.is_guess && can_hold_object(places_.type(end.place), held))) {
            return false;
        }
        if (end.loan < 0 || end.is_capture) {
            return true;
        }
        const Loan& written = loans_[end.loan];
        return !written.is_class_borrow || read.place != written.place || read.types != written.types;
    }

    // A call that gets a borrow in one argument, and a different argument that can
    // end the borrowed object (the ends beside a borrow).  One closure that captures
    // the object and holds a borrow of it is both arguments: its body can end the
    // object through the capture and then read the borrow.  Complexity: the square
    // of the bindings of the call.
    void check_ends_beside(tree callee, const std::vector<Argument>& arguments) {
        if (!reads_uses_ || !state_.is_reachable || arguments.empty()) {
            return;
        }
        std::vector<std::vector<Binding>> bindings(arguments.size());
        for (std::size_t index = 0; index < arguments.size(); ++index) {
            add_bindings(arguments[index], bindings[index]);
        }
        for (std::size_t lender = 0; lender < arguments.size(); ++lender) {
            for (std::size_t writer = 0; writer < arguments.size(); ++writer) {
                if (lender == writer) {
                    check_own_captures(arguments[lender], callee);
                    check_inner_captures(arguments[lender], lender, callee);
                    continue;
                }
                bool const is_position =
                    writer == 0 && is_own_position(callee, static_cast<int>(lender), arguments[lender].parameter);
                for (const Binding& borrow : bindings[lender]) {
                    for (const Binding& end : bindings[writer]) {
                        if (!is_position && is_read_beside(borrow, arguments[lender].held, end)
                            && places_.overlaps(loans_[borrow.loan].place, end.place)) {
                            note_end_beside(borrow, arguments[lender], lender, end, arguments[writer], writer, callee);
                        }
                    }
                }
                // An assumed loan is only a fact of this body, and a call with the owner in a different
                // argument by its name tells the order of the callee.
                for (int const loan : arguments[lender].assumed) {
                    Binding const borrow{loans_[loan].place, loan, loans_[loan].is_unique, false};
                    for (const Binding& end : bindings[writer]) {
                        if (!is_position && !end.is_capture && end.loan < 0
                            && is_read_beside(borrow, arguments[lender].held, end)
                            && places_.overlaps(loans_[loan].place, end.place)) {
                            note_end_beside(borrow, arguments[lender], lender, end, arguments[writer], writer, callee);
                        }
                    }
                }
                check_borrows_through(arguments[lender], lender, bindings[writer], arguments[writer], writer, callee);
                check_holders(arguments[lender], arguments[writer], writer, callee);
            }
        }
    }

    // The closure CLOSURE captures an object by a unique reference and holds a borrow
    // of it: a borrow that no capture gives, as a copy of a View, or a captured reference to an
    // object behind an owner in it (is_behind_owner).  Its body can end the object
    // through the capture and then read the borrow.  Only an end of the object by the
    // body judges the use, as for the twin with two parameters, because the body
    // that lends or moves the object is the body that reads the borrow.  Complexity:
    // the square of the loans of the closure.
    void check_own_captures(const Argument& closure, tree callee) {
        if (!closure.is_closure) {
            return;
        }
        unsigned const own = closure_id_of(closure);
        for (int held : closure.loans) {
            if (loans_[held].place == kNoPlace) {
                continue;
            }
            bool const is_captured = loans_[held].source == LoanSource::capture;
            for (int writer : closure.loans) {
                const Loan& capture = loans_[writer];
                if (capture.source != LoanSource::capture || capture.closure != own || capture.place == kNoPlace
                    || !capture.is_unique || !places_.overlaps(loans_[held].place, capture.place)
                    || (is_captured && !is_behind_owner(loans_[held].place, capture.place))) {
                    continue;
                }
                End end = make_end(EndKind::call, capture.place);
                end.callee = callee;
                end.is_closure = true;
                end.taking = taking_of_capture(capture.closure, capture.field);
                if (ends_loan(loans_[held], capture.place, end, places_.type(capture.place))) {
                    record_use(holder_of(closure, held), held, {add_end(end)});
                }
            }
        }
        for (int object : closure.places) {
            // A local and a temporary closure hold the loans of their captures.
            auto const found = state_.loans.find(root_id(object));
            if (found == state_.loans.end()) {
                continue;
            }
            for (int held : std::vector<int>{found->second}) {
                check_owned_capture(closure, object, held, own, callee);
            }
        }
    }

    // The object of ARGUMENT at INDEX holds a closure at some depth, as a job holds its body, and the closure
    // has an owner and a borrow of its storage.  A callee that ends the owner through the object ran that
    // body, because only the body has a name for the capture.  So the order in the body judges the call.
    // Complexity: the loans of the object times the depth of their places.
    void check_inner_captures(const Argument& argument, std::size_t index, tree callee) {
        for (int const object : argument.places) {
            auto const found = state_.loans.find(root_id(object));
            if (found == state_.loans.end()) {
                continue;
            }
            for (int const held : std::vector<int>{found->second}) {
                int const capture = inner_capture(object, held);
                if (capture == kNoPlace
                    || (argument.is_closure && places_.depth(capture) == places_.depth(object) + 1)) {
                    continue;
                }
                End end = make_end(EndKind::call, capture);
                end.callee = callee;
                end.taking = taking_of_parameter(callee, index, argument.held);
                if (!ends_loan(loans_[held], capture, end, places_.type(capture))) {
                    continue;
                }
                std::size_t const before = reading_.uses.size();
                record_use("a closure in " + places_.text(object), held, {add_end(end)});
                if (reading_.uses.size() != before) {
                    tree const field = places_.decl(capture);
                    unsigned const closure = TYPE_UID(TYPE_MAIN_VARIANT(DECL_CONTEXT(field)));
                    reading_.uses.back().needs =
                        OrderPair{capture_key(closure, loans_[held].lender), capture_key(closure, DECL_UID(field))};
                }
            }
        }
    }

    // The capture by value inside of OBJECT that has the owner of the loan HELD, when a capture of the same
    // closure has the loan, or kNoPlace.
    int inner_capture(int object, int held) const {
        int const place = loans_[held].place;
        if (loans_[held].lender == 0 || place == kNoPlace || !places_.holds(object, place)) {
            return kNoPlace;
        }
        for (int step = place; places_.depth(step) > places_.depth(object); step = places_.parent(step)) {
            if (places_.kind(step) != StepKind::field || !is_capture_field(places_.decl(step))
                || !is_owner_capture(places_.decl(step))) {
                continue;
            }
            for (tree field = TYPE_FIELDS(DECL_CONTEXT(places_.decl(step))); field != NULL_TREE;
                 field = DECL_CHAIN(field)) {
                if (TREE_CODE(field) == FIELD_DECL && DECL_UID(field) == loans_[held].lender) {
                    return step;
                }
            }
        }
        return kNoPlace;
    }

    // The closure CLOSURE at the place OBJECT holds the borrow HELD, and the owner of the
    // borrow is a capture by value of the same closure.  Its body can end that capture and
    // then read the borrow.  The walk of the body tells that order (the order in a body).
    void check_owned_capture(const Argument& closure, int object, int held, unsigned own, tree callee) {
        int const place = loans_[held].place;
        if (place == object || !places_.holds(object, place)) {
            return;
        }
        int const capture = places_.ancestor(place, places_.depth(object) + 1);
        if (places_.kind(capture) != StepKind::field || !is_capture_field(places_.decl(capture))) {
            return;
        }
        End end = make_end(EndKind::call, capture);
        end.callee = callee;
        end.is_closure = true;
        end.taking = taking_of_capture(own, DECL_UID(places_.decl(capture)));
        if (loans_[held].lender == 0 || !ends_loan(loans_[held], capture, end, places_.type(capture))) {
            return;
        }
        std::size_t const before = reading_.uses.size();
        record_use(holder_of(closure, held), held, {add_end(end)});
        if (reading_.uses.size() != before) {
            StaleUse& use = reading_.uses.back();
            use.needs = OrderPair{capture_key(own, loans_[held].lender), end.taking.key};
        }
    }

    // The owners on the way to the object at PLACE that keep the object behind a pointer
    // (owner_route).  Complexity: linear in the depth of PLACE.
    TypeSet owner_types_of(int place) const {
        TypeSet found;
        for (int step = place; step != kNoPlace && places_.depth(step) > 0; step = places_.parent(step)) {
            if (const BorrowRoute* const route = places_.owner_route(step)) {
                add_types(found, route->route);
            }
        }
        return found;
    }

    // The closure CLOSURE captures by a unique reference an owner whose storage holds
    // the object of the argument OTHER at OTHER_INDEX, as a Box holds its payload (the
    // holders).  The callee can lend that object to the closure, and the closure can
    // end the owner, also when the object has no end of its own.  The use is a record,
    // and the end of the unit judges it when the callee lends the object: a member
    // function lends its own object, and a different callee lends a parameter whose
    // ends show a loan to a closure (is_lent).  A member function that only reads its
    // object gives a finding too (fail closed), because the record cannot see which
    // member lends.  Complexity: the loans of the closure times the loans of OTHER.
    void check_holders(const Argument& closure, const Argument& other, std::size_t other_index, tree callee) {
        if (!closure.is_closure || other.is_closure) {
            return;
        }
        // Each object of the argument with the owners that keep its storage: the object of a
        // loan with the route of the loan, or an object that the argument names behind an
        // owner, as a reference to *box does.
        struct HeldObject {
            int place = kNoPlace;
            int named = kNoPlace;
            TypeSet route;
            StoreCall store;
        };
        std::vector<HeldObject> objects;
        for (int lent : other.loans) {
            const Loan& loan = loans_[lent];
            objects.push_back(
                HeldObject{loan.place, loan.named != kNoPlace ? loan.named : loan.place, loan.route, loan.store});
        }
        for (std::size_t index = 0; other.is_named && index < other.places.size(); ++index) {
            int const place = other.places[index];
            objects.push_back(HeldObject{place, place, owner_types_of(place), StoreCall{}});
        }
        unsigned const own = closure_id_of(closure);
        for (int held : closure.loans) {
            const Loan& capture = loans_[held];
            if (capture.source != LoanSource::capture || capture.closure != own || capture.place == kNoPlace
                || !capture.is_unique) {
                continue;
            }
            for (const HeldObject& object : objects) {
                // The closure captures the place of an owner that keeps the storage of the
                // object of the argument.
                if (object.place == kNoPlace || object.route.empty()
                    || !places_.overlaps(capture.place, object.place)) {
                    continue;
                }
                End end = make_end(EndKind::call, capture.place);
                end.callee = callee;
                end.is_closure = true;
                end.taking = taking_of_capture(capture.closure, capture.field);
                end.types = object.route;
                StaleUse use;
                use.location = location_;
                use.borrow = "borrow of " + places_.text(object.named) + " in a closure of "
                           + (callee != NULL_TREE ? qualified_name(callee) : std::string("a call"));
                use.ends.push_back(judged_end(end));
                use.is_holder = true;
                use.store = object.store;
                use.lender = taking_of_parameter(callee, other_index, other.held);
                use.is_receiver = other_index == 0 && callee != NULL_TREE && DECL_LANG_SPECIFIC(callee) != nullptr
                               && DECL_OBJECT_MEMBER_FUNCTION_P(callee);
                reading_.uses.push_back(std::move(use));
            }
        }
    }

    // The closure CLOSURE holds a loan through its captures, and the argument at
    // WRITER_INDEX gives the object of the loan (the borrows through a capture).
    // Complexity: the loans of the closure times the bindings of the writer.
    void check_borrows_through(const Argument& closure, std::size_t closure_index, const std::vector<Binding>& writers,
                               const Argument& writer_argument, std::size_t writer_index, tree callee) {
        if (!closure.is_closure) {
            return;
        }
        unsigned const own = closure_id_of(closure);
        Taking const closure_taking = taking_of_parameter(callee, closure_index, closure.held);
        for (int held : closure.loans) {
            bool const is_own_capture = loans_[held].source == LoanSource::capture && loans_[held].closure == own;
            if (loans_[held].place == kNoPlace || is_own_capture || is_loan_of_captured_holder(closure, own, held)) {
                continue;
            }
            for (const Binding& writer : writers) {
                if (writer.is_write && places_.overlaps(loans_[held].place, writer.place)) {
                    note_end_through(held, closure, closure_taking, writer, writer_argument, writer_index, callee);
                }
            }
        }
    }

    // True when the loan HELD is a loan of an object that holds a borrow of itself
    // (stores_own_part), and the closure CLOSURE, of the class OWN, captures that
    // object.  The capture is the borrow of the object that the closure holds, and
    // the loan of the object of itself comes only with it, so the loan judges no
    // other end.  A closure that holds only a copy of the borrow member still
    // judges it.  Complexity: the loans of the closure.
    bool is_loan_of_captured_holder(const Argument& closure, unsigned own, int held) const {
        if (!loans_[held].is_self) {
            return false;
        }
        for (int capture : closure.loans) {
            const Loan& known = loans_[capture];
            if (known.source == LoanSource::capture && known.closure == own && known.place != kNoPlace
                && places_.overlaps(known.place, loans_[held].place)) {
                return true;
            }
        }
        return false;
    }

    // The TYPE_UID of the class of the closure that ARGUMENT gives, or 0.
    static unsigned closure_id_of(const Argument& argument) {
        tree object = object_of(argument.node);
        tree type = object != NULL_TREE ? TREE_TYPE(object) : NULL_TREE;
        if (is_indirect_type(type)) {
            type = TREE_TYPE(type);
        }
        type = element_class(type);
        return type != NULL_TREE && is_closure_type(type) ? TYPE_UID(TYPE_MAIN_VARIANT(type)) : 0U;
    }

    // The name of the local that the closure CLOSURE captures and that holds LOAN,
    // or the name of a copy in the closure.
    std::string holder_of(const Argument& closure, int loan) {
        for (int capture : closure.loans) {
            const Loan& known = loans_[capture];
            if (known.source != LoanSource::capture || known.place == kNoPlace || places_.depth(known.place) != 0) {
                continue;
            }
            auto found = state_.loans.find(root_id(known.place));
            if (found != state_.loans.end()
                && std::find(found->second.begin(), found->second.end(), loan) != found->second.end()) {
                return places_.text(known.place);
            }
        }
        return "a closure argument";
    }

    // The callee can end the object of the loan HELD through the argument at
    // WRITER_INDEX, or move an owner of it away, and then run the closure CLOSURE,
    // which holds the loan.  The use is at the call.
    void note_end_through(int held, const Argument& closure, const Taking& closure_taking, const Binding& writer,
                          const Argument& writer_argument, std::size_t writer_index, tree callee) {
        End end = make_end(EndKind::call, writer.place);
        end.callee = callee;
        if (writer.is_capture) {
            end.is_closure = true;
            end.taking = taking_of_capture(loans_[writer.loan].closure, loans_[writer.loan].field);
        } else {
            end.taking = taking_of_parameter(callee, writer_index, writer_argument.held);
        }
        tree const type = writer.is_capture ? places_.type(writer.place) : writer_argument.held;
        is_rvalue_end_ = writer_argument.is_rvalue && !writer.is_capture;
        // With no type to end, the use stays for a lend of the object.
        static_cast<void>(ends_loan(loans_[held], writer.place, end, type));
        is_rvalue_end_ = false;
        std::size_t const before = reading_.uses.size();
        record_use(holder_of(closure, held), held, {add_end(end)});
        if (reading_.uses.size() != before) {
            StaleUse& use = reading_.uses.back();
            use.is_through = true;
            use.named = loans_[held].types;
            use.closure = closure_taking;
        }
    }

    // ── The two names ──

    // The object that a trivial move into a parameter by value copies: the front
    // end gives the object itself, with no constructor.  For an empty class it gives
    // the source and then an empty value, in a COMPOUND_EXPR.  Null for a value
    // that names no object.
    static tree trivially_moved_object(tree node) {
        node = strip_value(node);
        if (node != NULL_TREE && TREE_CODE(node) == COMPOUND_EXPR) {
            node = strip_value(TREE_OPERAND(node, 0));
        }
        if (node == NULL_TREE) {
            return NULL_TREE;
        }
        switch (TREE_CODE(node)) {
            case VAR_DECL:
            case PARM_DECL:
            case COMPONENT_REF:
            case ARRAY_REF:
            case INDIRECT_REF:
                return node;
            default:
                return NULL_TREE;
        }
    }

    // The part that a call of a door of a part at NODE gives, with the type of the
    // part, or kNoPlace (the parts).
    int door_part(tree node) { return part_given_by(node, named_part_index_of); }

    // The part that the call at NODE gives, when INDEX_OF gives the index of the part
    // for the callee, or kNoPlace.
    int part_given_by(tree node, long (*index_of)(tree callee)) {
        node = strip_value(node);
        if (node == NULL_TREE || TREE_CODE(node) != CALL_EXPR || call_expr_nargs(node) < 1) {
            return kNoPlace;
        }
        tree const callee = cp_get_callee_fndecl_nofold(node);
        long const index = index_of(callee);
        return index >= 0 ? places_.part(place_of_pointee(CALL_EXPR_ARG(node, 0)), index,
                                         TREE_TYPE(TREE_TYPE(TREE_TYPE(callee))))
                          : kNoPlace;
    }

    // The object that ARGUMENT names itself, not through a loan: the object of a
    // reference or of a pointer, or the source of a move into a parameter by value.
    // A linear class and a unique borrow class have no copy, so a parameter by value
    // gets a named object of such a class by a move.  kNoPlace for a closure and for
    // an argument that names no such object.
    int named_place(const Argument& argument) {
        if (argument.parameter == NULL_TREE || argument.is_closure) {
            return kNoPlace;
        }
        if (is_indirect_type(argument.parameter)) {
            int const place = place_of_pointee(argument.node);
            return place != kNoPlace ? place : door_part(argument.node);
        }
        int const source = moved_source(argument.node);
        if (source != kNoPlace) {
            return source;
        }
        tree const object = trivially_moved_object(argument.node);
        return object != NULL_TREE ? place_of_lvalue(object) : kNoPlace;
    }

    // True when ARGUMENT can write or move its object.  A parameter by value with
    // a named object gets it by a move.
    static bool is_writing(const Argument& argument) {
        return !is_indirect_type(argument.parameter) || argument.is_write;
    }

    // The class of the object that two overlapping places ONE and OTHER name, when
    // it is a linear class or a unique borrow class, or null.  IS_LINEAR tells which.
    tree two_names_class(int one, int other, bool& is_linear) const {
        tree const object = element_class(places_.type(places_.holds(one, other) ? other : one));
        is_linear = object != NULL_TREE && CLASS_TYPE_P(object) && is_linear_class(object);
        return object != NULL_TREE && (is_linear || is_unique_borrow_class(object)) ? object : NULL_TREE;
    }

    // Records each pair of arguments that gives one object with an owner to two
    // parameters of CALLEE, by its name or by a loan, and each pair that can do so when
    // two parameters of the body name one object.  The end of the unit knows whether
    // the body of CALLEE reads a borrow of one after an end of the other.  An object counts one
    // time for each argument, also when many loans name it.
    void note_alias_call(tree callee, const std::vector<Argument>& arguments) {
        if (callee == NULL_TREE || TREE_CODE(callee) != FUNCTION_DECL) {
            return;
        }
        std::vector<std::vector<int>> named(arguments.size());
        for (std::size_t index = 0; index < arguments.size(); ++index) {
            int const place = named_place(arguments[index]);
            if (place != kNoPlace) {
                named[index].push_back(place);
            }
            for (int loan : arguments[index].loans) {
                if (loans_[loan].place != kNoPlace) {
                    add_index(named[index], loans_[loan].place);
                }
            }
        }
        for (std::size_t first = 0; first < arguments.size(); ++first) {
            for (std::size_t second = first + 1; second < arguments.size(); ++second) {
                note_alias_pair(callee, first, second, named[first], named[second]);
            }
        }
    }

    void note_alias_pair(tree callee, std::size_t first, std::size_t second, const std::vector<int>& ones,
                         const std::vector<int>& others) {
        for (int one : ones) {
            for (int other : others) {
                AliasCall made;
                made.location = location_;
                made.callee = DECL_UID(callee);
                made.first = static_cast<int>(first);
                made.second = static_cast<int>(second);
                made.has_object = DECL_LANG_SPECIFIC(callee) != nullptr && DECL_OBJECT_MEMBER_FUNCTION_P(callee);
                int const caller_first = holder_parameter(one);
                int const caller_second = holder_parameter(other);
                if (places_.overlaps(one, other)) {
                    int const outer = places_.holds(one, other) ? one : other;
                    if (!holds_replaceable_owner(class_at(outer)) || !fields_between(outer, one, made.first_path)
                        || !fields_between(outer, other, made.second_path)) {
                        continue;
                    }
                    made.entity = "argument " + std::to_string(first) + " and argument " + std::to_string(second)
                                + " of " + qualified_name(callee) + " name " + places_.text(outer) + ", an owner "
                                + type_text(class_at(outer));
                } else if (caller_first >= 0 && caller_second >= 0 && caller_first != caller_second
                           && holds_replaceable_owner(class_at(one)) && holds_replaceable_owner(class_at(other))
                           && fields_between(pointee_on_path(one), one, made.first_path)
                           && fields_between(pointee_on_path(other), other, made.second_path)) {
                    made.caller = DECL_UID(function_);
                    made.caller_first = caller_first;
                    made.caller_second = caller_second;
                } else {
                    continue;
                }
                reading_.alias_calls.push_back(std::move(made));
            }
        }
    }

    // True when an object of TYPE is or holds an owner that code can replace or
    // move, so the end of the owner under one name ends a borrow under the other name.
    static bool holds_replaceable_owner(tree type) {
        if (type == NULL_TREE || !CLASS_TYPE_P(type)) {
            return false;
        }
        const std::vector<OwnerClass>& owners = owner_classes(type);
        return std::any_of(owners.begin(), owners.end(), [](const OwnerClass& owner) { return !owner.is_fixed; });
    }

    // Records the two names of the call at the place PLACE of the object OBJECT.
    void add_two_names(tree callee, std::string const& names, int place, tree object, bool is_linear) {
        std::string const callee_text =
            callee != NULL_TREE ? qualified_name(callee) : std::string("a function pointer");
        reading_.two_names.push_back(TwoNames{location_, names + " of " + callee_text + " name " + places_.text(place)
                                                             + ", " + (is_linear ? "a linear " : "a unique borrow ")
                                                             + type_text(object)});
    }

    // The object of the parameter by a value that ARGUMENT gives its object to, when PLACE is a part of it,
    // or kNoPlace.
    int parameter_with(const Argument& argument, int place) const {
        if (is_indirect_type(argument.parameter)) {
            return kNoPlace;
        }
        auto const found = std::find_if(argument.places.begin(), argument.places.end(),
                                        [&](int one) { return places_.overlaps(one, place); });
        return found != argument.places.end() ? *found : kNoPlace;
    }

    // A call whose two arguments name one object of a linear class or of a unique
    // borrow class, and one of them can write or move it (the two names).  One
    // argument names the object itself, and the other one names it itself too, or
    // gives a loan or a capture of it.  A door of a part names its part (the parts),
    // so one part two times is two names, and two parts of one object are none.  Two
    // other loans of one object, from a door or from a moved object, are no second
    // name.  An assignment whose two sides name one
    // object is the kind self-move of the rule must-consume, and a loan that a move
    // of the target of an assignment gives is no second name: the target holds no
    // value until the assignment.  A body of a door with the annotation
    // two_names_door of foundation/Linear.h lends its object under two names on
    // purpose.  Complexity: the square of the arguments of the call, times their
    // loans.
    void check_two_names(tree callee, const std::vector<Argument>& arguments) {
        if (!reads_uses_ || !state_.is_reachable || arguments.size() < 2 || is_two_names_door(function_)) {
            return;
        }
        note_alias_call(callee, arguments);
        bool const is_assignment = callee != NULL_TREE && DECL_ASSIGNMENT_OPERATOR_P(callee);
        std::vector<int> places(arguments.size(), kNoPlace);
        for (std::size_t index = 0; index < arguments.size(); ++index) {
            places[index] = named_place(arguments[index]);
        }
        for (std::size_t first = 0; first < arguments.size() && !is_assignment; ++first) {
            for (std::size_t second = first + 1; second < arguments.size(); ++second) {
                if (places[first] == kNoPlace || places[second] == kNoPlace
                    || !places_.overlaps(places[first], places[second])
                    || !(is_writing(arguments[first]) || is_writing(arguments[second]))) {
                    continue;
                }
                bool is_linear = false;
                tree const object = two_names_class(places[first], places[second], is_linear);
                if (object != NULL_TREE) {
                    int const inner = places_.holds(places[first], places[second]) ? places[second] : places[first];
                    add_two_names(callee,
                                  "argument " + std::to_string(first) + " and argument " + std::to_string(second),
                                  inner, object, is_linear);
                    return;
                }
            }
        }
        for (std::size_t named = 0; named < arguments.size(); ++named) {
            if (places[named] == kNoPlace) {
                continue;
            }
            for (std::size_t lending = 0; lending < arguments.size(); ++lending) {
                if (lending == named) {
                    continue;
                }
                std::vector<Binding> bindings;
                add_bindings(arguments[lending], bindings);
                for (const Binding& binding : bindings) {
                    // A loan of a store holds only when the callee stores the borrow,
                    // and only the end of the unit knows that (the stores of a borrow).
                    // An object that the call takes by a value took its loans into the parameter already, so
                    // a loan at the parameter names the object of the argument too.
                    int const taken = parameter_with(arguments[named], binding.place);
                    int const place = taken != kNoPlace ? taken : places[named];
                    if (binding.loan < 0 || loans_[binding.loan].store.source >= 0
                        || !places_.overlaps(place, binding.place)
                        || !(is_writing(arguments[named]) || binding.is_write)) {
                        continue;
                    }
                    bool const is_moved_target = is_assignment && named == 0 && loans_[binding.loan].is_moved;
                    bool is_linear = false;
                    tree const object = two_names_class(place, binding.place, is_linear);
                    if (is_moved_target || object == NULL_TREE) {
                        continue;
                    }
                    int const inner =
                        taken == kNoPlace && places_.holds(place, binding.place) ? binding.place : places[named];
                    add_two_names(callee,
                                  "argument " + std::to_string(named) + " and "
                                      + (binding.is_capture ? "a capture of argument " : "a loan of argument ")
                                      + std::to_string(lending),
                                  inner, object, is_linear);
                    return;
                }
            }
        }
    }

    // A door of an owner of a resource by its number that takes the owner by an
    // rvalue reference ends each loan of the number (the numbers), such as depart()
    // of a Handle.  A constructor and an assignment of the owner itself move the
    // number, so its loans stay with the source, as a plain move keeps them.
    void end_numbers(tree callee, const std::vector<Argument>& arguments, bool is_own_move) {
        if (callee == NULL_TREE || is_own_move) {
            return;
        }
        tree const general = general_declaration(callee);
        for (std::size_t index = 0; index < arguments.size(); ++index) {
            const Argument& argument = arguments[index];
            if (argument.node == NULL_TREE || !argument.is_rvalue || !is_indirect_type(argument.parameter)
                || !is_number_owner_class(element_class(argument.held)) || !is_number_door(general, index)) {
                continue;
            }
            int const place = place_of_pointee(argument.node);
            if (place != kNoPlace) {
                End end = make_end(EndKind::number, place);
                end.callee = callee;
                end_loans(place, end, argument.held, NULL_TREE);
            }
        }
    }

    // The body of the call can end the object at PLACE that ARGUMENT gives.  With
    // RESULT, the result of the call is a value of RESULT that can get an owner inside
    // the object.  GIVES_INNER tells the same for the effect of this body only.
    void end_by_call(const CallFacts& facts, const Argument& argument, std::size_t index, int place,
                     tree result = NULL_TREE, bool gives_inner = false) {
        End end = make_end(EndKind::call, place);
        end.callee = facts.callee;
        end.taking = taking_of_parameter(facts.callee, index, argument.held);
        end.taking.keeps_right = !argument.is_rvalue;
        end.is_counted = index == 0 && knows_which_leaves(facts.callee, place);
        end.leaving = end.is_counted ? position_of_last(facts.callee, place) : 0;
        end.carrier = gives_inner ? facts.result : NULL_TREE;
        is_rvalue_end_ = argument.is_rvalue;
        end_loans(place, end, argument.held, argument.through, result);
        is_rvalue_end_ = false;
        note_taking(place, end.taking, gives_inner || result != NULL_TREE);
        // A frame door gives a part of the object to its body by a reference.  A
        // reference to the object itself is a second name of it.
        if (!argument.is_rvalue && facts.is_body_call && is_part(place)) {
            note_lent(place, argument.parameter);
        }
    }

    // A call that takes an object by a reference to const.  The object can hold a mutable
    // member, and a const door can give that member a new value, as the door of a cache
    // does.  So a body that the call reaches can end an owner in the object.  A function
    // with no body in the unit ends none here, because the const states that it reads
    // (fail open).
    void end_behind_const(const CallFacts& facts, const Argument& argument, std::size_t index) {
        tree const held = element_class(argument.held);
        if (argument.is_closure || !is_indirect_type(argument.parameter) || held == NULL_TREE || !CLASS_TYPE_P(held)
            || owner_classes(held).empty() || !can_change_behind_const(held)) {
            return;
        }
        // The object itself changes here, so each of its owners counts.
        Taking taking = taking_of_parameter(facts.callee, index, argument.held);
        taking.owners = kOwnsNothing;
        taking.is_body_only = true;
        for (int place : argument.places) {
            End end = make_end(EndKind::call, place);
            end.callee = facts.callee;
            end.taking = taking;
            end.is_body_only = true;
            end_loans(place, end, argument.held, argument.through);
            note_taking(place, taking);
        }
    }

    // What the call does to the object of one argument (the ends, the transfer and
    // the effects).
    void take_argument(const CallFacts& facts, const std::vector<Argument>& arguments, std::size_t index) {
        const Argument& argument = arguments[index];
        if (argument.parameter == NULL_TREE || (facts.callee != NULL_TREE && fndecl_built_in_p(facts.callee))) {
            return;
        }
        if (argument.is_borrow) {
            take_borrow(facts, argument, index);
            pass_borrowed_parameters(facts, argument, index);
        }
        if (!argument.is_write) {
            end_behind_const(facts, argument, index);
            return;
        }
        // A callee that gets a borrow by a reference that writes it, as the rvalue
        // reference of a forwarding parameter, gets the object of each unique loan
        // of the borrow too: it can end that object, and a body call lends it.
        // The callee can also write or move the borrow.
        if (is_borrow_by_reference(argument)) {
            end_borrowed_objects(facts, argument, index);
            if (facts.is_body_call) {
                lend_borrowed_objects(argument);
            }
        }
        if (argument.is_rvalue && !facts.is_constructor && !facts.is_assignment) {
            check_taken_together(facts, arguments, index);
        }
        for (int place : argument.places) {
            if (facts.is_assignment && index == 0) {
                End end = make_end(EndKind::assignment, place);
                end_loans(place, end, argument.held, argument.through);
                int const source =
                    arguments.size() > 1 && !arguments[1].places.empty() ? arguments[1].places[0] : kNoPlace;
                if (!takes_back(source, place)) {
                    note_ended(place, argument.held);
                }
                note_built(place);
            } else if (facts.callee != NULL_TREE && DECL_DESTRUCTOR_P(facts.callee)) {
                end_loans(place, make_end(EndKind::assignment, place), argument.held, argument.through);
                note_ended(place, argument.held);
            } else if (argument.is_rvalue) {
                take_moved(facts, arguments, index, place);
            } else {
                note_exchange(facts, arguments, index, place);
                bool const gives_inner = can_give_to_result(facts, argument, place);
                std::map<int, int> const given =
                    gives_inner ? give_to_result(facts, argument, index, place) : std::map<int, int>{};
                end_by_call(facts, argument, index, place, NULL_TREE, gives_inner);
                keep_beside_result(taking_of_parameter(facts.callee, index, argument.held), given,
                                   !given.empty() && count_owner_parts(argument.held, facts.result) != 1);
                if (argument.is_named && is_indirect_type(argument.parameter) && is_whole_of(place, argument.held)) {
                    note_move_call(facts.callee, index, argument.held, place, false);
                }
            }
        }
    }

    // ── The turn of a body ──

    // The object that a whole move in a turn can name at PLACE: a local of the body, or the object of a
    // parameter by a reference.  Null for each other place, as a member or an object behind a pointer.
    tree whole_object(int place) const {
        tree const decl = place != kNoPlace ? places_.root_decl(place) : NULL_TREE;
        if (decl == NULL_TREE || DECL_HAS_VALUE_EXPR_P(decl)) {
            return NULL_TREE;
        }
        bool const is_given = TREE_CODE(decl) == PARM_DECL && TREE_CODE(TREE_TYPE(decl)) == REFERENCE_TYPE;
        bool const is_local = VAR_P(decl) && !TREE_STATIC(decl) && !is_indirect_type(TREE_TYPE(decl));
        bool const is_whole = is_given ? places_.depth(place) == 1 && places_.kind(place) == StepKind::dereference
                                       : is_local && places_.depth(place) == 0;
        return is_whole ? decl : NULL_TREE;
    }

    // Moves the owner of FROM into TO in OWNERS, which has the parameter whose owner each object holds.
    // Returns false when TO still has an owner, because that one ends there, and when FROM has none.
    bool turn_owner(int from, int to, std::map<tree, int>& owners) const {
        tree const source = whole_object(from);
        tree const target = whole_object(to);
        auto const held = owners.find(source);
        if (source == NULL_TREE || target == NULL_TREE || held == owners.end() || owners.count(target) != 0
            || element_class(object_type(TREE_TYPE(source))) != element_class(object_type(TREE_TYPE(target)))) {
            return false;
        }
        int const index = held->second;
        owners.erase(held);
        owners.emplace(target, index);
        return true;
    }

    // Runs the statement NODE of a turn on OWNERS.  Returns false for each statement that is no whole move
    // between two objects, so a branch, a loop and each other call end the proof.  Complexity: linear in the
    // statements.
    bool run_turn(tree node, std::map<tree, int>& owners) {
        node = node != NULL_TREE ? strip_value(node) : NULL_TREE;
        if (node == NULL_TREE) {
            return true;
        }
        switch (TREE_CODE(node)) {
            case BIND_EXPR:
                return run_turn(BIND_EXPR_BODY(node), owners);
            case DEBUG_BEGIN_STMT:
                // The marker of a statement for the debugger, which the flag -g adds to optimized code.
                return true;
            case STATEMENT_LIST: {
                bool is_turn = true;
                for (tree_stmt_iterator at = tsi_start(node); is_turn && !tsi_end_p(at); tsi_next(&at)) {
                    is_turn = run_turn(tsi_stmt(at), owners);
                }
                return is_turn;
            }
            case CLEANUP_STMT:
                // The destructor of a local runs here, so the local must be empty.
                return CLEANUP_DECL(node) != NULL_TREE && VAR_P(CLEANUP_DECL(node))
                    && run_turn(CLEANUP_BODY(node), owners) && owners.count(CLEANUP_DECL(node)) == 0;
            case MUST_NOT_THROW_EXPR:
            case EXPR_STMT:
            case INDIRECT_REF:
                return run_turn(TREE_OPERAND(node, 0), owners);
            case DECL_EXPR: {
                tree const decl = DECL_EXPR_DECL(node);
                if (!VAR_P(decl)) {
                    return TREE_CODE(decl) == TYPE_DECL;
                }
                return DECL_INITIAL(decl) == NULL_TREE || turn_value(DECL_INITIAL(decl), places_.root(decl), owners);
            }
            case INIT_EXPR:
            case MODIFY_EXPR:
                return turn_value(TREE_OPERAND(node, 1), place_of_lvalue(TREE_OPERAND(node, 0)), owners);
            case CALL_EXPR: {
                tree const callee = cp_get_callee_fndecl_nofold(node);
                bool const is_move =
                    callee != NULL_TREE && argument_count(node) == 2
                    && is_rvalue_reference(TREE_TYPE(argument_at(node, 1)))
                    && (DECL_MOVE_CONSTRUCTOR_P(callee) || (DECL_ASSIGNMENT_OPERATOR_P(callee) && move_fn_p(callee)));
                return is_move
                    && turn_owner(place_of_pointee(argument_at(node, 1)), place_of_pointee(argument_at(node, 0)),
                                  owners);
            }
            default:
                return false;
        }
    }

    bool turn_value(tree value, int to, std::map<tree, int>& owners) {
        int const trivial = trivially_moved_place(value);
        return turn_owner(trivial != kNoPlace ? trivial : moved_source(value), to, owners);
    }

    // The new home of the owner of each parameter when the body only turns them, as swap() does: each
    // parameter is a reference to an owner, and the body is a row of whole moves between their objects and
    // its locals.  Then each owner has one new home on each path, and the body ends none.  Else an empty list,
    // and a call of the function ends each borrow of an owner that it can move.
    std::vector<int> turn_of_body() {
        std::map<tree, int> owners;
        std::map<tree, int> indices;
        for (tree parameter = DECL_ARGUMENTS(function_); parameter != NULL_TREE; parameter = DECL_CHAIN(parameter)) {
            tree const type = TREE_TYPE(parameter);
            if (TREE_CODE(type) != REFERENCE_TYPE || is_const_target(type) || !has_end(TREE_TYPE(type))) {
                return {};
            }
            int const index = static_cast<int>(indices.size());
            owners.emplace(parameter, index);
            indices.emplace(parameter, index);
        }
        if (indices.size() < 2 || !run_turn(DECL_SAVED_TREE(function_), owners) || owners.size() != indices.size()) {
            return {};
        }
        std::vector<int> homes(indices.size(), kOwnHome);
        for (const auto& [object, owner] : owners) {
            auto const home = indices.find(object);
            if (home == indices.end()) {
                return {};
            }
            homes[static_cast<std::size_t>(owner)] = home->second == owner ? kOwnHome : home->second;
        }
        return homes;
    }

    // An argument that can keep the object of a different argument, by its index and its place.
    struct Keeper {
        int index = 0;
        int place = kNoPlace;  // none for an argument that names no place, or more than one
    };

    // An owner at PLACE of the argument INDEX that a call of CALLEE can turn.  BEFORE has the loans of the
    // owner before the call, with their ends.
    struct Exchange {
        int place = kNoPlace;
        std::uint64_t key = 0;
        unsigned callee = 0;
        bool is_known = false;  // the walk read the callee, and KEEPERS has the one new home
        std::vector<Keeper> keepers;
        std::map<int, std::vector<int>> before;
    };

    // The call of FACTS can turn the owner at PLACE, of the argument INDEX, into the object of a different
    // argument.  The walk keeps the loans of now, because the call takes each argument before one gets a new
    // owner.  A call with an argument at no known place, and an owner with too many forms, asks no question.
    // Complexity: linear in the loans.
    void note_exchange(const CallFacts& facts, const std::vector<Argument>& arguments, std::size_t index, int place) {
        const Argument& argument = arguments[index];
        if (!state_.is_reachable || facts.callee == NULL_TREE || facts.is_constructor || facts.is_assignment
            || !argument.is_named || !is_indirect_type(argument.parameter) || !has_end(argument.held)
            || !is_whole_of(place, argument.held)) {
            return;
        }
        Exchange made;
        made.keepers = keepers_of(arguments, index, place);
        bool const has_places = std::all_of(made.keepers.begin(), made.keepers.end(), [&](const Keeper& keeper) {
            return keeper.place != kNoPlace && is_whole_of(keeper.place, argument.held);
        });
        Taking const taking = taking_of_parameter(facts.callee, index, argument.held);
        if (made.keepers.empty() || !has_places) {
            return;
        }
        // The walk of the callee told the answer already, so the loan goes to the one new home.
        if (read_functions.count(taking.callee) != 0) {
            made.is_known = true;
            auto const turned = turned_homes.find(taking.key);
            auto const is_other = [&](const Keeper& keeper) {
                return turned == turned_homes.end() || keeper.index != turned->second;
            };
            made.keepers.erase(std::remove_if(made.keepers.begin(), made.keepers.end(), is_other), made.keepers.end());
            if (made.keepers.empty()) {
                return;
            }
        }
        made.place = place;
        made.key = taking.key;
        made.callee = taking.callee;
        const TypeSet& parts = ended_parts(argument.held);
        std::vector<bool> const is_held = held_loans();
        std::map<int, std::size_t> forms;
        for (std::size_t loan = 0; loan < loans_.size(); ++loan) {
            forms[loans_[loan].split] += is_held[loan] ? 1U : 0U;
        }
        for (std::size_t loan = 0; loan < loans_.size(); ++loan) {
            bool const has_room = made.is_known || loans_[loan].split < 0
                               || forms[loans_[loan].split] * made.keepers.size() < kMostTurnForms;
            if (is_held[loan] && has_room && places_.holds(place, loans_[loan].place)
                && have_common_type(loans_[loan].route, parts)) {
                auto const ended = state_.ended.find(static_cast<int>(loan));
                made.before.emplace(static_cast<int>(loan),
                                    ended != state_.ended.end() ? ended->second : std::vector<int>{});
            }
        }
        if (!made.before.empty()) {
            exchanges_.push_back(std::move(made));
        }
    }

    // After the call took each argument, each loan of the exchanges EACH has one form in its old place, with
    // the ends of the call, and one form at each keeper, with the ends from before the call.  The body of the
    // callee proves one of them, and the form in the old place counts when it proves none (gives_home).
    // The owners of a call change their places at one time.  So each name gets its forms after the last
    // exchange, and a form that one exchange makes is no loan for the next one.  A loan with forms leaves each
    // name, so its old ends are no ends of a form with the same index.  Complexity: linear in the loans of the
    // names.
    void give_to_keepers(const std::vector<Exchange>& each) {
        if (each.empty()) {
            return;
        }
        std::vector<bool> is_held = held_loans();
        std::map<int, std::vector<int>> after;
        for (const Exchange& made : each) {
            for (const auto& [loan, ends] : made.before) {
                auto const ended = state_.ended.find(loan);
                after.emplace(loan, ended != state_.ended.end() ? ended->second : std::vector<int>{});
                is_held[static_cast<std::size_t>(loan)] = false;
            }
        }
        std::set<int> fresh;
        std::map<int, std::vector<int>> forms;
        for (const Exchange& made : each) {
            for (const auto& [loan, ends] : made.before) {
                int const old_place = loans_[loan].place;
                std::vector<int>& of_loan = forms[loan];
                if (made.is_known) {
                    Loan turned = loans_[loan];
                    turned.place = places_.rebase(old_place, made.place, made.keepers.front().place);
                    turned.is_moved = true;
                    of_loan.push_back(add_form(std::move(turned), ends, is_held, fresh));
                    continue;
                }
                int const split = split_of(loan);
                HomeCall const own{made.key, made.callee, kOwnHome, false, true};
                of_loan.push_back(add_form(loan_at_home(loan, split, old_place, own), after[loan], is_held, fresh));
                for (const Keeper& keeper : made.keepers) {
                    HomeCall const turned{made.key, made.callee, keeper.index, false, true};
                    Loan moved = loan_at_home(loan, split, places_.rebase(old_place, made.place, keeper.place), turned);
                    moved.is_moved = true;
                    of_loan.push_back(add_form(std::move(moved), ends, is_held, fresh));
                }
            }
        }
        for (auto& [local, loans] : state_.loans) {
            std::vector<int> kept;
            for (int const loan : loans) {
                auto const found = forms.find(loan);
                if (found != forms.end()) {
                    add_indices(kept, found->second);
                } else {
                    add_index(kept, loan);
                }
            }
            loans = std::move(kept);
        }
        renumber_emptied([&](int loan) {
            auto const found = forms.find(loan);
            return found != forms.end() ? found->second : std::vector<int>{loan};
        });
    }

    // The number of the parts of TYPE that are an owner which a value of RESULT can hold, and 2 for
    // two or more.  An array and an object behind a pointer count as two, because the walk does not
    // know their number.  An Option has one.  A list that keeps its elements as bytes shows none, so
    // only the answer 1 tells one owner.  Complexity: linear in the parts of the class.
    static int count_owner_parts(tree type, tree result, int depth = 0) {
        type = strip_array_types(type);
        tree const object = element_class(type);
        if (object == NULL_TREE || !CLASS_TYPE_P(object) || depth > kTypeDepth
            || !(COMPLETE_TYPE_P(object) || is_closure_type(object))) {
            return 0;
        }
        if (is_indirect_type(type)) {
            return can_hold_object(result, TREE_TYPE(type)) ? 2 : 0;
        }
        if (can_hold_object(result, object)) {
            return 1;
        }
        int count = 0;
        for (tree field = TYPE_FIELDS(object); field != NULL_TREE && count < 2; field = DECL_CHAIN(field)) {
            if (TREE_CODE(field) == FIELD_DECL) {
                int const parts = count_owner_parts(TREE_TYPE(field), result, depth + 1);
                count += parts != 0 && TREE_CODE(TREE_TYPE(field)) == ARRAY_TYPE ? 2 : parts;
            }
        }
        return std::min(count, 2);
    }

    // True for a call whose result can hold an owner inside the object at PLACE, which ARGUMENT
    // gives by a reference that writes it: take() of a keyed holder, an exchange, and the
    // take_last() of a list that gives an Option (the homes of an owner).
    bool can_give_to_result(const CallFacts& facts, const Argument& argument, int place) const {
        tree const result = element_class(facts.result);
        return state_.is_reachable && facts.result_place != kNoPlace && !facts.is_constructor && !facts.is_assignment
            && places_.root_decl(facts.result_place) != places_.root_decl(place) && result != NULL_TREE
            && CLASS_TYPE_P(result) && can_hold_owner(facts.result, ended_parts(argument.held));
    }

    // Each loan of the object at PLACE whose owner the result can hold gets a form at the object
    // of the result, with the ends that it had before the call (can_give_to_result).  An end of
    // an owner that stays in the object ends that form too.  A loan with no room for one more
    // question stays as it is.  Returns the form of each such loan.  Complexity: linear in the
    // loans and in the loans of the locals.
    std::map<int, int> give_to_result(const CallFacts& facts, const Argument& argument, std::size_t index, int place) {
        std::map<int, int> given;
        std::set<int> fresh;
        int const holder = facts.result_place;
        int const known = one_home(facts.callee, index, {kResultHome, kOwnHome});
        if (known == kOwnHome) {
            return given;
        }
        Taking taking = taking_of_parameter(facts.callee, index, argument.held);
        taking.keeps_right = true;
        HomeCall to_result{taking.key, taking.callee, kResultHome};
        note_sent(holder, place, to_result);
        bool const is_of_many = count_owner_parts(argument.held, facts.result) != 1;
        if (is_whole_of_caller(place)) {
            state_.passed[place].insert(HomeCall{taking.key, taking.callee, kOwnHome});
        }
        taking.is_inner = true;
        int const last = position_of_last(facts.callee, place);
        bool const is_counted = index == 0 && knows_which_leaves(facts.callee, place);
        std::size_t const count = loans_.size();
        std::vector<bool> const is_held = held_loans();
        for (std::size_t each = 0; each < count; ++each) {
            if (!is_held[each] || !places_.holds(place, loans_[each].place)) {
                continue;
            }
            int const loan = static_cast<int>(each);
            Loan const leaving = loan_without_keepers(loan, place, element_class(argument.held));
            if (!is_inner_loan(leaving, facts.result)) {
                continue;
            }
            if (is_counted && loans_[each].position != 0) {
                // The count tells which element leaves, so the result is the one home of its owner.
                if (loans_[each].position == last) {
                    Loan taken = leaving;
                    taken.place = holder;
                    taken.is_moved = true;
                    taken.position = 0;
                    given.emplace(loan, add_moved_loan(std::move(taken), loan, is_held, fresh));
                }
                continue;
            }
            to_result.is_path = has_paths(loan, is_of_many);
            if (loans_[each].homes.size() >= kMostHomes && loans_[each].homes.count(to_result) == 0) {
                continue;
            }
            Loan made = leaving;
            if (known == kResultHome) {
                made.place = holder;
            } else {
                made = loan_at_home(loan, split_of(loan), holder, to_result);
                made.route = leaving.route;
                made.direct = leaving.direct;
            }
            made.position = 0;
            made.is_moved = true;
            int const form = add_moved_loan(std::move(made), loan, is_held, fresh);
            End end = make_end(EndKind::call, place);
            end.callee = facts.callee;
            end.taking = taking;
            if (ends_loan(leaving, place, end, argument.held)) {
                end_loan(form, end);
            }
            given.emplace(loan, form);
        }
        return given;
    }

    // True when the two homes of LOAN at a door of an object are two paths: the object has one such
    // owner, or the borrow came out of the object itself, so the element that leaves can be its
    // own one.  A borrow that a call carried into a list has a home that the walk only guesses,
    // so its use needs an end in both homes (the homes of an owner).
    bool has_paths(int loan, bool is_of_many) const { return !is_of_many || !loans_[loan].is_carried; }

    // After the ends of the call of TAKING, each loan of GIVEN has two homes: the object that it
    // named, with those ends, and its form at the object of the result.  Complexity: linear in
    // the loans of the locals.  A form with no split is the one home of its owner.
    // IS_OF_MANY tells that the object can hold more than one such owner.
    void keep_beside_result(const Taking& taking, const std::map<int, int>& given, bool is_of_many) {
        std::map<int, int> kept;
        std::set<int> fresh;
        std::vector<bool> const is_held = held_loans();
        for (const auto& [loan, form] : given) {
            if (loans_[form].split == loans_[loan].split && loans_[form].homes == loans_[loan].homes) {
                continue;
            }
            int const place = loans_[loan].place;
            HomeCall const stays{taking.key, taking.callee, kOwnHome, has_paths(loan, is_of_many)};
            Loan made = loan_at_home(loan, loans_[form].split, place, stays);
            made.place = place;
            made.position = 0;
            made.is_of_many = made.is_of_many || is_of_many;
            kept.emplace(loan, add_moved_loan(std::move(made), loan, is_held, fresh));
        }
        if (given.empty()) {
            return;
        }
        for (auto& [local, loans] : state_.loans) {
            std::vector<int> forms;
            for (int const loan : loans) {
                auto const at_result = given.find(loan);
                if (at_result == given.end()) {
                    add_index(forms, loan);
                    continue;
                }
                auto const own = kept.find(loan);
                if (own != kept.end()) {
                    add_index(forms, own->second);
                }
                add_index(forms, at_result->second);
            }
            loans = std::move(forms);
        }
        renumber_emptied([&](int loan) {
            auto const at_result = given.find(loan);
            auto const own = kept.find(loan);
            std::vector<int> forms{at_result != given.end() ? at_result->second : loan};
            if (at_result != given.end() && own != kept.end()) {
                add_index(forms, own->second);
            }
            return forms;
        });
    }

    // True for an argument by a pointer or a reference, of a class that holds a
    // borrow.
    static bool is_borrow_by_reference(const Argument& argument) {
        tree const held = element_class(argument.held);
        return !argument.is_closure && is_indirect_type(argument.parameter) && held != NULL_TREE && CLASS_TYPE_P(held)
            && holds_borrow(held);
    }

    // The callee can end the object of each unique loan of ARGUMENT through the
    // borrow, so each other loan of that object ends when a body that the call
    // reaches ends a class of the loan.  A function with no body in the unit
    // ends none of them here, because most such callees only move or keep the
    // borrow, as a constructor of a holder does.  A forwarding reference is a
    // template, so its body is in the unit.  The route that stays open is a
    // function of a different unit with a parameter such as Ref<T>&&, which
    // can end the object through it (fail open).  The object can be one of a
    // parameter, so the effect of this body keeps the call for its own callers.  A
    // frame door gives a temporary View of its owner on in this way.
    void end_borrowed_objects(const CallFacts& facts, const Argument& argument, std::size_t index) {
        if (!state_.is_reachable) {
            return;
        }
        for (int loan : argument.loans) {
            if (!loans_[loan].is_unique || loans_[loan].place == kNoPlace
                || loans_[loan].source == LoanSource::capture) {
                continue;
            }
            int const place = loans_[loan].place;
            End end = make_end(EndKind::call, place);
            end.callee = facts.callee;
            end.taking = taking_of_parameter(facts.callee, index, argument.held);
            end.is_body_only = true;
            end_other_loans(argument, place, end);
            Taking taking = end.taking;
            taking.is_body_only = true;
            note_taking(place, taking);
        }
    }

    // END of the object at PLACE ends each loan of that object that ARGUMENT does not
    // hold.  Complexity: linear in the loans of the body.
    void end_other_loans(const Argument& argument, int place, const End& end) {
        for (std::size_t other = 0; other < loans_.size(); ++other) {
            int const ended = static_cast<int>(other);
            bool const is_open = places_.overlaps(loans_[other].place, place)
                              && std::find(argument.loans.begin(), argument.loans.end(), ended) == argument.loans.end();
            if (!is_open) {
                continue;
            }
            End made = end;
            if (ends_loan(loans_[other], place, made, places_.type(place))) {
                end_loan(ended, made);
            }
        }
    }

    // A frame door lends the object of each unique loan of ARGUMENT to its body.  A door that
    // moves a handle of its caller into its body lends nothing of its own: the caller gave
    // the handle for that body (fail open).
    void lend_borrowed_objects(const Argument& argument) {
        if (!state_.is_reachable) {
            return;
        }
        for (int loan : argument.loans) {
            if (loans_[loan].is_unique && loans_[loan].place != kNoPlace && loans_[loan].source != LoanSource::capture
                && !loans_[loan].is_of_copy) {
                note_lent(loans_[loan].place, argument.parameter);
            }
        }
    }

    // A call that takes a borrow that can write its object takes that object.
    void take_borrow(const CallFacts& facts, const Argument& argument, std::size_t index) {
        for (int loan : argument.loans) {
            if (!loans_[loan].is_unique || loans_[loan].place == kNoPlace
                || loans_[loan].source == LoanSource::capture) {
                continue;
            }
            int const place = loans_[loan].place;
            End end = make_end(EndKind::call, place);
            end.callee = facts.callee;
            end.taking = taking_of_parameter(facts.callee, index, argument.held);
            if (!state_.is_reachable) {
                continue;
            }
            end_other_loans(argument, place, end);
            note_taking(place, end.taking);
            // A frame door gives a unique borrow of the object to its body, but not
            // when it hands a borrow of its caller on (lend_borrowed_objects).
            if (facts.is_body_call && !loans_[loan].is_of_copy) {
                note_lent(place, argument.parameter);
            }
        }
    }

    // A call that gets a borrow of a parameter takes that parameter, so the effects of
    // the callee on its own parameter join the effects of the parameter, as a capture
    // in a closure of the callee (the ends beside a borrow).
    void pass_borrowed_parameters(const CallFacts& facts, const Argument& argument, std::size_t index) {
        if (facts.callee == NULL_TREE) {
            return;
        }
        std::vector<int> parameters;
        add_parameters_of(argument.node, parameters);
        for (int place : parameters) {
            note_taking(place, taking_of_parameter(facts.callee, index, argument.held));
        }
    }

    // A call that consumes an owner runs a closure that holds a loan of the owner.
    void check_taken_together(const CallFacts& facts, const std::vector<Argument>& arguments, std::size_t index) {
        const Argument& argument = arguments[index];
        const TypeSet& parts = ended_parts(argument.held);
        tree held = element_class(argument.held);
        bool const is_outside = held != NULL_TREE && CLASS_TYPE_P(held) && is_outside_owner(held);
        for (std::size_t other = 0; other < arguments.size(); ++other) {
            if (other == index || !arguments[other].is_closure) {
                continue;
            }
            for (int loan : arguments[other].loans) {
                for (int place : argument.places) {
                    bool const is_of_owner = have_common_type(loans_[loan].route, parts)
                                          || (is_outside && loans_[loan].source == LoanSource::call);
                    if (is_of_owner && places_.overlaps(loans_[loan].place, place) && reads_uses_
                        && state_.is_reachable) {
                        End end = make_end(EndKind::move, place);
                        std::string const body =
                            facts.callee != NULL_TREE ? qualified_name(facts.callee) : std::string("a call");
                        record_use("a closure of " + body, loan, {add_end(end)});
                    }
                }
            }
        }
    }

    // A call that takes the object at PLACE by a move.
    // The arguments other than INDEX that can keep the object of the argument INDEX, whose place is
    // PLACE: a pointer or a reference that is not const, to a class that can hold it.
    std::vector<Keeper> keepers_of(const std::vector<Argument>& arguments, std::size_t index, int place) const {
        const Argument& argument = arguments[index];
        std::vector<Keeper> found;
        for (std::size_t other = 0; other < arguments.size(); ++other) {
            const Argument& keeper = arguments[other];
            if (other == index || keeper.parameter == NULL_TREE || keeper.is_closure || keeper.is_rvalue
                || !keeper.is_write || !is_indirect_type(keeper.parameter)
                || !can_hold_object(keeper.held, argument.held)) {
                continue;
            }
            int const own = keeper.places.size() == 1 ? keeper.places[0] : kNoPlace;
            bool const is_same = own != kNoPlace && places_.root_decl(own) == places_.root_decl(place);
            found.push_back(Keeper{static_cast<int>(other), is_same ? kNoPlace : own});
        }
        return found;
    }

    // The callee of TAKING can give the object at PLACE, of the type TYPE, to each of KEEPERS, and to its
    // result at RESULT when CAN_BE_RESULT.  Its body tells the home (the homes of an owner).
    void send_to_homes(const Taking& taking, int place, tree type, const std::vector<Keeper>& keepers,
                       bool can_be_result, int result) {
        std::vector<std::pair<int, HomeCall>> homes;
        if (can_be_result) {
            homes.emplace_back(result, HomeCall{taking.key, taking.callee, kResultHome});
        }
        for (const Keeper& keeper : keepers) {
            homes.emplace_back(keeper.place, HomeCall{taking.key, taking.callee, keeper.index});
        }
        for (const auto& [home, call] : homes) {
            note_sent(home, place, call);
        }
        kept_objects_.push_back(KeptObject{place, keepers.front().place, type, std::move(homes)});
    }

    // The call gives the object at PLACE by a value to a door that adds it to a list with a known count (the
    // counted lists).  Returns false when the body of the callee tells the home: for each other call, and for a
    // full list whose result can store the object, as the Full of a linear value does.  With room, the list
    // keeps the object as its last element.  In a full list, the object ends with the argument that holds it.
    bool add_to_list(const CallFacts& facts, const std::vector<Argument>& arguments, std::size_t index, int place) {
        const Argument& argument = arguments[index];
        int const position = position_of_new(facts.callee, arguments);
        tree const object = element_class(argument.held);
        if (index != 1 || position == 0 || object == NULL_TREE || is_indirect_type(argument.parameter)) {
            return false;
        }
        if (position != kFullList) {
            int const list = arguments[0].places[0];
            note_home(list, place);
            kept_objects_.push_back(KeptObject{place, list, argument.held, {}, true, position});
            return true;
        }
        // A run of bytes can hold an object of each type.
        const TypeSet& stored = inline_types(facts.result);
        return !std::binary_search(stored.begin(), stored.end(), static_cast<unsigned>(TYPE_UID(object)))
            && !std::binary_search(stored.begin(), stored.end(), ~0U);
    }

    void take_moved(const CallFacts& facts, const std::vector<Argument>& arguments, std::size_t index, int place) {
        const Argument& argument = arguments[index];
        // A constructor that moves the object can have more parameters, each with a
        // default, such as the key of a whole move (foundation/core/WholeMove.h).  It can
        // be a template, as the one of an Option, so move_fn_p does not tell it.
        bool const is_whole_build = facts.is_constructor && index == 1
                                 && element_class(facts.result) == element_class(argument.held)
                                 && sufficient_parms_p(TREE_CHAIN(FUNCTION_FIRST_USER_PARMTYPE(facts.callee)));
        note_moved(place);
        note_moved_out(place, argument.held);
        note_whole_move(facts, arguments, index, place, is_whole_build);
        if (is_whole_build) {
            transfer_loans(place, facts.built, argument.held, NULL_TREE, MoveKind::whole);
            note_kept(place, facts.built, argument.held);
            return;
        }
        if (facts.is_assignment && index == 1) {
            int const target = arguments[0].places.empty() ? kNoPlace : arguments[0].places[0];
            transfer_loans(place, target, argument.held, NULL_TREE, MoveKind::whole);
            note_kept(place, target, argument.held);
            return;
        }
        if (add_to_list(facts, arguments, index, place)) {
            return;
        }
        if (!can_hold_object(facts.result, argument.held)) {
            // An owner inside the object can go on in the result.
            int const holder = facts.is_constructor ? facts.built : facts.result_place;
            bool const gives_inner = holder != kNoPlace && places_.root_decl(holder) != places_.root_decl(place)
                                  && can_hold_owner(facts.result, ended_parts(argument.held));
            tree const result = gives_inner ? facts.result : NULL_TREE;
            end_by_call(facts, argument, index, place, result);
            if (gives_inner) {
                transfer_loans(place, holder, argument.held, result, MoveKind::consume);
                hold_owner(holder, place, argument.held);
                return;
            }
            // A different argument can keep the object, as the pointer of a construct
            // does.
            std::vector<Keeper> const keepers = keepers_of(arguments, index, place);
            int const keeper = keepers.size() == 1 ? keepers.front().place : kNoPlace;
            if (keepers.size() > 1) {
                send_to_homes(taking_of_parameter(facts.callee, index, argument.held), place, argument.held, keepers,
                              false, kNoPlace);
            } else if (keeper == kNoPlace) {
                transfer_loans(place, kNoPlace, argument.held, NULL_TREE, MoveKind::consume);
            } else {
                kept_objects_.push_back(KeptObject{place, keeper, argument.held, {}, false});
            }
            return;
        }
        // The owner goes on in the result, unless the body of the callee ends it.
        // The callee can also keep it in a different argument.
        bool is_kept_elsewhere = false;
        for (std::size_t other = 0; other < arguments.size() && !facts.is_constructor; ++other) {
            const Argument& holder = arguments[other];
            is_kept_elsewhere = is_kept_elsewhere
                             || (other != index && holder.is_write && is_indirect_type(holder.parameter)
                                 && !holder.is_closure && can_hold_object(holder.held, argument.held));
        }
        int const kept = is_kept_elsewhere ? kNoPlace : facts.is_constructor ? facts.built : facts.result_place;
        if (kept != kNoPlace && places_.root_decl(kept) == places_.root_decl(place)) {
            transfer_loans(place, kNoPlace, argument.held, NULL_TREE, MoveKind::consume);
            return;
        }
        End end = make_end(EndKind::call, place);
        end.callee = facts.callee;
        end.taking = taking_of_parameter(facts.callee, index, argument.held);
        end.taking.keeps_right = true;
        if (!facts.is_constructor) {
            is_rvalue_end_ = true;
            end_loans(place, end, argument.held, NULL_TREE);
            is_rvalue_end_ = false;
            note_taking(place, end.taking);
        }
        // A different argument can keep the object, as the list of an append does, and the
        // result can hold it too, as a refused element.  The body of the callee tells the home.
        std::vector<Keeper> const keepers =
            is_kept_elsewhere ? keepers_of(arguments, index, place) : std::vector<Keeper>{};
        std::vector<int> asked{kResultHome};
        for (const Keeper& keeper : keepers) {
            asked.push_back(keeper.index);
        }
        int const known = !keepers.empty() ? one_home(facts.callee, index, asked) : kNoAnswer;
        for (const Keeper& keeper : keepers) {
            if (known == keeper.index && keeper.place != kNoPlace) {
                note_home(keeper.place, place);
                kept_objects_.push_back(KeptObject{place, keeper.place, argument.held, {}, true});
                return;
            }
        }
        if (known == kResultHome && facts.result_place != kNoPlace) {
            transfer_loans(place, facts.result_place, argument.held, NULL_TREE, MoveKind::whole);
            hold_owner(facts.result_place, place, argument.held);
            return;
        }
        if (std::any_of(keepers.begin(), keepers.end(), [](const Keeper& one) { return one.place != kNoPlace; })) {
            send_to_homes(end.taking, place, argument.held, keepers, true, facts.result_place);
            return;
        }
        // A result or a built object that keeps the object takes it whole.
        transfer_loans(place, kept, argument.held, NULL_TREE, kept != kNoPlace ? MoveKind::whole : MoveKind::consume);
        if (kept != kNoPlace) {
            hold_owner(kept, place, argument.held);
        } else if (!is_kept_elsewhere && parameter_index(place) >= 0 && !is_given_parameter(place)
                   && !can_hold_object(TREE_TYPE(TREE_TYPE(function_)), argument.held)) {
            note_ended(place, argument.held);
        }
    }

    // The path moves the object at PLACE away.
    void note_moved(int place) {
        if (places_.depth(place) == 0) {
            state_.moved.insert(root_id(place));
        }
    }

    // The call of FACTS takes the object at PLACE by an rvalue at the argument INDEX
    // (the moves).  A move constructor or a move assignment of the class of the
    // object leaves it moved from.  A different call by an rvalue reference can
    // move it in its body, which counts for the effect of this body only.  A move
    // assignment of an object to itself is the kind self-move of the rule
    // must-consume, and no event.
    void note_whole_move(const CallFacts& facts, const std::vector<Argument>& arguments, std::size_t index, int place,
                         bool is_whole_build) {
        const Argument& argument = arguments[index];
        if (!argument.is_named) {
            return;
        }
        // A consuming call of a base part, as a handle that closes the end that it
        // derives from, counts only for the unbinds of the whole object.
        if (!is_whole_of(place, argument.held)) {
            if (!facts.is_constructor && !facts.is_assignment && is_indirect_type(argument.parameter)
                && has_complex_move(argument.held) && !is_try_door(facts.callee)) {
                MoveEvent lifted;
                lifted.location = location_;
                lifted.text = "a call of " + qualified_name(facts.callee) + " with " + places_.text(place)
                            + ", which can unbind it";
                lifted.is_call = true;
                lifted.is_effect_only = true;
                lifted.is_consuming_call = true;
                lifted.is_lifted = true;
                lifted.taking = taking_of_parameter(facts.callee, index, argument.held);
                note_move(whole_of_parts(place), std::move(lifted));
            }
            return;
        }
        bool const is_self_move =
            facts.is_assignment && index == 1
            && std::find(arguments[0].places.begin(), arguments[0].places.end(), place) != arguments[0].places.end();
        bool const is_whole_move = is_whole_build || (facts.is_assignment && index == 1);
        if (is_self_move) {
            return;
        }
        if (is_whole_move || (is_indirect_type(argument.parameter) && !is_try_door(facts.callee))) {
            note_emptied(place, argument.held);
        }
        if (!is_whole_move) {
            if (is_indirect_type(argument.parameter)) {
                tree const name = named_root(argument.node, true);
                note_move_call(facts.callee, index, argument.held, place, true,
                               name != NULL_TREE ? DECL_UID(name) : 0U);
            }
            return;
        }
        MoveEvent move;
        move.location = location_;
        move.text = "a move of " + places_.text(place);
        // A move into a parameter by value of a try_ door is no move that the rule
        // use-after-move judges by the name.
        bool const is_into_try =
            facts.built != kNoPlace
            && std::find(try_slots_.begin(), try_slots_.end(), places_.root_decl(facts.built)) != try_slots_.end();
        tree const name = is_into_try ? NULL_TREE : named_root(argument.node, true);
        move.name = name != NULL_TREE ? DECL_UID(name) : 0U;
        note_move(place, std::move(move));
    }

    // A move keeps the owner at PLACE in the object at TO.  An owner of the caller
    // that goes to a different object of the caller, or to an object that the body
    // does not know, leaves its place.  A caller that gives its owner by a move
    // knows that.
    void note_kept(int place, int to, tree type) {
        if (to != kNoPlace && parameter_index(to) >= 0 && parameter_index(place) >= 0) {
            note_home(to, place);
        }
        if (to != kNoPlace && (parameter_index(to) < 0 || parameter_index(place) < 0)) {
            hold_owner(to, place, type);
        } else if (parameter_index(place) >= 0 && !is_given_parameter(place)) {
            note_ended(place, type);
        }
    }

    // True when the callee can run the closure of LOAN through ARGUMENT: the closure itself, a
    // class that hides its callable, or an object with the closure in its bytes.  A value that
    // only came from a call with the closure, as the Box of mint_box_built, runs nothing.
    static bool can_run_closure(const Argument& argument, const Loan& loan) {
        tree const held = element_class(argument.held);
        if (argument.is_closure || is_erased_call_class(held)) {
            return true;
        }
        if (held == NULL_TREE || !CLASS_TYPE_P(held)) {
            return false;
        }
        const TypeSet& own = inline_types(held);
        return std::binary_search(own.begin(), own.end(), loan.closure);
    }

    // The closure that the callee runs when it runs the closure of LOAN through ARGUMENT
    // (RunNode): the closure itself, or the class that hides it there.
    static unsigned run_closure_of(const Argument& argument, const Loan& loan) {
        const TypeSet& closures = closures_in(argument.held);
        bool const is_seen = std::binary_search(closures.begin(), closures.end(), loan.closure);
        tree const held = element_class(argument.held);
        return !is_seen && is_erased_call_class(held) ? TYPE_UID(held) : loan.closure;
    }

    // Each closure of ARGUMENTS reads its captured objects.  With CALL 0 the read counts each
    // event before the call.  A different CALL is the number of a call that takes two closures
    // or more, also inside of one argument, and then the read counts only what the other
    // closures of that call do.  Complexity: the captures of the closures times the moved
    // places.
    void read_captures(const std::vector<Argument>& arguments, int call, tree callee) {
        for (std::size_t index = 0; index < arguments.size(); ++index) {
            for (int loan : arguments[index].loans) {
                if (loans_[loan].source != LoanSource::capture || loans_[loan].place == kNoPlace
                    || !can_run_closure(arguments[index], loans_[loan])) {
                    continue;
                }
                HistoryRead read;
                read.call = call;
                if (call != 0) {
                    read.argument = static_cast<int>(index);
                    read.closure = run_closure_of(arguments[index], loans_[loan]);
                    read.callee = function_id(callee);
                }
                read_by_closure(loans_[loan].place, taking_of_capture(loans_[loan].closure, loans_[loan].field), read);
            }
        }
    }

    // Adds NODE to the runs of the body after the node BEFORE, and gives its index.
    int add_run_node(RunNode&& node, int before) {
        node.before = before;
        reading_.runs.nodes.push_back(std::move(node));
        return static_cast<int>(reading_.runs.nodes.size()) - 1;
    }

    // The body of a closure reads or moves an object that the closure itself captures.  The
    // order counts only beside a closure that the closure gives.
    void note_own_run(RunNode::Kind kind) {
        if (!orders_closures_ || closure_ == 0) {
            return;
        }
        RunNode node;
        node.kind = kind;
        node.called = closure_;
        node.closures.push_back(closure_);
        state_.ran = add_run_node(std::move(node), state_.ran);
    }

    // A call of CALLEE with the result RESULT can run each closure of the caller that
    // ARGUMENTS give it, after each one that the path ran before (the reads of a capture).
    // The body does not see when an object that hides its callable runs, so a closure that
    // goes into one has no order.  An implicit copy or move runs nothing.  Complexity: the
    // closures of the arguments.
    void note_runs(tree callee, tree result, const std::vector<Argument>& arguments) {
        if (!state_.is_reachable || given_closures_.empty()
            || (callee != NULL_TREE && DECL_ARTIFICIAL(callee) && !LAMBDA_FUNCTION_P(callee))) {
            return;
        }
        RunNode node;
        std::size_t count = 0;
        for (const Argument& argument : arguments) {
            for (unsigned const closure : closures_in(argument.held)) {
                if (std::binary_search(given_closures_.begin(), given_closures_.end(), closure)) {
                    add_types(node.closures, TypeSet{closure});
                    ++count;
                }
            }
        }
        if (count == 0) {
            return;
        }
        if (is_erased_call_class(result)) {
            add_types(reading_.runs.unordered, node.closures);
        }
        node.function = function_id(callee);
        node.called = closure_of_call(callee);
        node.is_shared = count > 1;
        state_.ran = add_run_node(std::move(node), state_.ran);
    }

    // A call can run a closure, and then its body takes the captured objects.  GIVEN is the
    // argument that gives the closure, and ARGUMENT is its index in the call.
    void take_capture(int index, const Argument& given, int argument) {
        Loan const loan = loans_[index];
        if (loan.place == kNoPlace) {
            return;
        }
        End end = make_end(EndKind::call, loan.place);
        end.is_closure = true;
        end.taking = taking_of_capture(loan.closure, loan.field);
        // The body of the closure can move the captured object (the moves).
        tree captured = places_.type(loan.place);
        captured = captured != NULL_TREE && TREE_CODE(captured) == REFERENCE_TYPE ? TREE_TYPE(captured) : captured;
        if (!is_indirect_type(captured) && has_complex_move(captured)) {
            note_rebuild(loan.place, end.taking);
            MoveEvent move;
            move.location = location_;
            move.text = "a call of a closure that captures " + places_.text(loan.place) + ", which can move it";
            move.is_call = true;
            move.call = calls_;
            move.argument = argument;
            move.closure = run_closure_of(given, loan);
            move.taking = end.taking;
            note_move(loan.place, std::move(move));
        }
        if (state_.is_reachable) {
            for (std::size_t other = 0; other < loans_.size(); ++other) {
                const Loan& known = loans_[other];
                bool const is_same_capture = known.source == LoanSource::capture && known.closure == loan.closure;
                End made = end;
                if (!is_same_capture && places_.overlaps(known.place, loan.place)
                    && ends_loan(known, loan.place, made, places_.type(loan.place))) {
                    end_loan(static_cast<int>(other), made);
                }
            }
        }
        note_taking(loan.place, end.taking);
    }

    // True for an argument whose object can keep a borrow that the callee stores
    // (the stores of a borrow): a pointer or a reference that writes its object,
    // also the object of a member function, of a class that holds a borrow.
    static bool is_holder_argument(const Argument& argument) {
        return argument.parameter != NULL_TREE && is_indirect_type(argument.parameter) && !argument.is_rvalue
            && !argument.is_closure && !is_const_target(argument.parameter) && argument.held != NULL_TREE
            && holds_borrow(argument.held);
    }

    // The class of the object that the callee can write through ARGUMENT, when that object can keep a
    // borrow, or null (the stores of a borrow).  A reference and a pointer name the object, and so does a
    // borrow class by value, as a Ref or a View.  An object behind const keeps a borrow only in a
    // mutable member (keeps_borrow_behind_const), as holder_class of escape.cpp reads it.
    static tree holder_class(const Argument& argument) {
        if (argument.parameter == NULL_TREE || argument.is_closure) {
            return NULL_TREE;
        }
        bool const is_indirect = is_indirect_type(argument.parameter);
        tree const held = is_indirect ? argument.held : borrow_target(argument.parameter);
        if ((is_indirect && argument.is_rvalue) || held == NULL_TREE || !holds_borrow(held)) {
            return NULL_TREE;
        }
        bool const is_const = is_indirect ? is_const_target(argument.parameter) : TYPE_READONLY(held) != 0;
        return is_const && !keeps_borrow_behind_const(held) ? NULL_TREE : held;
    }

    // The places of the objects that the callee can write through ARGUMENT, which holder_class
    // admits.  An element of a View stands behind a local, and the objects are then those that the
    // borrow in front of the element can name (lenders_behind).
    std::vector<int> holder_places(const Argument& argument) {
        if (!is_indirect_type(argument.parameter)) {
            return places_that_own(argument.loans, borrow_target(argument.parameter));
        }
        std::vector<int> found;
        for (int const place : argument.places) {
            bool const is_behind_local = places_.has_dereference(place) && VAR_P(places_.root_decl(place));
            if (is_behind_local) {
                add_indices(found, lenders_behind(argument.node, place, argument.loans).places);
            } else {
                add_index(found, place);
            }
        }
        return found;
    }

    // True when CRUCIBLE_LIFETIMEBOUND marks the parameter at INDEX of CALLEE.
    static bool is_marked_argument(tree callee, std::size_t index) {
        tree const function = DECL_CLONED_FUNCTION_P(callee) ? DECL_CLONED_FUNCTION(callee) : callee;
        std::size_t position = 0;
        for (tree parameter = DECL_ARGUMENTS(function); parameter != NULL_TREE;
             parameter = DECL_CHAIN(parameter), ++position) {
            if (position == index) {
                return is_lifetime_bound_parameter(parameter);
            }
        }
        return false;
    }

    // A member function that stores an address of its own object, or of a member
    // of it, in a member of that object (stores_own_part) gives the local of its
    // object a shared loan of that object, as a constructor of such a class does
    // (loans_of_call).  The holder of a store keeps no loan of its own storage
    // (give_stored_loans), so this loan is made here.
    void note_own_part_store(const CallFacts& facts, const std::vector<Argument>& arguments) {
        if (!state_.is_reachable || facts.callee == NULL_TREE || arguments.empty() || facts.is_copy
            || DECL_CONSTRUCTOR_P(facts.callee) || !is_holder_argument(arguments[0])
            || !stores_own_part(facts.callee)) {
            return;
        }
        for (int place : arguments[0].places) {
            if (places_.has_dereference(place) || !VAR_P(places_.root_decl(place))) {
                continue;
            }
            Loan loan;
            loan.place = place;
            loan.named = place;
            loan.source = LoanSource::call;
            loan.is_class_borrow = true;
            loan.is_self = true;
            add_index(state_.loans[root_id(place)], add_loan(std::move(loan)));
        }
    }

    // True when a call gave the argument KEPT, and that call got the object at PLACE only for
    // reading, as the key of `table.for_key(key).set(run)`.  Then the result names a different
    // object, unless a const object of the class can give a place for writing
    // (gives_place_for_writing).  A mark or a door that proves the borrow of the object keeps
    // it.  Complexity: linear in the loans of the argument, and the walk of the class.
    bool is_lent_for_reading(const Argument& kept, int place) const {
        bool is_found = false;
        for (int index : kept.loans) {
            const Loan& loan = loans_[index];
            if (loan.place == kNoPlace || !places_.holds(loan.place, place)) {
                continue;
            }
            if (loan.is_unique || loan.is_lent) {
                return false;
            }
            is_found = true;
        }
        return is_found && !gives_place_for_writing(places_.type(place));
    }

    // The loans of LENT that a store through KEPT can give to the object at PLACE.  An object
    // that a call got only for reading takes no borrow that a View or a Ref took from a
    // different one.  The rule keeps each other loan there, so a const_cast in the callee
    // still gives a finding for a borrow with a direct proof (fail closed).
    std::vector<int> loans_into(const Argument& kept, int place, std::vector<int> lent) const {
        auto const is_changed = [this](int loan) { return loans_[loan].is_changed; };
        if (std::any_of(lent.begin(), lent.end(), is_changed) && is_lent_for_reading(kept, place)) {
            lent.erase(std::remove_if(lent.begin(), lent.end(), is_changed), lent.end());
        }
        return lent;
    }

    // True when only the types tell that KEPT can name the object at PLACE, and the borrow
    // came from a copy of a parameter.  table.like(Entry{given}) gives a row of the table,
    // and the View that the copy holds names no row, so a store into the row does not reach
    // the caller.  Complexity: linear in the loans of the argument.
    bool is_guessed_from_copy(const Argument& kept, int place) const {
        bool is_found = false;
        for (int index : kept.loans) {
            const Loan& loan = loans_[index];
            if (loan.place == place && !(loan.is_of_copy && loan.is_guess)) {
                return false;
            }
            is_found = is_found || loan.place == place;
        }
        return is_found && !kept.is_named;
    }

    // A call that can store a borrow of one argument in the object of a different
    // argument, a holder (the stores of a borrow).  A holder of the caller, through a
    // parameter by a reference or a pointer, gives the effect on that parameter a
    // step.  A local holder gets a loan of each other argument that its class can
    // borrow, with the call as the condition of the loan, and the end of the unit
    // keeps a use of the loan only when the callee stores that argument there.
    // Complexity: the square of the arguments, times the loans of an argument.
    void note_stores(const CallFacts& facts, const std::vector<Argument>& arguments) {
        note_own_part_store(facts, arguments);
        if (!state_.is_reachable || facts.callee == NULL_TREE || facts.is_copy || arguments.size() < 2
            || DECL_DESTRUCTOR_P(facts.callee) || fndecl_built_in_p(facts.callee)) {
            return;
        }
        for (std::size_t holder = 0; holder < arguments.size(); ++holder) {
            const Argument& kept = arguments[holder];
            tree const held = holder_class(kept);
            if (held == NULL_TREE) {
                continue;
            }
            std::vector<int> const holders = holder_places(kept);
            Taking const taking = taking_of_parameter(facts.callee, holder, held);
            for (std::size_t source = 0; source < arguments.size(); ++source) {
                const Argument& given = arguments[source];
                if (source == holder || given.parameter == NULL_TREE) {
                    continue;
                }
                bool const is_marked = is_marked_argument(facts.callee, source);
                bool const states_store = is_marked && !facts.is_constructor && !holds_borrow(facts.result);
                StoreCall const call{taking.key, taking.callee, static_cast<int>(source), is_marked, states_store};
                // A closure that the body builds names each object that it captures,
                // and not only the objects that its result borrows, so a holder
                // takes no step through it (fail open).  A closure parameter that
                // the body gives on is no closure object here, and its step follows
                // the parameter.  A local holder also takes the loans of the result
                // by the route of the holder.
                std::set<StoreStep> const steps =
                    given.is_closure ? std::set<StoreStep>{} : store_steps_of(given, call);
                for (int place : holders) {
                    if (is_guessed_from_copy(kept, place)) {
                        continue;
                    }
                    if (is_object_of_caller(place)) {
                        std::vector<int> const lent =
                            loans_of_argument(given.node, given.parameter, held, false, -1, false);
                        note_frame_stores(place, loans_into(kept, place, lent), given, call);
                        add_store_steps(place, steps);
                        note_sibling_borrows(place, lent, call);
                    } else if (!places_.has_dereference(place) && VAR_P(places_.root_decl(place))) {
                        give_stored_loans(place, given, held, call);
                        if (!steps.empty()) {
                            store_steps_[DECL_UID(places_.root_decl(place))].insert(steps.begin(), steps.end());
                        }
                    }
                }
            }
        }
    }

    // True when code can store a borrow in the object of LOAN through the loan: a unique borrow, or a
    // shared one of an object whose mutable member keeps a borrow (the stores of a borrow).
    bool can_keep_borrow(const Loan& loan) const {
        return loan.is_unique || (loan.place != kNoPlace && keeps_borrow_behind_const(class_at(loan.place)));
    }

    // The captures among the loans HELD of a closure, each at an object that the closure can write and
    // that can hold a borrow.  A capture of a local reference, as the element of a range loop, gives
    // each object that the reference can name (places_that_own).
    // Complexity: the captures times the loans of such a reference.
    std::vector<Loan> keeping_captures(const std::vector<int>& held) const {
        std::vector<Loan> found;
        for (int const at : held) {
            const Loan& capture = loans_[at];
            tree const holder = capture.place != kNoPlace ? class_at(capture.place) : NULL_TREE;
            if (capture.source != LoanSource::capture || holder == NULL_TREE || !holds_borrow(holder)
                || !can_keep_borrow(capture)) {
                continue;
            }
            std::vector<int> places{capture.place};
            if (places_.has_dereference(capture.place) && VAR_P(places_.root_decl(capture.place))) {
                std::vector<int> behind;
                add_loans_of_local(behind, places_.root_decl(capture.place));
                places = places_that_own(behind, holder);
            }
            for (int const place : places) {
                found.push_back(capture);
                found.back().place = place;
            }
        }
        return found;
    }

    // A call that gets a closure can run it, and the body of the closure can store a
    // borrow in an object that it captures, as an arm of match does (the stores of a
    // closure).  Each captured object that the closure can write is a holder.  It can
    // get a borrow of each other captured object, of each capture by value, and of
    // each other argument of the call.  The condition of such a loan is the store of
    // the body, so the end of the unit drops a loan that no store makes.  Complexity:
    // the square of the captures and of the arguments, times the loans of each one.
    void note_closure_stores(const std::vector<Argument>& arguments) {
        for (std::size_t index = 0; state_.is_reachable && index < arguments.size(); ++index) {
            std::vector<int> const held = arguments[index].loans;
            for (const Loan& keeper : keeping_captures(held)) {
                tree const holder = class_at(keeper.place);
                std::uint64_t const key = capture_key(keeper.closure, keeper.field);
                for (int other : held) {
                    Loan const lender = loans_[other];
                    bool const is_capture = lender.source == LoanSource::capture;
                    if (is_capture && (lender.closure != keeper.closure || lender.field == keeper.field)) {
                        continue;
                    }
                    std::vector<int> lent;
                    if (!is_capture) {
                        lent.push_back(other);
                    } else {
                        add_capture_loans(other, holder, lent);
                    }
                    int const source = is_capture ? source_of_capture(lender.field) : kFromValueCapture;
                    StoreCall const call{key, kNoCallee, source, false};
                    note_frame_loans(keeper.place, lent, is_capture ? lender.place : kNoPlace, NULL_TREE, call);
                    keep_closure_store(keeper.place, lent, store_steps_at(lender.place, is_capture, call), call);
                }
                for (std::size_t given = 0; given < arguments.size(); ++given) {
                    const Argument& argument = arguments[given];
                    if (given == index || argument.parameter == NULL_TREE || argument.is_closure) {
                        continue;
                    }
                    StoreCall const call{key, kNoCallee, kFromArgument, false};
                    std::vector<int> const lent =
                        loans_of_argument(argument.node, argument.parameter, holder, false, -1, false);
                    note_frame_stores(keeper.place, lent, argument, call);
                    keep_closure_store(keeper.place, lent, store_steps_of(argument, call), call);
                }
            }
        }
    }

    // The object at PLACE can keep the loans LENT, with the store CALL of a closure as
    // their condition.  A local gets the loans, and it keeps the steps STEPS for a later
    // store of the local.  An object of the caller gives the effect of this body the
    // steps.
    void keep_closure_store(int place, const std::vector<int>& lent, const std::set<StoreStep>& steps,
                            const StoreCall& call) {
        if (keeper_parameter(place) >= 0) {
            add_store_steps(place, steps);
            note_sibling_borrows(place, lent, call);
        } else if (!places_.has_dereference(place) && VAR_P(places_.root_decl(place))) {
            add_stored_loans(place, lent, call);
            if (!steps.empty()) {
                store_steps_[DECL_UID(places_.root_decl(place))].insert(steps.begin(), steps.end());
            }
        }
    }

    // The steps of the call CALL that can store a borrow of the captured object at
    // PLACE: one for each parameter that the object is or whose borrow it holds
    // (store_steps_of).  IS_CAPTURED tells that the closure captures the object by a
    // reference, and not a borrow of it.
    std::set<StoreStep> store_steps_at(int place, bool is_captured, const StoreCall& call) {
        std::vector<int> found;
        std::set<StoreStep> earlier;
        if (place != kNoPlace && parameter_index(place) >= 0) {
            found.push_back(place);
        } else if (place != kNoPlace) {
            std::set<StoreStep>* const outer = std::exchange(read_steps_, &earlier);
            add_held_parameters(places_.root_decl(place), found);
            read_steps_ = outer;
        }
        std::set<StoreStep> made;
        std::vector<int> const lent = place != kNoPlace ? loans_of_place(place) : std::vector<int>{};
        for (int named : found) {
            bool const is_borrow = !is_captured && is_own_part_of(place, named);
            Lending const lending = is_borrow ? Lending::borrow : lending_of(named, place, lent);
            made.insert(StoreStep{call, parameter_index(named), named, Guess::none, lending});
        }
        add_earlier_steps(made, earlier, call);
        return made;
    }

    // Adds to MADE the steps of the call CALL for a borrow of EARLIER: one that an earlier
    // call can store in a local of the argument, or a guess.  The local then holds that
    // borrow, so only an earlier borrow of the object of a parameter stays one.  A guess
    // that a closure stores gives no claim on a mark (the guessed stores).  The earlier
    // call is no condition here, so a finding of a new kind must not trust such a step (the
    // borrows of a local).
    static void add_earlier_steps(std::set<StoreStep>& made, const std::set<StoreStep>& earlier,
                                  const StoreCall& call) {
        for (const StoreStep& step : earlier) {
            Guess const known = step.call.source >= 0 && step.guess == Guess::none ? Guess::types : step.guess;
            Guess const guess = call.callee == kNoCallee ? guess_in_closure(known) : known;
            Lending const lending = step.lending == Lending::borrow ? Lending::borrow : Lending::held;
            made.insert(StoreStep{call, step.source, step.named, guess, lending});
        }
    }

    // The steps of the call CALL that can store a borrow of the argument GIVEN in a
    // holder: one for each parameter whose borrow GIVEN holds (the stores of a
    // borrow).  A borrow that an earlier call can store in a local of GIVEN counts as
    // one that the local holds (fail closed).
    std::set<StoreStep> store_steps_of(const Argument& given, const StoreCall& call) {
        std::set<StoreStep> made;
        // A value that holds no borrow carries none into the holder.
        if (!is_indirect_type(given.parameter) && !holds_borrow(given.parameter)) {
            return made;
        }
        std::set<StoreStep> earlier;
        int const object = object_of_argument(given);
        for (int named : read_store_sources(given.node, earlier)) {
            int const source = parameter_index(named);
            if (source >= 0) {
                made.insert(StoreStep{call, source, named, Guess::none, lending_of(named, object, given.loans)});
            }
        }
        add_earlier_steps(made, earlier, call);
        return made;
    }

    // The local at the root of PLACE, a holder of the class HELD, gets the loans that
    // a value of HELD can take from the argument GIVEN, with the call CALL as their
    // condition (the stores of a borrow).  A loan that has a condition keeps it.  A
    // loan of the holder itself is none: the call writes that storage when it
    // stores, as set() of an array writes the element that it takes.
    void give_stored_loans(int place, const Argument& given, tree held, const StoreCall& call) {
        add_stored_loans(place, loans_of_argument(given.node, given.parameter, held, false, -1, false), call);
    }

    // The local at the root of PLACE gets the loans LENT, with the call CALL as their
    // condition (give_stored_loans).  A loan that an earlier call stored gets CALL as one
    // more condition.  Past kMostCarriers it gets none, so the loan counts more often
    // (fail closed).  A loan that only a bound function brings ends there, and past
    // kMostChainedLoans too, because each condition of it must hold (the bound calls).
    static constexpr std::size_t kMostCarriers = 4;
    void add_stored_loans(int place, const std::vector<int>& lent, const StoreCall& call) {
        std::vector<int> made;
        for (int loan : lent) {
            if (places_.overlaps(loans_[loan].place, place)) {
                continue;
            }
            Loan stored = loans_[loan];
            stored.member = 0;
            if (stored.store.source < 0) {
                stored.store = call;
                stored.stored_at = location_;
            } else if (!(stored.store == call) && stored.carriers.count(call) == 0) {
                bool const has_room = stored.carriers.size() < kMostCarriers;
                bool const is_bound = is_of_bound_call(stored) || is_bound_store(call);
                if (is_bound && (!has_room || chained_loans_ >= kMostChainedLoans)) {
                    continue;
                }
                if (has_room) {
                    stored.carriers.insert(call);
                }
            }
            add_index(made, add_derived_loan(std::move(stored), loan));
        }
        if (!made.empty()) {
            add_indices(state_.loans[root_id(place)], made);
        }
    }

    // The object that the assignment operator of FACTS writes holds the loans of the
    // assigned value.  A copy or a move of its class gives a whole local a new value,
    // so the local keeps no old loan.  Each other operator can write one member, as
    // kept = 1 writes a number beside a View, so the local keeps its loans too.  A
    // member keeps the loans of the other members.
    void store_assigned_object(const CallFacts& facts, const std::vector<Argument>& arguments) {
        if (arguments.size() != 2) {
            return;
        }
        int const place = arguments[0].places.empty() ? kNoPlace : arguments[0].places[0];
        bool const is_borrowed_target = place == kNoPlace || places_.has_dereference(place);
        if (is_borrowed_target && arguments[0].held != NULL_TREE && holds_borrow(arguments[0].held)) {
            std::vector<int> given = arguments[1].loans;
            add_indices(given, arguments[1].assumed);
            store_behind_borrow(lenders_behind(arguments[0].node, place, arguments[0].loans), arguments[1].node,
                                arguments[0].held, given);
        }
        if (place == kNoPlace) {
            return;
        }
        // A copy of the object behind the reference that a call gives has the borrows in this object.  It is no
        // borrow of a lender that has no storage for its target (is_bare_lender).
        tree const source = strip_value(arguments[1].node);
        bool const is_behind = facts.is_copy && is_door_call(source) && is_indirect_type(TREE_TYPE(source))
                            && is_bare_lender(source, arguments[1].held);
        std::vector<int> const behind =
            is_behind ? loans_behind_reference(source, arguments[1].held) : std::vector<int>{};
        std::vector<int> lent = behind.empty() ? arguments[1].loans : behind;
        add_indices(lent, arguments[1].assumed);
        if (facts.is_copy) {
            note_replaced_part(place);
            store_in_lender(place, lent);
        }
        if (places_.has_dereference(place) || !holds_borrow(TREE_TYPE(places_.root_decl(place)))) {
            return;
        }
        note_parameter_copies(place, arguments[1].node);
        int const id = root_id(place);
        if (places_.depth(place) == 0 && facts.is_copy) {
            state_.loans.erase(id);
            note_replaced(id);
        }
        if (places_.depth(place) != 0) {
            give_member_loans(place, with_member(lent, NULL_TREE));
        } else if (!lent.empty()) {
            add_indices(state_.loans[id], lent);
        }
    }

    // The object that a call builds holds the loans of the call.
    void store_built_object(tree call, tree slot, bool is_constructor) {
        tree object = NULL_TREE;
        if (TREE_CODE(call) == AGGR_INIT_EXPR) {
            object = slot;
        } else if (is_constructor && argument_count(call) >= 1) {
            // A constructor that builds its object through a pointer that names a
            // place, as the result of a placement new, stores the object into that
            // place (the places).
            int const place = place_through_pointer(argument_at(call, 0));
            if (place != kNoPlace) {
                tree const callee = cp_get_callee_fndecl_nofold(call);
                note_parameter_copies(place, call);
                note_stored(place, call, DECL_CONTEXT(callee));
                note_built(place);
                store_through_pointer(place, loans_of_call(call));
                return;
            }
            object = object_of(argument_at(call, 0));
        }
        if (object != NULL_TREE && TREE_CODE(object) == COMPONENT_REF && holds_borrow(TREE_TYPE(object))) {
            note_sibling_borrows(place_of_lvalue(object), loans_of_call(call));
            note_copied_member(place_of_lvalue(object), copied_place(call));
        }
        if (object == NULL_TREE || !VAR_P(object) || DECL_HAS_VALUE_EXPR_P(object) || TREE_STATIC(object)
            || !holds_borrow(TREE_TYPE(object))) {
            return;
        }
        note_parameter_copies(places_.root(object), call);
        std::vector<int> loans = loans_of_call(call);
        int const id = static_cast<int>(DECL_UID(object));
        state_.loans.erase(id);
        if (!loans.empty()) {
            state_.loans.emplace(id, std::move(loans));
        }
    }

    tree function_;
    bool reads_uses_;
    tree closure_object_ = NULL_TREE;
    unsigned closure_ = 0;
    // The closures that the parameters give, and true when they give two or more, so their
    // order counts (the reads of a capture).
    TypeSet given_closures_;
    bool orders_closures_ = false;
    int calls_ = 0;  // the calls that the walk read, which numbers the call of a closure (the reads of a capture)
    // For each call with the result bool: the first node of the histories that it made, and
    // the node after the last one (the refused calls).
    std::unordered_map<tree, std::pair<int, int>> nodes_of_calls_;
    location_t location_ = UNKNOWN_LOCATION;
    // The walk is in the object of a member access or of an element, and the name
    // whose part the outermost access read (the parts of the moves).
    bool is_access_base_ = false;
    tree access_base_decl_ = NULL_TREE;
    // The object that the call in hand initializes.
    tree result_slot_ = NULL_TREE;
    // The member or base part that the initializer in hand builds inside of a different
    // initializer, or kNoPlace.
    int built_part_ = kNoPlace;
    // The objects that a different argument of the call in hand keeps.
    struct KeptObject {
        int from = kNoPlace;
        int to = kNoPlace;
        tree type = NULL_TREE;
        // The result and the object at TO, when the callee can give the object to each of them.
        std::vector<std::pair<int, HomeCall>> homes{};
        bool is_carried = false;  // the walk knows that the callee gives the object to TO
        int position = 0;  // the position of the object in the list at TO (the counted lists)
    };
    std::vector<KeptObject> kept_objects_;
    std::vector<Exchange> exchanges_;
    // The number of each split, by the loan and the place of the call, and the exits of the body
    // for each parameter by a reference (the homes of an owner).
    std::map<std::pair<int, location_t>, int> splits_;
    int split_count_ = 0;
    bool is_past_bound_ = false;  // the walk stopped (the bound)
    std::set<int> lenders_;  // the captures with assumed loans, by the DECL_UID of the field (the order in a body)
    std::map<int, Homes> exits_;
    // The temporaries with an end of the full expression in hand.
    std::vector<tree> temporaries_;
    // True where the hidden cursor of a range loop is a use.
    bool reads_cursors_ = false;
    // True while the event in hand takes an object by a move.
    bool is_rvalue_end_ = false;
    // True while the walk names an object that the expression does not read: the
    // object of a refill door, or a capture by a reference (the moves).
    bool is_unread_object_ = false;
    // The temporaries of the parameters by value of the try_ doors in hand (the
    // moves).
    std::vector<tree> try_slots_;
    // The name that the argument in hand gives by a reference that writes it, or the
    // object that the argument is, as *box, and the parameter that takes it, or null
    // (the moves).
    tree target_name_ = NULL_TREE;
    tree target_door_ = NULL_TREE;
    Taking target_;
    // The whole objects of the caller that the body stores, and the stores of
    // whole objects at each exit (the moves).
    std::set<int> built_wholes_;
    // The objects behind a member of an object of a parameter that the body stores
    // (the members).
    std::set<int> built_pointees_;
    std::vector<std::set<int>> exit_builts_;
    std::unordered_map<int, int> parameters_;
    // The places of the parameters whose borrows a local holds, by the DECL_UID of
    // the local: a copy of a parameter, of its address, or a borrow derived from it
    // (the ends beside a borrow).
    std::unordered_map<unsigned, std::vector<int>> parameter_copies_;
    // The same map for the reading of a store, where a value given to a pack names
    // no parameter (the stores of a borrow).
    std::unordered_map<unsigned, std::vector<int>> store_copies_;
    // The steps of the calls that can store a borrow of a parameter in a local, by
    // the DECL_UID of the local (the stores of a borrow).
    std::unordered_map<unsigned, std::set<StoreStep>> store_steps_;
    // The steps that add_parameters_of collects while it reads the value of a store,
    // or null for each other reading.
    std::set<StoreStep>* read_steps_ = nullptr;
    Places places_;
    std::vector<Loan> loans_;
    std::map<decltype(std::declval<Loan>().key(UNKNOWN_LOCATION)), int> loan_index_;
    std::size_t chained_loans_ = 0;  // the loans that have a later call of a chain (the bound)
    std::vector<End> ends_;
    // The indices of the ends of each event in ends_, by the kind, the location and the place (add_end).
    std::map<std::tuple<EndKind, location_t, int>, std::vector<int>> ends_of_event_;
    FlowState state_;
    std::vector<JumpTarget> jumps_;
    std::vector<tree> scopes_;
    std::set<std::string> recorded_;
    // The locals with a second name in the body, by their DECL_UID, and the addresses that a call only reads
    // (the loans of a member).
    std::unordered_set<unsigned> second_names_;
    std::unordered_set<tree> read_addresses_;
    // The locals with a second name that no door of a list gets, and the addresses that only such a door gets
    // (the counted lists).
    std::unordered_set<unsigned> uncounted_;
    std::unordered_set<tree> counting_addresses_;
    bool knows_names_ = false;
    Reading reading_;
};

// ── The bodies ──────────────────────────────────────────────────────────

// True when an object of TYPE is or holds by value, at some depth, a container of the
// base with a door that displaces its elements (the displaced elements).  Complexity:
// linear in the members of the classes, one time for each class.
bool holds_displaceable_elements(tree type, int depth) {
    static std::unordered_map<unsigned, bool> known;
    tree const object = element_class(type);
    if (object == NULL_TREE || !CLASS_TYPE_P(object) || !COMPLETE_TYPE_P(object) || depth >= kTypeDepth) {
        return false;
    }
    unsigned const id = TYPE_UID(TYPE_MAIN_VARIANT(object));
    auto const [found, is_new] = known.emplace(id, false);
    if (!is_new) {
        return found->second;
    }
    bool is_found = false;
    for (tree member = TYPE_FIELDS(object); member != NULL_TREE && !is_found; member = DECL_CHAIN(member)) {
        tree const declared = STRIP_TEMPLATE(member);
        is_found = TREE_CODE(member) == FIELD_DECL
                     ? holds_displaceable_elements(TREE_TYPE(member), depth + 1)
                     : TREE_CODE(declared) == FUNCTION_DECL && is_displacing_door(declared);
    }
    known[id] = is_found;
    return is_found;
}

// True when the body of FUNCTION can end an owner of its caller, or can displace the
// elements of a container of its caller.
bool has_effect(tree function) {
    for (tree parameter = DECL_ARGUMENTS(function); parameter != NULL_TREE; parameter = DECL_CHAIN(parameter)) {
        tree type = TREE_TYPE(parameter);
        bool const is_const = is_indirect_type(type) && is_const_target(type);
        tree held = element_class(is_indirect_type(type) ? TREE_TYPE(type) : type);
        if (held == NULL_TREE || !RECORD_OR_UNION_TYPE_P(held)) {
            continue;
        }
        if (is_closure_type(held) || !COMPLETE_TYPE_P(held) || holds_borrow(held) || !closures_in(held).empty()
            || (!owner_classes(held).empty() && (!is_const || can_change_behind_const(held)))
            || (!is_const && is_indirect_type(type) && (has_complex_move(type) || holds_displaceable_elements(held)))) {
            return true;
        }
    }
    return false;
}

// A call that can leave an object moved from: a move constructor, a move
// assignment, a call that takes an object of a class whose move is not trivial
// by a reference that writes it, or a closure (the moves).
tree find_move(tree* node, int* walk_subtrees, void*) {
    if (TYPE_P(*node)) {
        *walk_subtrees = 0;
        return NULL_TREE;
    }
    if (TREE_CODE(*node) == LAMBDA_EXPR) {
        return *node;
    }
    if (TREE_CODE(*node) != CALL_EXPR && TREE_CODE(*node) != AGGR_INIT_EXPR) {
        return NULL_TREE;
    }
    tree const callee = cp_get_callee_fndecl_nofold(*node);
    if (callee == NULL_TREE || TREE_CODE(callee) != FUNCTION_DECL) {
        return NULL_TREE;
    }
    if (move_fn_p(callee)) {
        return *node;
    }
    for (tree parameter = TYPE_ARG_TYPES(TREE_TYPE(callee)); parameter != NULL_TREE;
         parameter = TREE_CHAIN(parameter)) {
        tree const type = TREE_VALUE(parameter);
        if (is_indirect_type(type) && !is_const_target(type) && has_complex_move(type)) {
            return *node;
        }
    }
    return NULL_TREE;
}

// True when a body can leave an object moved from (the moves).  Complexity: linear
// in the nodes of the body.
bool has_move(tree function) { return visit_body(DECL_SAVED_TREE(function), find_move, nullptr) != NULL_TREE; }

// Adds to ROOTS each local or parameter that the argument NODE names, through its
// addresses, members, elements, casts, std::move, the move into a parameter by
// value and the doors of a part.  A different call can give a loan of each of its
// arguments, so its arguments give their roots too.  The front end gives a value
// of an empty class as the source and then an empty value, in a COMPOUND_EXPR.
// Complexity: linear in the nodes of NODE.
void add_roots_of_argument(tree node, std::vector<tree>& roots) {
    for (int depth = 0; node != NULL_TREE && depth < kTypeDepth; ++depth) {
        node = strip_value(node);
        if (node == NULL_TREE) {
            return;
        }
        switch (TREE_CODE(node)) {
            case COMPONENT_REF:
            case ARRAY_REF:
            case INDIRECT_REF:
            case ADDR_EXPR:
            case COMPOUND_EXPR:
                node = TREE_OPERAND(node, 0);
                continue;
            case TARGET_EXPR:
                node = TARGET_EXPR_INITIAL(node);
                continue;
            case CALL_EXPR:
            case AGGR_INIT_EXPR: {
                tree const constructor = cp_get_callee_fndecl_nofold(node);
                if (identity_call(node) != NULL_TREE) {
                    node = identity_argument(node);
                    continue;
                }
                if (constructor != NULL_TREE && DECL_CONSTRUCTOR_P(constructor) && argument_count(node) == 2) {
                    node = argument_at(node, 1);
                    continue;
                }
                // A door of a part gives a part of its first argument (the parts).
                if (TREE_CODE(node) == CALL_EXPR && call_expr_nargs(node) >= 1 && part_index_of(constructor) >= 0) {
                    node = CALL_EXPR_ARG(node, 0);
                    continue;
                }
                for (int index = 0; index < argument_count(node); ++index) {
                    add_roots_of_argument(argument_at(node, index), roots);
                }
                return;
            }
            case VAR_DECL:
            case PARM_DECL:
                if (std::find(roots.begin(), roots.end(), node) == roots.end()) {
                    roots.push_back(node);
                }
                return;
            default:
                return;
        }
    }
}

// True for a call whose two arguments can name one object: one local names both,
// or a reference local names one of them (the two names).  An argument names the
// object of a loan that a call in it gives, so the filter reads the arguments of
// that call too.  Complexity: the square of the roots of the arguments.
bool can_name_twice(tree call) {
    int const count = TREE_CODE(call) == AGGR_INIT_EXPR ? aggr_init_expr_nargs(call) : call_expr_nargs(call);
    if (count < 2) {
        return false;
    }
    std::vector<tree> seen;
    for (int index = 0; index < count; ++index) {
        std::vector<tree> roots;
        add_roots_of_argument(
            TREE_CODE(call) == AGGR_INIT_EXPR ? AGGR_INIT_EXPR_ARG(call, index) : CALL_EXPR_ARG(call, index), roots);
        for (tree root : roots) {
            bool const is_reference_local = VAR_P(root) && is_indirect_type(TREE_TYPE(root));
            if (is_reference_local || std::find(seen.begin(), seen.end(), root) != seen.end()) {
                return true;
            }
        }
        seen.insert(seen.end(), roots.begin(), roots.end());
    }
    return false;
}

tree find_borrow(tree* node, int* walk_subtrees, void*) {
    if (TYPE_P(*node)) {
        *walk_subtrees = 0;
        return NULL_TREE;
    }
    if ((TREE_CODE(*node) == CALL_EXPR || TREE_CODE(*node) == AGGR_INIT_EXPR) && can_name_twice(*node)) {
        return *node;
    }
    if (TREE_CODE(*node) == DECL_EXPR && VAR_P(DECL_EXPR_DECL(*node))
        && holds_borrow(TREE_TYPE(DECL_EXPR_DECL(*node)))) {
        return *node;
    }
    // A closure, and a temporary that holds a borrow, can give a borrow to a call
    // (the ends beside a borrow).
    if (TREE_CODE(*node) == LAMBDA_EXPR
        || (TREE_CODE(*node) == TARGET_EXPR && TREE_TYPE(*node) != NULL_TREE && holds_borrow(TREE_TYPE(*node)))) {
        return *node;
    }
    return NULL_TREE;
}

// True when a local, a parameter or a temporary of FUNCTION can hold a borrow.
bool has_borrow(tree function) {
    for (tree parameter = DECL_ARGUMENTS(function); parameter != NULL_TREE; parameter = DECL_CHAIN(parameter)) {
        if (!is_indirect_type(TREE_TYPE(parameter)) && holds_borrow(TREE_TYPE(parameter))) {
            return true;
        }
    }
    return visit_body(DECL_SAVED_TREE(function), find_borrow, nullptr) != NULL_TREE;
}

// The callback of visit_body that notes each function that a body takes as a value, by its
// address or as a pointer to a member function (the hidden moves).  DATA holds the callee of
// the newest call.  The visit gives a call, then its callee and then its arguments, so an
// address that is no such callee is a value.
tree note_value_of_body(tree* node, int*, void* data) {
    tree& callee = *static_cast<tree*>(data);
    if (TREE_CODE(*node) == CALL_EXPR || TREE_CODE(*node) == AGGR_INIT_EXPR) {
        callee = callee_of(*node);
    } else if (*node != callee && TREE_CODE(*node) != FUNCTION_DECL) {
        if (tree const function = function_value(*node)) {
            note_function_value(function);
        }
    }
    return NULL_TREE;
}

// The last reading that an open question left open.
Reading open_reading;

Reading read_live(tree function) {
    bool const reads_uses = is_body_read_here(function, UNKNOWN_LOCATION);
    if (!has_effect(function) && !(reads_uses && (has_borrow(function) || has_move(function)))) {
        // The walk does not read this body, and the body can still take a function as a value.
        if (reads_uses) {
            tree callee = NULL_TREE;
            visit_body(DECL_SAVED_TREE(function), note_value_of_body, &callee);
        }
        return Reading{};
    }
    return LiveWalk(function, reads_uses).run();
}

// True when a caller can lack the body of FUNCTION, so the mark of its parameters
// is the one fact of its stores that such a caller reads (the verified mark): a
// function of external linkage with no inline body and no instance of a template.
// A constructor, a destructor, an assignment that copies or moves its class and a
// closure have no such caller.  A call of a constructor gives the built object each
// loan of its arguments, and a copy gives the object each loan of its source.
bool can_lack_body(tree function) {
    bool const is_instance = DECL_LANG_SPECIFIC(function) != nullptr && DECL_TEMPLATE_INFO(function) != NULL_TREE
                          && DECL_TEMPLATE_INSTANTIATION(function);
    return decl_linkage(function) == lk_external && !DECL_DECLARED_INLINE_P(function) && !is_instance
        && !DECL_CONSTRUCTOR_P(function) && !DECL_DESTRUCTOR_P(function) && !is_copy_of_class(function)
        && !LAMBDA_FUNCTION_P(function) && !DECL_ARTIFICIAL(function);
}

// True when a caller in a different unit can lack the body of FUNCTION, so that
// caller reads a call of it as no move (the hidden moves): a function of external
// linkage with no inline body, no instance of a template, no destructor and no
// closure.  A constructor and an assignment operator count too, because such a
// caller cannot see a move from an argument either.
bool can_hide_move(tree function) {
    bool const is_instance = DECL_LANG_SPECIFIC(function) != nullptr && DECL_TEMPLATE_INFO(function) != NULL_TREE
                          && DECL_TEMPLATE_INSTANTIATION(function);
    return decl_linkage(function) == lk_external && !DECL_DECLARED_INLINE_P(function) && !is_instance
        && !DECL_DESTRUCTOR_P(function) && !LAMBDA_FUNCTION_P(function) && !DECL_ARTIFICIAL(function);
}

// The functions of the unit that store a borrow of a parameter and that a caller
// can lack, in the order of their bodies (the verified mark).
std::vector<tree> store_definitions;
std::unordered_set<unsigned> store_definition_ids;

// A parameter whose mark does not state a store into static storage, of a function with a body in the unit that a
// caller can lack (the static stores).  The end of the unit judges it.
struct UnmarkedParameter {
    unsigned function = 0;  // the DECL_UID of the function
    int index = 0;
    Place place;
    std::string text;
};
std::vector<UnmarkedParameter> unmarked_parameters;

// A parameter through which a caller gives an object to a body that can leave an object
// moved from or unbound (the hidden moves).  The end of the unit judges it.  A collection
// can free the type of a closure before, so the record holds no tree.
struct MovingParameter {
    unsigned function = 0;  // the DECL_UID of the function
    unsigned pattern = 0;  // the DECL_UID of its pattern, or of the function itself
    std::uint64_t key = 0;  // the key of the effect on the parameter
    Place place;
    std::string function_name;
    std::string text;
    bool gives_object = false;  // the signature shows no move of the object of the parameter
    bool gives_pointee = false;  // the parameter can give an object behind a member
    bool is_hidden = false;  // a caller in a different unit can lack the body
};

// The parameters of the functions of the unit whose body moves or unbinds an object of
// its caller, in the order of the bodies, and the functions that the code takes as a
// value, by their DECL_UID (the hidden moves).
std::vector<MovingParameter> moving_parameters;
std::unordered_set<unsigned> moving_function_ids;
std::unordered_set<unsigned> function_values;

// The findings of a body whose move only a caller through a function pointer cannot see.
std::unordered_set<location_t> moves_behind_pointers;

// True when ENDS keeps a history of an object behind a member of the object of
// the parameter (the members).
bool has_pointee_part(const Ends& ends) {
    return std::any_of(ends.moving_parts.begin(), ends.moving_parts.end(), [](const auto& part) {
        return std::any_of(part.first.begin(), part.first.end(), is_step_behind);
    });
}

// The name of FUNCTION as the code spells it: a constructor by the name of its
// class.
std::string spelled_function_name(tree function) {
    tree const owner = DECL_CONTEXT(function);
    if (!DECL_CONSTRUCTOR_P(function) || owner == NULL_TREE || !TYPE_P(owner) || TYPE_NAME(owner) == NULL_TREE) {
        return qualified_name(function);
    }
    return qualified_name(owner) + "::" + simple_name(TYPE_NAME(owner));
}

// The text of the parameter at INDEX of FUNCTION: "this", or "parameter N" with
// the place N of the parameter that the code spells.
std::string parameter_text(tree function, int index) {
    bool const has_object = DECL_IOBJ_MEMBER_FUNCTION_P(function);
    return has_object && index == 0 ? std::string("this") : "parameter " + std::to_string(index + (has_object ? 0 : 1));
}

// Adds each parameter through which the body of FUNCTION can take an object of its
// caller, and whose signature states no move (the hidden moves).  The object of a
// constructor and of an assignment operator is no parameter here, and the finding of this
// has the place of the function.  Complexity: linear in the parameters.
void add_moving_parameters(tree function) {
    bool const has_object = DECL_IOBJ_MEMBER_FUNCTION_P(function);
    bool const is_special = DECL_CONSTRUCTOR_P(function) || DECL_ASSIGNMENT_OPERATOR_P(function);
    int index = 0;
    for (tree parameter = DECL_ARGUMENTS(function); parameter != NULL_TREE;
         parameter = DECL_CHAIN(parameter), ++index) {
        tree const type = TREE_TYPE(parameter);
        bool const is_object = has_object && index == 0;
        bool const is_lvalue_reference =
            ((TREE_CODE(type) == REFERENCE_TYPE && !TYPE_REF_IS_RVALUE(type)) || TREE_CODE(type) == POINTER_TYPE)
            && !is_const_target(type);
        bool const is_moving_object =
            is_object && !is_special && !FUNCTION_RVALUE_QUALIFIED(TREE_TYPE(function)) && !is_const_target(type);
        MovingParameter moving;
        moving.place =
            place_of(is_object ? DECL_SOURCE_LOCATION(function) : DECL_SOURCE_LOCATION(parameter), Scope::quarantine);
        moving.gives_object = is_object ? is_moving_object : is_lvalue_reference;
        moving.gives_pointee = !is_object || !is_special;
        if (moving.place.file == nullptr || !(moving.gives_object || moving.gives_pointee)) {
            continue;
        }
        moving.function = DECL_UID(function);
        moving.pattern = moving.function;
        if (LAMBDA_FUNCTION_P(function) && DECL_TEMPLATE_INFO(function) != NULL_TREE
            && TREE_CODE(DECL_TI_TEMPLATE(function)) == TEMPLATE_DECL) {
            moving.pattern = DECL_UID(DECL_TEMPLATE_RESULT(most_general_template(DECL_TI_TEMPLATE(function))));
        }
        moving.key = parameter_key(function, index);
        moving.function_name = spelled_function_name(function);
        moving.text = parameter_text(function, index);
        moving.is_hidden = can_hide_move(function);
        moving_parameters.push_back(std::move(moving));
    }
}

// Notes each parameter of FUNCTION that can lend an object and whose mark does not state a store into static storage
// (the static stores).  A caller in a different unit can lack the body of a function of external linkage that is not
// inline, also of a constructor and of an explicit instance of a template.  A caller through a pointer reads no mark,
// so the rule asks no function of internal linkage and no closure.  Complexity: linear in the parameters.
void note_unmarked_parameters(tree function) {
    bool const is_instance = DECL_LANG_SPECIFIC(function) != nullptr && DECL_TEMPLATE_INFO(function) != NULL_TREE
                          && DECL_TEMPLATE_INSTANTIATION(function);
    bool const is_hidden = decl_linkage(function) == lk_external && !DECL_DECLARED_INLINE_P(function)
                        && !LAMBDA_FUNCTION_P(function) && (!is_instance || DECL_EXPLICIT_INSTANTIATION(function));
    if (!is_hidden) {
        return;
    }
    int index = 0;
    for (tree parameter = DECL_ARGUMENTS(function); parameter != NULL_TREE;
         parameter = DECL_CHAIN(parameter), ++index) {
        bool const is_markable = is_indirect_type(TREE_TYPE(parameter)) || holds_borrow(TREE_TYPE(parameter));
        // The implicit object parameter has the place of the function.
        bool const is_object = index == 0 && DECL_IOBJ_MEMBER_FUNCTION_P(function);
        Place const place = is_markable
                              ? place_of(is_object ? DECL_SOURCE_LOCATION(function) : DECL_SOURCE_LOCATION(parameter),
                                         Scope::quarantine)
                              : Place{};
        if (place.file == nullptr || mark_states_static_store(function, index)) {
            continue;
        }
        unmarked_parameters.push_back(UnmarkedParameter{
            DECL_UID(function), index, place, qualified_name(function) + "() " + parameter_text(function, index)});
    }
}

// Notes that the code takes FUNCTION as a value.  A pointer to a closure names a function
// of the front end, and that function calls the operator of the closure.
void note_function_value(tree function) {
    tree const owner = DECL_CONTEXT(function);
    if (owner != NULL_TREE && TYPE_P(owner) && is_closure_type(owner)) {
        function = lambda_function(owner);
    }
    if (function != NULL_TREE && TREE_CODE(function) == FUNCTION_DECL) {
        function_values.insert(DECL_UID(function));
    }
}

// The function that NODE takes as a value: its address, a pointer to a member function or
// its name.  Null for a different node.
tree function_value(tree node) {
    switch (TREE_CODE(node)) {
        case ADDR_EXPR:
            node = TREE_OPERAND(node, 0);
            break;
        case PTRMEM_CST:
            node = PTRMEM_CST_MEMBER(node);
            break;
        default:
            break;
    }
    return node != NULL_TREE && TREE_CODE(node) == FUNCTION_DECL ? node : NULL_TREE;
}

// The callback of cp_walk_tree that notes each function that an initializer takes as a
// value.
tree note_value_of_initializer(tree* node, int*, void*) {
    if (tree const function = function_value(*node)) {
        note_function_value(function);
    }
    return NULL_TREE;
}

// What the destructor of the class OWNER reads, while a walk finds it.
struct DestructorReads {
    tree owner = NULL_TREE;
    // The parameter this of the body, or null with no body.
    tree object = NULL_TREE;
    // The type arguments of OWNER, by their TYPE_UID (add_arguments).
    std::unordered_set<unsigned> arguments;
    // True when OWNER keeps the object behind each of its pointers alive (copies_as_owner).
    bool is_counted = false;
    EndReads reads;
};

// Adds each type argument of the class TYPE and of the classes around it, also each one inside of an argument, as
// the element in the state of an owner.  Complexity: linear in the classes that it reaches.
void add_arguments(std::unordered_set<unsigned>& found, tree type) {
    for (tree around = type; around != NULL_TREE && CLASS_TYPE_P(around); around = TYPE_CONTEXT(around)) {
        visit_type_arguments(around, [&](tree argument) {
            if (found.insert(TYPE_UID(TYPE_MAIN_VARIANT(argument))).second) {
                add_arguments(found, argument);
            }
        });
    }
}

// True when NODE names a member of *OBJECT, through fields only.
bool is_member_of_object(tree node, tree object) {
    bool has_field = false;
    for (int depth = 0; node != NULL_TREE && TREE_CODE(node) == COMPONENT_REF && depth < kTypeDepth; ++depth) {
        has_field = true;
        node = strip_value(TREE_OPERAND(node, 0));
    }
    return has_field && node != NULL_TREE && TREE_CODE(node) == INDIRECT_REF
        && strip_value(TREE_OPERAND(node, 0)) == object;
}

// True when a member of the type READ is an element for the destructor of WALK, a class of the base: a type argument
// of the class.  A class outside the base is one too, because the base names no such class itself.  The state of an
// owner is no element, because it holds the fields of the owner, and a closure is none, because the base can run it.
bool is_element_of(tree read, const DestructorReads& walk) {
    if (!is_of_base_namespace(walk.owner) || !CLASS_TYPE_P(read) || read == walk.owner || is_closure_type(read)) {
        return false;
    }
    bool const is_state = states_its_storage(read) && !is_storage_owner(read);
    return !is_state && (!is_of_base_namespace(read) || walk.arguments.count(TYPE_UID(read)) != 0);
}

// Adds the destructors that run at the end of an element of the type ELEMENT: its own one, or the ones of its members
// when the compiler writes its own one.  Complexity: linear in the members to the depth kTypeDepth.
void add_element_ends(EndReads& reads, tree element, int depth) {
    element = TYPE_MAIN_VARIANT(strip_array_types(element));
    if (!CLASS_TYPE_P(element) || !COMPLETE_TYPE_P(element) || depth >= kTypeDepth) {
        return;
    }
    tree const destructor = reading_destructor(element);
    if (destructor != NULL_TREE) {
        reads.elements.insert(DECL_UID(destructor));
        note_declared_reads(destructor);
    }
    for (tree field = TYPE_FIELDS(element); field != NULL_TREE && !ends_only_elements(element);
         field = DECL_CHAIN(field)) {
        if (TREE_CODE(field) == FIELD_DECL) {
            add_element_ends(reads, TREE_TYPE(field), depth + 1);
        }
    }
}

// Adds the types of the borrows that the destructor of WALK reads out of a member of the type READ.  A destructor of
// the base is generic code: it ends an element and reads no borrow out of it.  A pointer in the state of an owner
// names the storage of the owner, also in a class inside of the state (IS_OWN).  So a destructor of the base reads
// only a borrow that the base names itself, such as a Ref of the pool that gets a share back, and a closure, which it
// can run.  The destructor of each element runs too.  A different destructor reads each borrow of the member, apart
// from a pointer of a class that counts its owners.  Complexity: linear in the members to the depth kTypeDepth.
void add_read_types(DestructorReads& walk, tree read, bool is_own, int depth) {
    read = TYPE_MAIN_VARIANT(strip_array_types(read));
    if (walk.is_counted && TREE_CODE(read) == POINTER_TYPE) {
        return;
    }
    bool const is_own_storage = is_own && is_indirect_type(read);
    if (is_own_storage || is_element_of(read, walk)) {
        add_element_ends(walk.reads, is_own_storage ? TREE_TYPE(read) : read, depth);
        return;
    }
    bool const is_whole = read == walk.owner || walk.is_counted || is_of_base_namespace(walk.owner);
    bool const has_parts = is_whole && CLASS_TYPE_P(read) && COMPLETE_TYPE_P(read) && depth < kTypeDepth
                        && !is_borrow_class(read) && !is_closure_type(read);
    if (!has_parts) {
        if (holds_borrow(read)) {
            walk.reads.borrows.insert(types_named_by(read));
        }
        return;
    }
    is_own = is_own || states_its_storage(read);
    for (tree field = TYPE_FIELDS(read); field != NULL_TREE; field = DECL_CHAIN(field)) {
        if (TREE_CODE(field) == FIELD_DECL) {
            add_read_types(walk, TREE_TYPE(field), is_own, depth + 1);
        }
    }
}

// Adds what the destructor of WALK reads when it can read each member.
void add_whole_reads(DestructorReads& walk) {
    if (ends_only_elements(walk.owner)) {
        visit_type_arguments(walk.owner, [&](tree argument) { add_element_ends(walk.reads, argument, 0); });
        return;
    }
    add_read_types(walk, walk.owner, false, 0);
}

// True when NODE asks only the own state of a member of *OBJECT: a state test of the base, such as is_bound() of a
// ChannelBinding, or a compare of a pointer with null.  It reads no object behind the member.  A state test of an
// object behind a pointer, a reference or a Ref reads that object, so it is none.
bool tests_own_state(tree node, tree object) {
    if (TREE_CODE(node) == CALL_EXPR) {
        tree const asked = call_expr_nargs(node) != 0 ? strip_value(CALL_EXPR_ARG(node, 0)) : NULL_TREE;
        return is_state_test(cp_get_callee_fndecl_nofold(node)) && asked != NULL_TREE && TREE_CODE(asked) == ADDR_EXPR
            && is_member_of_object(strip_value(TREE_OPERAND(asked, 0)), object);
    }
    if (TREE_CODE(node) != EQ_EXPR && TREE_CODE(node) != NE_EXPR) {
        return false;
    }
    tree const left = strip_value(TREE_OPERAND(node, 0));
    tree const right = strip_value(TREE_OPERAND(node, 1));
    return (integer_zerop(right) && is_member_of_object(left, object))
        || (integer_zerop(left) && is_member_of_object(right, object));
}

// The callback of cp_walk_tree that adds the borrows which the body of a destructor reads.  A member counts with
// its own type, and a use of the whole object counts with each member of the class.  A store of a member reads no
// borrow, a test of its own state reads none, and the end of a part is a call of its own destructor.
tree note_destructor_read(tree* slot, int* walk_subtrees, void* data) {
    DestructorReads& walk = *static_cast<DestructorReads*>(data);
    tree const object = walk.object;
    tree const node = *slot;
    if (TYPE_P(node) || tests_own_state(node, object)) {
        *walk_subtrees = 0;
    } else if (TREE_CODE(node) == MODIFY_EXPR || TREE_CODE(node) == INIT_EXPR) {
        tree const target = strip_value(TREE_OPERAND(node, 0));
        bool const is_clobber = TREE_OPERAND(node, 1) != NULL_TREE && TREE_CLOBBER_P(TREE_OPERAND(node, 1));
        if (is_clobber || is_member_of_object(target, object)) {
            *walk_subtrees = 0;
            cp_walk_tree(&TREE_OPERAND(node, 1), note_destructor_read, data, NULL);
        }
    } else if (TREE_CODE(node) == CALL_EXPR && cp_get_callee_fndecl_nofold(node) != NULL_TREE
               && DECL_DESTRUCTOR_P(cp_get_callee_fndecl_nofold(node))) {
        *walk_subtrees = 0;
    } else if (TREE_CODE(node) == COMPONENT_REF && is_member_of_object(node, object)) {
        *walk_subtrees = 0;
        bool is_own = false;
        for (tree step = node; TREE_CODE(step) == COMPONENT_REF; step = strip_value(TREE_OPERAND(step, 0))) {
            is_own = is_own || states_its_storage(TYPE_MAIN_VARIANT(TREE_TYPE(TREE_OPERAND(step, 0))));
        }
        add_read_types(walk, TREE_TYPE(node), is_own, 0);
    } else if (node == object) {
        add_whole_reads(walk);
    }
    return NULL_TREE;
}

// The walk for the destructor FUNCTION.
DestructorReads walk_of(tree function) {
    DestructorReads walk;
    walk.owner = TYPE_MAIN_VARIANT(DECL_CONTEXT(function));
    add_arguments(walk.arguments, walk.owner);
    walk.is_counted = copies_as_owner(walk.owner);
    return walk;
}

// Keeps the borrows that the body of the destructor FUNCTION reads.  The body of a class that ends only its elements
// tells nothing more than the type (add_whole_reads).  Complexity: linear in the nodes of the body.
void note_destructor_reads(tree function) {
    if (!DECL_DESTRUCTOR_P(function) || ends_only_elements(DECL_CONTEXT(function))
        || !holds_borrow(DECL_CONTEXT(function))) {
        return;
    }
    DestructorReads walk = walk_of(function);
    walk.object = DECL_ARGUMENTS(function);
    cp_walk_tree(&DECL_SAVED_TREE(function), note_destructor_read, &walk, NULL);
    destructor_reads[DECL_UID(function)] = std::move(walk.reads);
}

// Keeps each borrow of the class of DESTRUCTOR, whose body the unit can lack (fail closed).
void note_declared_reads(tree destructor) {
    auto const [found, is_new] = declared_reads.try_emplace(DECL_UID(destructor));
    if (is_new) {
        // The elements can add rows to the table, and a row keeps its address then.
        EndReads& reads = found->second;
        DestructorReads walk = walk_of(destructor);
        add_whole_reads(walk);
        reads = std::move(walk.reads);
    }
}

// The types of each borrow that the run of DESTRUCTOR reads, also in the destructors of its elements.  Complexity:
// linear in the destructors that it reaches.
std::set<TypeSet> borrows_at_the_end(unsigned destructor) {
    std::set<TypeSet> borrows;
    std::set<unsigned> reached{destructor};
    std::vector<unsigned> open{destructor};
    while (!open.empty()) {
        unsigned const next = open.back();
        open.pop_back();
        auto found = destructor_reads.find(next);
        if (found == destructor_reads.end()) {
            found = declared_reads.find(next);
        }
        borrows.insert(found->second.borrows.begin(), found->second.borrows.end());
        for (unsigned const element : found->second.elements) {
            if (reached.insert(element).second) {
                open.push_back(element);
            }
        }
    }
    return borrows;
}

// Keeps the ends of USE, the run of a destructor, that a borrow which the destructor reads can meet.  A borrow that
// names an object which lives after the end reads the object as it is then, also after a move out of it or a new
// value in it.  Complexity: the ends of the use, times the borrows that the destructor reads.
void keep_read_ends(StaleUse& use) {
    std::set<TypeSet> const borrows = borrows_at_the_end(use.destructor);
    auto const keep_of = [&](std::vector<JudgedEnd>& ends) {
        auto const is_unread = [&](const JudgedEnd& end) {
            return std::none_of(borrows.begin(), borrows.end(), [&](const TypeSet& borrow) {
                bool const can_meet = use.read_types.empty() || can_name_one_object(use.read_types, borrow);
                return can_meet && !have_common_type(borrow, end.living);
            });
        };
        ends.erase(std::remove_if(ends.begin(), ends.end(), is_unread), ends.end());
    };
    keep_of(use.ends);
    for (HomeOfLoan& home : use.homes) {
        keep_of(home.ends);
    }
}

// Adds the records of the body of FUNCTION to the records of the unit.
void commit(tree function, Reading&& reading) {
    read_functions.insert(DECL_UID(function));
    note_destructor_reads(function);
    for (std::size_t index = 0; index < reading.turn.size(); ++index) {
        turned_homes[parameter_key(function, static_cast<int>(index))] = reading.turn[index];
    }
    bool has_store = false;
    bool has_move = false;
    if (!reading.runs.nodes.empty()) {
        ClosureRuns& known = unit_runs[DECL_UID(function)];
        int const offset = static_cast<int>(known.nodes.size());
        for (RunNode& node : reading.runs.nodes) {
            node.before += node.before >= 0 ? offset : 0;
            node.other += node.other >= 0 ? offset : 0;
            known.nodes.push_back(std::move(node));
        }
        add_types(known.unordered, reading.runs.unordered);
    }
    for (auto& [key, effect] : reading.effects) {
        Effect& known = unit_effects[key];
        known.all.add(effect.all);
        known.inner.add(effect.inner);
        known.stores.add(effect.stores);
        known.reads.insert(effect.reads.begin(), effect.reads.end());
        known.homes.add(effect.homes);
        has_store = has_store || !effect.stores.sources.empty() || !effect.stores.steps.empty();
        has_move =
            has_move || !effect.all.moving.empty() || !effect.all.open_parts.empty() || has_pointee_part(effect.all);
    }
    if (has_store && can_lack_body(function) && store_definition_ids.insert(DECL_UID(function)).second) {
        store_definitions.push_back(function);
    }
    if (has_move && !DECL_DESTRUCTOR_P(function) && moving_function_ids.insert(DECL_UID(function)).second) {
        add_moving_parameters(function);
    }
    if (reading.is_unjudged) {
        Place const place = place_of(DECL_SOURCE_LOCATION(function), Scope::quarantine);
        if (place.file != nullptr) {
            unjudged_functions.insert(place.spelling);
            add_finding(Kind::stale_borrow, nullptr, place, "no use in " + qualified_name(function));
        }
    }
    for (StaleUse& use : reading.uses) {
        stale_uses.push_back(std::move(use));
    }
    for (SiblingBorrow& store : reading.sibling_borrows) {
        sibling_borrows.push_back(std::move(store));
    }
    for (FrameStore& store : reading.frame_stores) {
        frame_stores.push_back(std::move(store));
    }
    for (AliasCall& call : reading.alias_calls) {
        alias_calls.push_back(std::move(call));
    }
    for (MovedUse& use : reading.moved_uses) {
        moved_uses.push_back(std::move(use));
    }
    for (const TwoNames& names : reading.two_names) {
        Place place = place_of(names.location, Scope::quarantine);
        if (place.file != nullptr) {
            add_finding(Kind::two_names, nullptr, place, names.entity);
        }
    }
}

// A reading that takes an incomplete class as one that can name, hold and own each
// object.  WIDTH is wide or guessing.
Reading read_live_wide(tree function, RouteReading width) {
    begin_route_reading(width);
    set_wide_borrows(true);
    Reading reading = read_live(function);
    set_wide_borrows(false);
    begin_route_reading(RouteReading::narrow);
    return reading;
}

// The reading (BodyReader of plugin.h).  A class that the unit never completes gets
// the wide reading at the end.
void read_body(tree function) {
    unsigned const unread = unread_parts;
    begin_route_reading(RouteReading::narrow);
    Reading reading = read_live(function);
    if (is_run_again()) {
        open_reading = std::move(reading);
        return;
    }
    commit(function, unread_parts == unread ? std::move(reading) : read_live_wide(function, RouteReading::wide));
}

// The wide reading (BodyReader of plugin.h).  A body whose wide reading gives no
// use and the same effects needs no second reading.
bool read_body_wide(tree function) {
    Reading const reading = read_live_wide(function, RouteReading::guessing);
    if (reading.is_unjudged || !reading.uses.empty() || !reading.sibling_borrows.empty() || !reading.moved_uses.empty()
        || !reading.frame_stores.empty() || !(reading.effects == open_reading.effects)) {
        return true;
    }
    commit(function, std::move(open_reading));
    return false;
}

void on_pre_genericize(void* gcc_data, void*) {
    tree function = static_cast<tree>(gcc_data);
    // A clone of a constructor or a destructor gets a second event on a copy of a
    // body that cp_genericize lowered.
    if (function == NULL_TREE || TREE_CODE(function) != FUNCTION_DECL || DECL_SAVED_TREE(function) == NULL_TREE
        || DECL_CLONED_FUNCTION_P(function) || seen_error()) {
        return;
    }
    if (DECL_ARTIFICIAL(function) && !LAMBDA_FUNCTION_P(function)) {
        return;
    }
    // The constant evaluator refuses a read of an ended object in a consteval
    // function itself.
    if (DECL_IMMEDIATE_FUNCTION_P(function)) {
        read_functions.insert(DECL_UID(function));
        return;
    }
    note_body(function);
    note_unmarked_parameters(function);
    read_or_keep_body(function, BodyReader{&read_body, &read_body_wide, nullptr});
}

// PLUGIN_FINISH_TYPE: each class that the source defines and that states a borrow
// mark gets the answer of its targets, so the check of the kind number-borrow
// reads it also when no call names the class (the numbers).  A pattern of a
// template has no answer, and an instance of it gets no such event.
void on_finish_type(void* gcc_data, void*) {
    tree type = static_cast<tree>(gcc_data);
    if (type == NULL_TREE || type == error_mark_node || !TYPE_P(type) || !CLASS_TYPE_P(type) || !COMPLETE_TYPE_P(type)
        || seen_error() || !is_borrow_class(type) || uses_template_parms(type)) {
        return;
    }
    static_cast<void>(types_named_by(type));
}

// ── The judgment ────────────────────────────────────────────────────────

// What the calls of a taking can end: the classes that a body ends, the classes
// that a body moves out of the object, and the owners that a call with no body can
// end.
struct TakingEnds {
    TypeSet ended;
    TypeSet moved;
    TypeSet unseen;
    TypeSet lent;  // the types that a body lends to a closure
    TypeSet displaced;  // the element types of the containers whose elements a body ends or moves
    bool is_lent = false;
    bool is_captured = false;  // a closure of a body captures the parameter
    std::set<unsigned> unseen_callees;  // the functions with no body in the unit that a taking reaches
};

// The takings that collect_ends read: the key of the effect, is_inner, is_body_only and OWN.
using SeenTakings = std::set<std::tuple<std::uint64_t, bool, bool, TypeSet>>;

// Adds what the calls of TAKING can end to ENDS.  Behind a taking with is_body_only a
// function with no body in the unit ends nothing, at each depth.  Such a taking tells only
// what a body ends: a lend or a move inside of it counts at its own call.  OWN holds the
// owners that the arguments on the way to TAKING own themselves.  An end of such an owner
// is no end behind their borrow (Taking::owners).
void collect_ends(const Taking& taking, const TypeSet& own, TakingEnds& ends, SeenTakings& seen) {
    if (!taking.is_capture && read_functions.count(taking.callee) == 0) {
        if (taking.is_body_only) {
            return;
        }
        auto owners = taken_owners.find(taking.owners);
        if (owners != taken_owners.end()) {
            TypeSet unseen;
            const TypeSet& kept = taking.keeps_right ? right_owners : TypeSet{};
            std::set_difference(owners->second.begin(), owners->second.end(), kept.begin(), kept.end(),
                                std::back_inserter(unseen));
            add_types(ends.unseen, unseen);
        }
        if (deleted_functions.count(taking.callee) == 0 && releasing_functions.count(taking.callee) == 0) {
            ends.unseen_callees.insert(taking.callee);
        }
        return;
    }
    if (!seen.emplace(taking.key, taking.is_inner, taking.is_body_only, own).second) {
        return;
    }
    auto effect = unit_effects.find(taking.key);
    if (effect == unit_effects.end()) {
        return;
    }
    const Ends& of_call = taking.is_inner ? effect->second.inner : effect->second.all;
    TypeSet behind;
    std::set_difference(of_call.ended.begin(), of_call.ended.end(), own.begin(), own.end(), std::back_inserter(behind));
    add_types(ends.ended, behind);
    add_types(ends.displaced, of_call.displaced);
    if (!taking.is_body_only) {
        add_types(ends.moved, of_call.moved);
        add_types(ends.lent, of_call.lent);
        ends.is_lent = ends.is_lent || of_call.is_lent;
        ends.is_captured = ends.is_captured || of_call.is_captured;
    }
    for (Taking next : of_call.takings) {
        TypeSet next_own = own;
        auto const owners = next.is_body_only ? taken_owners.find(next.owners) : taken_owners.end();
        if (owners != taken_owners.end()) {
            add_types(next_own, owners->second);
        }
        next.is_body_only = next.is_body_only || taking.is_body_only;
        collect_ends(next, next_own, ends, seen);
    }
}

// The ends of each taking that a use asked about.
std::map<Taking, TakingEnds> taking_ends;

const TakingEnds& ends_of(const Taking& taking) {
    auto found = taking_ends.find(taking);
    if (found == taking_ends.end()) {
        TakingEnds ends;
        SeenTakings seen;
        collect_ends(taking, TypeSet{}, ends, seen);
        found = taking_ends.emplace(taking, std::move(ends)).first;
    }
    return found->second;
}

// True when END is a door of a container that displaces an element, or a call whose body
// reaches such a door for the elements of the borrow (the displaced elements).
bool is_displacement(const JudgedEnd& end) {
    return end.kind == EndKind::displace
        || (end.kind == EndKind::call && !end.elements.empty()
            && have_common_type(end.elements, ends_of(end.taking).displaced));
}

// True when END is a call whose result takes one owner out of the object, and the borrowed object is a part
// that stays there and ends with the parameter of the call (the left parts).
bool is_left_part(const JudgedEnd& end) {
    auto const effect =
        end.taking.is_inner && !end.part.empty() ? unit_effects.find(end.taking.key) : unit_effects.end();
    if (effect == unit_effects.end()) {
        return false;
    }
    const std::set<std::vector<unsigned>>& left = effect->second.inner.left_parts;
    return std::any_of(left.begin(), left.end(), [&](const std::vector<unsigned>& path) {
        return path.size() <= end.part.size() && std::equal(path.begin(), path.end(), end.part.begin());
    });
}

// The text of END when it ends the borrow, or an empty text.
std::string judged_text(const JudgedEnd& end) {
    if (end.kind != EndKind::call || is_displacement(end) || is_left_part(end)) {
        return end.text;
    }
    switch (call_end(end.taking, end.types)) {
        case CallEnd::body:
            return end.text;
        case CallEnd::unseen:
            if (end.is_body_only) {
                break;
            }
            return end.text + ", which reaches a function with no body in this unit";
        case CallEnd::none:
            break;
    }
    return std::string();
}

// The text of END when it changes the loan of USE, which a closure holds through a
// capture, or an empty text.  A move of an owner of the loan out of its object, a
// lend of the object to a closure, and a function with no body that gets the object
// and the closure change it too (the borrows through a capture).  A move or a lend
// changes a plain borrow beside the owner only when a closure of the callee captures
// the parameter of the borrow, because a move of an owner keeps its block, and the
// lend ends before the callee reads the borrow outside a closure.
std::string judged_through_text(const StaleUse& use, const JudgedEnd& end) {
    std::string const text = judged_text(end);
    // A callee that got the owner by a value can move it on, and only an end of it counts (the order in a
    // body).
    if (!text.empty() || end.kind != EndKind::call || use.needs_fact) {
        return text;
    }
    const TakingEnds& ends = ends_of(end.taking);
    bool const can_read_away = !use.is_plain || ends_of(use.borrow_taking).is_captured;
    if (can_read_away && have_common_type(end.types, ends.moved)) {
        return end.text + ", which moves an owner of the borrow";
    }
    // A loan of the whole object names each type that a lend can name.
    if (can_read_away && ends.is_lent && (use.named.empty() || can_name_one_object(use.named, ends.lent))) {
        return end.text + ", which lends the object to a closure under a unique borrow";
    }
    // A function with no body in the unit that gets the object and the closure can
    // lend one to the other.  A call through a pointer names no function, and after
    // an error of the unit a function with no record can have a body.
    if (seen_error() || end.is_body_only) {
        return std::string();
    }
    const std::set<unsigned>& closure_callees = ends_of(use.closure).unseen_callees;
    for (unsigned callee : ends.unseen_callees) {
        if (callee != 0 && closure_callees.count(callee) != 0) {
            return end.text + ", which reaches a function with no body in this unit with the closure";
        }
    }
    return std::string();
}

// ── The judgment of the homes of an owner ──

// The homes that the bodies of the unit give the owners of their parameters: the key of the
// parameter, and the home (close_homes).
std::set<std::pair<std::uint64_t, int>> given_homes;

// Fills given_homes with the least fixed point of the steps.  Complexity: the homes times the
// steps of the unit.
void close_homes() {
    given_homes.clear();
    std::vector<std::pair<std::uint64_t, const Homes*>> with_steps;
    for (const auto& [key, effect] : unit_effects) {
        for (int const home : effect.homes.direct) {
            given_homes.emplace(key, home);
        }
        if (!effect.homes.steps.empty()) {
            with_steps.emplace_back(key, &effect.homes);
        }
    }
    for (bool is_grown = true; is_grown;) {
        is_grown = false;
        for (const auto& [key, homes] : with_steps) {
            for (const auto& [home, call] : homes->steps) {
                bool const is_given = given_homes.count({call.key, call.home}) != 0;
                is_grown = (is_given && given_homes.emplace(key, home).second) || is_grown;
            }
        }
    }
}

// True when the object of the parameter KEY of CALLEE can stay there: no exit of the body tells
// that it left, or the body gives it to no result, so the object ended in its place.  ASKED has
// the parameters of the calls around this one, and a cycle answers yes.
bool stays_home(std::uint64_t key, std::set<std::uint64_t>& asked) {
    auto const effect = unit_effects.find(key);
    if (effect == unit_effects.end() || (!effect->second.homes.is_taken && effect->second.homes.stays.empty())
        || given_homes.count({key, kResultHome}) == 0 || !asked.insert(key).second) {
        return true;
    }
    const std::set<std::set<HomeCall>>& exits = effect->second.homes.stays;
    bool const stays = std::any_of(exits.begin(), exits.end(), [&](const std::set<HomeCall>& calls) {
        return std::all_of(calls.begin(), calls.end(),
                           [&](const HomeCall& call) { return stays_home(call.key, asked); });
    });
    asked.erase(key);
    return stays;
}

// The answer of the unit to the question CALL.  A function with no body in the unit gives no
// home, and the object of its caller can stay.
bool gives_home(const HomeCall& call) {
    if (call.is_turn) {
        auto const turned = turned_homes.find(call.key);
        return (turned != turned_homes.end() ? turned->second : kOwnHome) == call.home;
    }
    bool const has_body = call.callee != 0 && read_functions.count(call.callee) != 0;
    if (call.home == kOwnHome) {
        std::set<std::uint64_t> asked;
        return !has_body || stays_home(call.key, asked);
    }
    return has_body && given_homes.count({call.key, call.home}) != 0;
}

// ── The judgment of the stores of a borrow ──

// How a call stores a borrow in a holder (the stores of a borrow).
enum class StoreAnswer : std::uint8_t {
    none,
    body,  // a body that the call reaches stores the borrow
    marked,  // a function with no body in the unit, whose parameter of the borrow CRUCIBLE_LIFETIMEBOUND marks
    unseen,  // a function with no body in the unit and no mark
};

// A pair of the key of a parameter and the index of a parameter of the same
// function, whose borrow a body stores in the object of the first one.
using StoredPair = std::pair<std::uint64_t, int>;

// The answer of the call CALL when it reaches a function with no body in the unit,
// or none for a function with a body.  A deleted function runs no code.  The store of
// a closure names no callee: a unit that builds a closure has its body, and a body
// that the unit never reads stores nothing.  A body can keep the borrow in a way that
// the walk does not read, as the exchange of an atomic word does, so a mark that can
// only tell a store counts for a function with a body too.
StoreAnswer unseen_answer(const StoreCall& call) {
    if (call.callee == kNoCallee || deleted_functions.count(call.callee) != 0) {
        return StoreAnswer::none;
    }
    if (read_functions.count(call.callee) != 0) {
        return call.states_store ? StoreAnswer::marked : StoreAnswer::none;
    }
    return call.is_marked ? StoreAnswer::marked : StoreAnswer::unseen;
}

// The least fixed point of the stores of the unit (the stores of a borrow).  A pair
// holds when the body stores the borrow itself, or when a step of the body calls a
// function that stores it: by a pair that holds, or by a function with no body in
// the unit whose mark names the stored parameter (the verified mark).  WEAKEST is the
// weakest fact that counts as a store (the guessed stores).  Each round adds a pair or
// ends the walk, and no bound cuts it.  The set does not depend on the order of the
// effects.  Complexity: the pairs of the steps times the steps of the unit.
std::set<StoredPair> close_stores(Guess weakest) {
    std::set<StoredPair> stored;
    for (const auto& [key, effect] : unit_effects) {
        for (int source : effect.stores.sources) {
            stored.emplace(key, source);
        }
    }
    for (bool is_grown = true; is_grown;) {
        is_grown = false;
        for (const auto& [key, effect] : unit_effects) {
            for (const StoreStep& step : effect.stores.steps) {
                if (step.guess > weakest || stored.count(StoredPair{key, step.source}) != 0) {
                    continue;
                }
                StoreAnswer const unseen = unseen_answer(step.call);
                bool const is_stored = step.call.source < 0 || unseen == StoreAnswer::marked
                                    || (unseen == StoreAnswer::none
                                        && stored.count(StoredPair{step.call.holder, step.call.source}) != 0);
                if (is_stored) {
                    stored.emplace(key, step.source);
                    is_grown = true;
                }
            }
        }
    }
    return stored;
}

// The verified mark (the stores of a borrow): each function that a caller can
// lack, and whose body stores a borrow of a parameter in the object of a different
// parameter, by the fixed point WITH_MARK, gives the kind unmarked-store when the
// mark is not on the stored parameter.  The implicit object parameter takes no
// mark, so a store of a borrow of this gives the line at the function: the fix is
// an explicit object parameter this Self& self CRUCIBLE_LIFETIMEBOUND.  A parameter
// by value that holds no borrow ends with the frame, and the rule view-escape
// refuses its store.  Complexity: the parameters of the functions times their
// stores.
void check_store_marks(const std::set<StoredPair>& with_mark) {
    for (tree function : store_definitions) {
        int holder = 0;
        for (tree parameter = DECL_ARGUMENTS(function); parameter != NULL_TREE;
             parameter = DECL_CHAIN(parameter), ++holder) {
            std::uint64_t const key = parameter_key(function, holder);
            int source = 0;
            for (tree stored = DECL_ARGUMENTS(function); stored != NULL_TREE; stored = DECL_CHAIN(stored), ++source) {
                bool const is_object = source == 0 && DECL_IOBJ_MEMBER_FUNCTION_P(function);
                bool const is_markable = is_indirect_type(TREE_TYPE(stored)) || holds_borrow(TREE_TYPE(stored));
                if (source == holder || !is_markable || is_lifetime_bound_parameter(stored)
                    || with_mark.count(StoredPair{key, source}) == 0) {
                    continue;
                }
                // The implicit object parameter has the place of the function.
                location_t const location = is_object ? DECL_SOURCE_LOCATION(function) : DECL_SOURCE_LOCATION(stored);
                Place const place = place_of(location, Scope::quarantine);
                if (place.file != nullptr) {
                    add_finding(Kind::unmarked_store, nullptr, place,
                                qualified_name(function) + "() " + parameter_text(function, source) + " into "
                                    + parameter_text(function, holder));
                }
            }
        }
    }
}

// The static stores: each function whose body can put an address out of a parameter into static storage
// (keeps_in_static of keep.cpp) gives the kind unmarked-store, when no mark states that store and a caller can lack the
// body.  A mark that can also state a borrow of the result or of a different parameter does not state the store,
// because a caller with no body cannot tell the two apart (mark_states_static_store of escape.cpp).  Complexity: the
// parameters of the functions, and the calls that they reach.
void check_static_marks() {
    for (const UnmarkedParameter& parameter : unmarked_parameters) {
        if (keeps_in_static(parameter.function, parameter.index)) {
            add_finding(Kind::unmarked_store, nullptr, parameter.place, parameter.text + " into static storage");
        }
    }
    unmarked_parameters.clear();
}

// The answer of the call CALL, by the fixed point WITH_MARK of the unit.  A function
// with no body in the unit stores a borrow only of a parameter that its mark names:
// the unit of its body refuses a store of a parameter with no mark (the verified
// mark).
StoreAnswer store_answer(const StoreCall& call, const std::set<StoredPair>& with_mark) {
    StoreAnswer const unseen = unseen_answer(call);
    if (unseen == StoreAnswer::marked) {
        return unseen;
    }
    if (unseen == StoreAnswer::unseen) {
        return StoreAnswer::none;
    }
    return with_mark.count(StoredPair{call.holder, call.source}) != 0 ? StoreAnswer::body : StoreAnswer::none;
}

// The pairs of WITH_MARK whose body borrows the own object of the stored parameter, and
// not only a borrow that this object holds (the borrows of a local).  The set is a least
// fixed point as close_stores() is, and no guess counts.  A function with no body in the
// unit tells no such fact, so its call gives a pair only when the argument itself is a
// borrow of the object.
// Complexity: the pairs of the steps times the steps of the unit.
std::set<StoredPair> close_objects(const std::set<StoredPair>& with_mark) {
    std::set<StoredPair> objects;
    for (const auto& [key, effect] : unit_effects) {
        for (int source : effect.stores.objects) {
            objects.emplace(key, source);
        }
    }
    for (bool is_grown = true; is_grown;) {
        is_grown = false;
        for (const auto& [key, effect] : unit_effects) {
            for (const StoreStep& step : effect.stores.steps) {
                if (step.guess != Guess::none) {
                    continue;
                }
                StoreAnswer const answer = store_answer(step.call, with_mark);
                bool const is_borrow = step.lending == Lending::borrow && answer != StoreAnswer::none;
                bool const is_object = step.lending == Lending::object && answer == StoreAnswer::body
                                    && objects.count(StoredPair{step.call.holder, step.call.source}) != 0;
                if ((is_borrow || is_object) && objects.emplace(key, step.source).second) {
                    is_grown = true;
                }
            }
        }
    }
    return objects;
}

// Gives the kind stored-borrow for each store of a borrow of a local in an object of the
// caller, when the body itself or a body of the unit makes it (the borrows of a local).  SURE
// is the fixed point with no guess.
void judge_frame_stores(const std::set<StoredPair>& sure) {
    std::set<StoredPair> const objects = close_objects(sure);
    for (const FrameStore& store : frame_stores) {
        bool const is_held = store.earlier.source < 0 || store_answer(store.earlier, sure) != StoreAnswer::none;
        bool const is_own_store = store.store.source < 0;
        bool const is_call_store =
            !is_own_store && store_answer(store.store, sure) == StoreAnswer::body
            && (!store.needs_object || objects.count(StoredPair{store.store.holder, store.store.source}) != 0);
        bool const is_stored = is_held && (is_own_store || is_call_store);
        Place const place = is_stored ? place_of(store.location, Scope::quarantine) : Place{};
        if (place.file != nullptr) {
            add_finding(Kind::stored_borrow, nullptr, place, store.entity);
            note_body_store(place.spelling);
        }
    }
    frame_stores.clear();
}

// ── The judgment of the moves ──

// True when each exit of the body that the call of TAKING reaches follows a store
// of the whole object of the taking.  A function with no body in the unit stores
// nothing (fail closed).
bool builds_whole(const Taking& taking) {
    if (!taking.is_capture && read_functions.count(taking.callee) == 0) {
        return false;
    }
    auto effect = unit_effects.find(taking.key);
    return effect != unit_effects.end() && effect->second.all.has_built_exit && !effect->second.all.has_unbuilt_exit;
}

// True when each exit of the body that the call of TAKING reaches follows a store
// of the object behind a member at PATH of the object of the taking (the members).
bool builds_part(const Taking& taking, const std::vector<unsigned>& path) {
    if (!taking.is_capture && read_functions.count(taking.callee) == 0) {
        return false;
    }
    auto effect = unit_effects.find(taking.key);
    return effect != unit_effects.end() && effect->second.all.built_parts.count(path) != 0
        && effect->second.all.unbuilt_parts.count(path) == 0;
}

// The memo of the judgment of the moves: the node of the event that holds below a
// node of a history, which is the head of the key, for one way of reading it, or -1, the
// answer of each taking, the takings in hand, and a count of the cycles that cut an answer.
std::map<HistoryRead, int> holding_memo;
using MoveKey = std::pair<std::uint64_t, bool>;  // the key of the taking and is_refused
std::map<MoveKey, bool> moves_memo;
std::set<MoveKey> moves_in_progress;
std::unordered_map<std::uint64_t, bool> unbinds_memo;
std::set<std::uint64_t> unbinds_in_progress;
// The answers of moves_part for each taking, path of a part and kind of read, and
// the questions in hand (the parts of the moves).
using PartKey = std::tuple<MoveKey, std::vector<unsigned>, bool>;
std::map<PartKey, bool> parts_memo;
std::set<PartKey> parts_in_progress;
unsigned moves_cuts = 0;

bool moves_whole(const Taking& taking);
bool unbinds_whole(const Taking& taking);
bool moves_part(const Taking& taking, const std::vector<unsigned>& path, bool is_unbind);

// True when HOLDS gives true for one of HEADS, the heads of a history at the exits of the
// body of TAKING.  For a call that gave false, only an exit that can give false counts
// (refused_heads).  Complexity: linear in the heads.
template <class Holds>
bool any_head(const Taking& taking, const std::set<int>& heads, Holds holds) {
    return std::any_of(heads.begin(), heads.end(), [&](int head) {
        if (!taking.is_refused) {
            return holds(head);
        }
        auto const refused = refused_heads.find(head);
        return refused != refused_heads.end() && std::any_of(refused->second.begin(), refused->second.end(), holds);
    });
}

// The end of the text of a consuming call of a callee with no body in the unit.
constexpr const char* kNoBodyText = ", which reaches a function with no body in this unit";

// True when EVENT is a consuming call of a callee with no body in the unit, or of
// a function pointer: the call can move the object, and no body says that it
// keeps the object, so it counts as a move (fail closed, the hidden moves).  A
// try_ door gives no consuming call, and a lifted event keeps its own reading.
bool is_unseen_consuming(const MoveEvent& event) {
    return event.is_consuming_call && !event.is_lifted && !event.taking.is_capture
        && read_functions.count(event.taking.callee) == 0 && deleted_functions.count(event.taking.callee) == 0;
}

// True when the sorted set CLOSURES has CLOSURE.
bool has_closure(const TypeSet& closures, unsigned closure) {
    return std::binary_search(closures.begin(), closures.end(), closure);
}

// A question about the runs of closures (the reads of a capture): a function with one
// closure, or a function with two of them in their order.  The memo has each answer.
using RunQuestion = std::array<unsigned, 3>;
std::map<RunQuestion, bool> runs_memo;

// The answer to QUESTION: true when it, or a question that it asks in turn, is true.  STEP
// answers one question for its own body, and it adds the questions that the body asks about
// its callees.  No callee of a false answer has a true one, so each question of the search is
// false then, also in a cycle of the calls.  Complexity: linear in the questions that the
// search reaches.
template <class Step>
bool answer_runs(const RunQuestion& question, Step step) {
    std::set<RunQuestion> seen{question};
    std::vector<RunQuestion> waiting{question};
    while (!waiting.empty()) {
        RunQuestion const next = waiting.back();
        waiting.pop_back();
        auto const known = runs_memo.find(next);
        std::vector<RunQuestion> inner;
        if (known != runs_memo.end() ? known->second : step(next, inner)) {
            runs_memo[question] = true;
            return true;
        }
        for (const RunQuestion& asked : inner) {
            if (seen.insert(asked).second) {
                waiting.push_back(asked);
            }
        }
    }
    for (const RunQuestion& each : seen) {
        runs_memo.emplace(each, false);
    }
    return false;
}

// True when a call of FUNCTION can run CLOSURE, itself or in a callee.  A function with no
// body in the unit can run each closure (fail closed).  Complexity: the calls that the
// function reaches, one time for each closure.
bool runs_closure(unsigned function, unsigned closure) {
    return answer_runs(RunQuestion{function, closure, 0}, [](const RunQuestion& asked, auto& inner) {
        if (read_functions.count(asked[0]) == 0) {
            return true;
        }
        auto const body = unit_runs.find(asked[0]);
        if (body == unit_runs.end()) {
            return false;
        }
        bool is_run = has_closure(body->second.unordered, asked[1]);
        for (const RunNode& node : body->second.nodes) {
            if (has_closure(node.closures, asked[1])) {
                is_run = is_run || node.called == asked[1];
                inner.push_back(RunQuestion{node.function, asked[1], 0});
            }
        }
        return is_run;
    });
}

// True when ITEM, a use or an event, needs no destructor to run its closure, or when the
// destructor can run it (the uses of a destructor).
template <class Item>
bool can_run(const Item& item) {
    return item.run_closure == 0 || runs_closure(item.runner, item.run_closure);
}

// True when the node NODE of a body can run CLOSURE.
bool runs_at(const RunNode& node, unsigned closure) {
    return has_closure(node.closures, closure) && (node.called == closure || runs_closure(node.function, closure));
}

// True when a path of the body of CALLEE can run the closure SECOND after the closure FIRST,
// itself or in a callee (ClosureRuns).  The two arms of a match run on two paths.  A function
// with no body in the unit can run each closure (fail closed).  Complexity: the calls that
// the body reaches, one time for each pair.
bool runs_after(unsigned callee, unsigned first, unsigned second) {
    return answer_runs(RunQuestion{callee, first, second}, [](const RunQuestion& asked, auto& inner) {
        auto const [function, mover, reader] = asked;
        if (read_functions.count(function) == 0) {
            return true;
        }
        auto const body = unit_runs.find(function);
        if (body == unit_runs.end()) {
            return false;
        }
        const ClosureRuns& runs = body->second;
        if (has_closure(runs.unordered, mover) || has_closure(runs.unordered, reader)) {
            return true;
        }
        // True at the index of each node that a path reaches with a run of MOVER, the node
        // itself too.  Each node stands after the nodes that it names.
        std::vector<bool> has_mover(runs.nodes.size(), false);
        for (std::size_t index = 0; index < runs.nodes.size(); ++index) {
            const RunNode& node = runs.nodes[index];
            auto const is_after = [&](int before) {
                return before >= 0 && has_mover[static_cast<std::size_t>(before)];
            };
            bool const is_mover_before = is_after(node.before) || is_after(node.other);
            if (is_mover_before && node.kind != RunNode::Kind::own_move && runs_at(node, reader)) {
                return true;
            }
            if (node.is_shared && has_closure(node.closures, mover) && has_closure(node.closures, reader)) {
                inner.push_back(RunQuestion{node.function, mover, reader});
            }
            has_mover[index] = is_mover_before || (node.kind != RunNode::Kind::own_read && runs_at(node, mover));
        }
        return false;
    });
}

// True when the event EVENT counts for READ: a use leaves an event of the effect
// only, apart from a consuming call whose body unbinds the whole object, and a
// move into a named object of the name of the use, and a borrow reads only the
// event of a call.  An effect reads each event.
bool counts_for(const MoveEvent& event, const HistoryRead& read) {
    if (event.is_entry || read.is_entry_only) {
        return event.is_entry && read.is_entry_only;
    }
    if (read.call != 0
        && (event.call != read.call || (event.argument == read.argument && event.closure == read.closure)
            || !runs_after(read.callee, event.closure, read.closure))) {
        return false;
    }
    if (event.is_lifted && !read.is_unbinds_only) {
        return false;
    }
    if (read.is_effect) {
        return true;
    }
    if (event.is_effect_only
        && !(event.is_consuming_call && (unbinds_whole(event.taking) || is_unseen_consuming(event)))) {
        return false;
    }
    if (read.is_calls_only) {
        return event.is_call;
    }
    return event.name == 0 || event.name != read.name;
}

// True when the event EVENT holds for READ: a move, or a call whose body moves the
// whole object, and for a read of the unbinds, an unbind or a call whose body
// unbinds the whole object.  For a read of a part, a call whose body leaves that
// part, or a part that holds it, moved from or unbound holds too (the parts of
// the moves).
bool event_holds(const MoveEvent& event, const HistoryRead& read) {
    if (!counts_for(event, read)) {
        return false;
    }
    if (event.is_entry) {
        return true;
    }
    if (!can_run(event)) {
        return false;
    }
    // A call that takes a holder of the object holds when its body leaves the
    // object behind the member moved from or unbound (the members).
    if (!event.pointee.empty()) {
        std::vector<unsigned> path = event.pointee;
        path.insert(path.end(), read.part.begin(), read.part.end());
        return moves_part(event.taking, path, read.is_unbinds_only);
    }
    bool const is_part_call = event.is_call && !read.part.empty();
    // A move of an owner moves no object behind it, so only a call whose body moves that
    // object itself holds for it.
    if (std::any_of(read.part.begin(), read.part.end(), is_step_behind)) {
        return is_part_call
            && (moves_part(event.taking, read.part, read.is_unbinds_only)
                || (event.is_consuming_call && moves_part(event.taking, read.part, true)));
    }
    if (read.is_unbinds_only) {
        return event.is_unbind || (event.is_call && unbinds_whole(event.taking))
            || (is_part_call && moves_part(event.taking, read.part, true));
    }
    return !event.is_call || moves_whole(event.taking) || (event.is_consuming_call && unbinds_whole(event.taking))
        || is_unseen_consuming(event)
        || (is_part_call
            && (moves_part(event.taking, read.part, false)
                || (event.is_consuming_call && moves_part(event.taking, read.part, true))));
}

// The node of an event of the history below the head of READ that holds on a path
// with no later call that stores the whole object again, or -1 (event_holds).  A
// rebuild that stores the whole object ends its path, a store of the part that
// READ reads, or of a part that holds it, ends its path for READ, and a join holds
// when one of its paths holds.  Each node gets its answer one time
// (holding_memo); an answer that a cycle of the takings cut stays local to the
// query.  An explicit stack takes the place of a recursion, so a long history
// needs no deep stack.  Complexity: linear in the nodes below the head that the
// memo does not hold.
int holding_event(const HistoryRead& read) {
    std::map<int, int> local;
    auto key_of = [&](int node) {
        HistoryRead key = read;
        key.head = node;
        return key;
    };
    auto known = [&](int node, int& result) {
        if (node < 0) {
            result = -1;
            return true;
        }
        auto const memo = holding_memo.find(key_of(node));
        auto const kept = memo != holding_memo.end() ? local.end() : local.find(node);
        if (memo == holding_memo.end() && kept == local.end()) {
            return false;
        }
        result = memo != holding_memo.end() ? memo->second : kept->second;
        return true;
    };
    std::vector<std::pair<int, unsigned>> stack{{read.head, moves_cuts}};
    while (!stack.empty()) {
        auto const [node, cuts] = stack.back();
        int result = -1;
        if (known(node, result)) {
            stack.pop_back();
            continue;
        }
        const HistoryNode& item = history_nodes[static_cast<std::size_t>(node)];
        int waiting = -1;
        switch (item.kind) {
            case HistoryKind::event:
                if (event_holds(item.event, read)) {
                    result = node;
                } else if (!known(item.previous, result)) {
                    waiting = item.previous;
                }
                break;
            case HistoryKind::rebuild:
                // A closure of a call can run alone, so what a different closure of the call
                // builds is no rebuild for it.
                if ((read.call != 0 || !can_run(item.event)
                     || !(item.event.pointee.empty() ? builds_whole(item.event.taking)
                                                     : builds_part(item.event.taking, item.event.pointee)))
                    && !known(item.previous, result)) {
                    waiting = item.previous;
                }
                break;
            case HistoryKind::join:
                if (!known(item.previous, result)) {
                    waiting = item.previous;
                } else if (result < 0 && !known(item.other, result)) {
                    waiting = item.other;
                }
                break;
            case HistoryKind::part_built: {
                bool const is_stored = !read.part.empty() && item.path.size() <= read.part.size()
                                    && std::equal(item.path.begin(), item.path.end(), read.part.begin());
                if (!is_stored && !known(item.previous, result)) {
                    waiting = item.previous;
                }
                break;
            }
        }
        if (waiting >= 0) {
            stack.emplace_back(waiting, moves_cuts);
            continue;
        }
        stack.pop_back();
        if (cuts == moves_cuts) {
            holding_memo.emplace(key_of(node), result);
        } else {
            local.emplace(node, result);
        }
    }
    int result = -1;
    static_cast<void>(known(read.head, result));
    return result;
}

// True when a path of a body that the call of TAKING reaches leaves the whole
// object of the taking moved from: a move, or a call that moves it, when no later
// call of the path builds it again.  A function with no body in the unit moves
// nothing (fail open).  A cycle of the calls gives the least fixed point: a taking
// in hand moves nothing, and an answer that such a cut gave stays out of the memo.
bool moves_whole(const Taking& taking) {
    if (!taking.is_capture && read_functions.count(taking.callee) == 0) {
        return false;
    }
    MoveKey const key{taking.key, taking.is_refused};
    auto const memo = moves_memo.find(key);
    if (memo != moves_memo.end()) {
        return memo->second;
    }
    if (!moves_in_progress.insert(key).second) {
        ++moves_cuts;
        return false;
    }
    unsigned const cuts = moves_cuts;
    bool is_moved = false;
    auto const effect = unit_effects.find(taking.key);
    if (effect != unit_effects.end()) {
        is_moved = any_head(taking, effect->second.all.moving,
                            [](int head) { return holding_event(HistoryRead{head, 0, false, true}) >= 0; });
    }
    moves_in_progress.erase(key);
    if (is_moved || cuts == moves_cuts) {
        moves_memo.emplace(key, is_moved);
    }
    return is_moved;
}

// True when a path of a body that the call of TAKING reaches leaves the whole
// object of the taking unbound: a call of a door that empties a binding of it, or
// a call that unbinds it, when no later call of the path builds it again (the
// unbinds).  The rest is as moves_whole.
bool unbinds_whole(const Taking& taking) {
    if (!taking.is_capture && read_functions.count(taking.callee) == 0) {
        return false;
    }
    auto const memo = unbinds_memo.find(taking.key);
    if (memo != unbinds_memo.end()) {
        return memo->second;
    }
    if (!unbinds_in_progress.insert(taking.key).second) {
        ++moves_cuts;
        return false;
    }
    unsigned const cuts = moves_cuts;
    bool is_unbound = false;
    auto const effect = unit_effects.find(taking.key);
    if (effect != unit_effects.end()) {
        for (int head : effect->second.all.moving) {
            HistoryRead read{head, 0, false, true};
            read.is_unbinds_only = true;
            if (holding_event(read) >= 0) {
                is_unbound = true;
                break;
            }
        }
    }
    unbinds_in_progress.erase(taking.key);
    if (is_unbound || cuts == moves_cuts) {
        unbinds_memo.emplace(taking.key, is_unbound);
    }
    return is_unbound;
}

// True when a path of a body that the call of TAKING reaches leaves the part at
// PATH of the whole object of the taking moved from, or unbound with IS_UNBIND:
// the history of a part whose path starts PATH holds for the rest of PATH, or the
// history of the whole object holds for PATH, as a call of a second callee that
// moves the part does (the parts of the moves).  The rest is as moves_whole.
// Complexity: the part heads of the effect, and each node of a history one time
// for each taking and path.
bool moves_part(const Taking& taking, const std::vector<unsigned>& path, bool is_unbind) {
    if (path.empty() || (!taking.is_capture && read_functions.count(taking.callee) == 0)) {
        return false;
    }
    PartKey const key{MoveKey{taking.key, taking.is_refused}, path, is_unbind};
    auto const memo = parts_memo.find(key);
    if (memo != parts_memo.end()) {
        return memo->second;
    }
    if (!parts_in_progress.insert(key).second) {
        ++moves_cuts;
        return false;
    }
    unsigned const cuts = moves_cuts;
    bool is_moved = false;
    auto const effect = unit_effects.find(taking.key);
    if (effect != unit_effects.end()) {
        auto const holds = [&](int head, std::vector<unsigned> rest) {
            HistoryRead read{head, 0, false, true};
            read.is_unbinds_only = is_unbind;
            read.part = std::move(rest);
            return holding_event(read) >= 0;
        };
        // A move of a holder moves no object behind its member, so only a history
        // at or below the last step behind a member holds for such a part (the
        // members).
        auto const last_pointee = std::find_if(path.rbegin(), path.rend(), is_step_behind);
        std::size_t const least = last_pointee == path.rend() ? 0 : path.rend() - last_pointee;
        for (const auto& [part, heads] : effect->second.all.moving_parts) {
            bool const is_prefix = part.size() <= path.size() && part.size() >= least
                                && std::equal(part.begin(), part.end(), path.begin());
            if (is_moved || !is_prefix) {
                continue;
            }
            std::vector<unsigned> const rest(path.begin() + static_cast<std::ptrdiff_t>(part.size()), path.end());
            is_moved = any_head(taking, heads, [&](int head) { return holds(head, rest); });
        }
        is_moved =
            is_moved
            || (least == 0 && any_head(taking, effect->second.all.moving, [&](int head) { return holds(head, path); }));
    }
    parts_in_progress.erase(key);
    if (is_moved || cuts == moves_cuts) {
        parts_memo.emplace(key, is_moved);
    }
    return is_moved;
}

// True when a path of a body that the call of TAKING reaches leaves an object
// behind a member of the object of the taking moved from or unbound (the
// members).  With ENTERS_OWNERS, the object behind an owner counts too when the
// caller can use that owner (is_open_part), as it can use a Box that it gives.  A
// class can empty its own private Box.  Complexity: the part heads of the effect,
// one memoized moves_part each.
bool moves_pointee(const Taking& taking, bool enters_owners) {
    auto const effect = unit_effects.find(taking.key);
    if (effect == unit_effects.end()) {
        return false;
    }
    const Ends& all = effect->second.all;
    for (const auto& [part, heads] : all.moving_parts) {
        bool const is_behind = std::find(part.begin(), part.end(), kPointeeStep) != part.end()
                            || (enters_owners && std::find(part.begin(), part.end(), kOwnerStep) != part.end()
                                && all.open_parts.count(part) != 0);
        if (is_behind && moves_part(taking, part, false)) {
            return true;
        }
    }
    return false;
}

// True when a path of a body that the call of TAKING reaches leaves a part of the object of
// the taking moved from that a caller can use (is_open_part).  Complexity: the open parts of
// the effect, one memoized moves_part each.
bool moves_open_part(const Taking& taking) {
    auto const effect = unit_effects.find(taking.key);
    return effect != unit_effects.end()
        && std::any_of(effect->second.all.open_parts.begin(), effect->second.all.open_parts.end(),
                       [&](const std::vector<unsigned>& part) { return moves_part(taking, part, false); });
}

// The hidden moves: each function that a caller in a different unit can lack, or that the
// code takes as a value, gives the kind hidden-move when its body can leave an object of
// its caller moved from or unbound: the whole object of a parameter by a reference or by a
// pointer to an object that is not const, or its own object through a member with no &&
// qualifier.  Such a caller reads the call as no move, so the signature must state the
// move: a parameter by an rvalue reference or by value, or a member with the && qualifier.
// A body that can leave an object behind a member of a parameter of each kind moved from
// gives the kind too, because a caller gives that object through the holder (the members).
// Complexity: the parameters of the functions, each one memoized query of moves_whole,
// unbinds_whole and moves_pointee.
void check_hidden_moves() {
    for (const MovingParameter& moving : moving_parameters) {
        bool const is_value = function_values.count(moving.function) != 0 || function_values.count(moving.pattern) != 0;
        if (!moving.is_hidden && !is_value) {
            continue;
        }
        Taking taking;
        taking.callee = moving.function;
        taking.key = moving.key;
        auto const add_move = [&](const char* text) {
            add_finding(Kind::hidden_move, nullptr, moving.place, moving.function_name + text + moving.text);
            if (!moving.is_hidden) {
                moves_behind_pointers.insert(moving.place.spelling);
            }
        };
        // A consuming call that unbinds the object counts as a move of it too, so the
        // unbind names the finding first.
        if (moving.gives_object && unbinds_whole(taking)) {
            add_move("() unbinds ");
        } else if (moving.gives_object && moves_whole(taking)) {
            add_move("() moves ");
        }
        // An object behind a member of a parameter is an object of the caller, also
        // when the parameter is const or by value (the members).
        if (moving.gives_pointee && moves_pointee(taking, moving.gives_object)) {
            add_move("() moves an object behind a member of ");
        } else if (moving.gives_object && moves_open_part(taking)) {
            add_move("() moves a member of ");
        }
    }
    moving_parameters.clear();
    moving_function_ids.clear();
    function_values.clear();
}

// The paths from an object to each part of it that the body of a closure reads through the
// capture CAPTURE before it stores the part, by the key of the capture, and the captures in
// hand (the reads of a capture).
std::map<std::uint64_t, std::set<std::vector<unsigned>>> captured_paths_memo;
std::set<std::uint64_t> captured_paths_in_progress;

// The paths of CAPTURE (captured_paths_memo).  A read behind a call of a second closure adds
// the paths of that closure.  A cycle of the closures adds nothing (fail open).  Complexity:
// the reads of the captures that the body reaches, each one memoized query of holding_event.
std::set<std::vector<unsigned>> captured_paths(const Taking& capture) {
    auto const memo = captured_paths_memo.find(capture.key);
    if (memo != captured_paths_memo.end()) {
        return memo->second;
    }
    std::set<std::vector<unsigned>> found;
    auto const effect = unit_effects.find(capture.key);
    if (effect == unit_effects.end() || !captured_paths_in_progress.insert(capture.key).second) {
        return found;
    }
    for (const CapturedRead& read : effect->second.reads) {
        HistoryRead entry;
        entry.head = read.head;
        entry.part = read.part;
        entry.is_entry_only = true;
        if ((read.has_target && builds_whole(read.target)) || holding_event(entry) < 0) {
            continue;
        }
        std::vector<unsigned> path = read.prefix;
        path.insert(path.end(), read.part.begin(), read.part.end());
        if (!read.is_closure_call) {
            found.insert(std::move(path));
            continue;
        }
        for (const std::vector<unsigned>& inner : captured_paths(read.reader)) {
            std::vector<unsigned> whole = path;
            whole.insert(whole.end(), inner.begin(), inner.end());
            found.insert(std::move(whole));
        }
    }
    captured_paths_in_progress.erase(capture.key);
    if (captured_paths_in_progress.empty()) {
        captured_paths_memo.emplace(capture.key, found);
    }
    return found;
}

// The node of the event that holds for the read READ of USE, or -1.  A call of a closure
// reads each part that its body reads, and a part beside the moved place is no use of it.
int holding_event_of(const MovedUse& use, const HistoryRead& read) {
    if (!use.is_closure_call) {
        return holding_event(read);
    }
    if (!can_run(use)) {
        return -1;
    }
    for (const std::vector<unsigned>& path : captured_paths(use.reader)) {
        if (path.size() < use.below.size() || !std::equal(use.below.begin(), use.below.end(), path.begin())) {
            continue;
        }
        HistoryRead part = read;
        part.part.insert(part.part.end(), path.begin() + static_cast<std::ptrdiff_t>(use.below.size()), path.end());
        int const holding = holding_event(part);
        if (holding >= 0) {
            return holding;
        }
    }
    return -1;
}

// Judges each use of a moved object at the end of the unit: a move, or a call
// whose body leaves the whole object moved from on one path, when no later call
// of the path stores the whole object again.  A use as the argument of a call
// that stores the whole object again reads nothing.  Complexity: linear in the
// uses and in the nodes of the histories.
void judge_moved_uses() {
    for (const MovedUse& use : moved_uses) {
        Place place = place_of(use.location, Scope::quarantine);
        if (place.file == nullptr || (use.has_target && builds_whole(use.target))) {
            continue;
        }
        for (const HistoryRead& read : use.reads) {
            int const holding = holding_event_of(use, read);
            if (holding >= 0) {
                const MoveEvent& move = history_nodes[static_cast<std::size_t>(holding)].event;
                bool const is_unseen = is_unseen_consuming(move);
                std::string const text = is_unseen ? move.text.substr(0, move.call_text_size) + kNoBodyText : move.text;
                add_finding(Kind::moved_use, nullptr, place, use.name + " after " + text);
                end_locations.emplace(place.spelling, move.location);
                if (move.is_unbind || (move.is_consuming_call && !is_unseen)) {
                    unbound_uses.insert(place.spelling);
                }
                break;
            }
        }
    }
    moved_uses.clear();
    history_nodes.clear();
    refused_heads.clear();
    holding_memo.clear();
    moves_memo.clear();
    moves_in_progress.clear();
    unbinds_memo.clear();
    unbinds_in_progress.clear();
    parts_memo.clear();
    parts_in_progress.clear();
    captured_paths_memo.clear();
    runs_memo.clear();
    unit_runs.clear();
}

}  // namespace

unsigned owner_key(tree type) {
    type = element_class(type);
    if (type == NULL_TREE || !RECORD_OR_UNION_TYPE_P(type)) {
        return kOwnsNothing;
    }
    unsigned const id = TYPE_UID(type);
    if (taken_owners.count(id) == 0 && !keep_taken_owners(type)) {
        check_at_end(CheckSubject{type, NULL_TREE}, [type] { close_taken_owners(type); });
    }
    return id;
}

Taking taking_of_parameter(tree callee, std::size_t index, tree held) {
    Taking taking;
    taking.owners = owner_key(held);
    if (callee != NULL_TREE) {
        tree function = DECL_CLONED_FUNCTION_P(callee) ? DECL_CLONED_FUNCTION(callee) : callee;
        taking.callee = DECL_UID(function);
        taking.key = parameter_key(function, static_cast<int>(index));
        if (DECL_DELETED_FN(function)) {
            deleted_functions.insert(DECL_UID(function));
        }
        if (DECL_IS_OPERATOR_DELETE_P(function) && !DECL_CLASS_SCOPE_P(function)) {
            releasing_functions.insert(DECL_UID(function));
        }
    }
    return taking;
}

Taking taking_of_capture(unsigned closure, unsigned field) {
    Taking taking;
    taking.key = capture_key(closure, field);
    taking.is_capture = true;
    return taking;
}

CallEnd call_end(const Taking& taking, const TypeSet& types) {
    const TakingEnds& ends = ends_of(taking);
    if (have_common_type(types, ends.ended)) {
        return CallEnd::body;
    }
    // After an error of the unit, a function with no record can have a body.
    return !seen_error() && have_common_type(types, ends.unseen) ? CallEnd::unseen : CallEnd::none;
}

CallEnd call_end(const Taking& taking, unsigned owners) {
    auto found = taken_owners.find(owners);
    return found != taken_owners.end() ? call_end(taking, found->second) : CallEnd::none;
}

// The fields of ONE and then the fields of OTHER.
FieldPath joined_path(FieldPath one, const FieldPath& other) {
    one.insert(one.end(), other.begin(), other.end());
    return one;
}

// The pair of the objects that the two arguments of CALL give to the two parameters of
// FACT: the writer and the reader are the parameters of the body of the call, or the
// indices of the arguments for one object.  The function is 0 when CALL does not call
// the function of FACT with these two parameters.
AliasPair pair_of_call(const AliasPair& fact, const AliasCall& call) {
    bool const is_in_order = fact.writer == call.first && fact.reader == call.second;
    bool const is_reversed = fact.writer == call.second && fact.reader == call.first;
    if (fact.function != call.callee || (!is_in_order && !is_reversed)) {
        return AliasPair{};
    }
    return AliasPair{call.caller != 0 ? call.caller : call.callee, is_in_order ? call.caller_first : call.caller_second,
                     is_in_order ? call.caller_second : call.caller_first,
                     joined_path(is_in_order ? call.first_path : call.second_path, fact.writer_path),
                     joined_path(is_in_order ? call.second_path : call.first_path, fact.reader_path)};
}

// The longest path of fields of a fact.  A recursive body that passes a part of its
// object on would make a longer path in each step of the fixed point.
constexpr std::size_t kFactFields = 8;

// Gives the facts FACTS of the bodies of the unit to the bodies that pass their
// parameters on, and adds a finding for each call that gives one object to the two
// parameters of a fact (one owner for two parameters).  Complexity: the facts times the
// calls, for each step of a pair through a body.
void judge_alias_calls(std::map<AliasPair, AliasLines>& facts) {
    std::vector<std::pair<AliasPair, AliasLines>> work(facts.begin(), facts.end());
    std::map<std::pair<location_t, std::string>, AliasLines> found;
    while (!work.empty()) {
        auto const [fact, lines] = std::move(work.back());
        work.pop_back();
        for (const AliasCall& call : alias_calls) {
            AliasPair pair = pair_of_call(fact, call);
            if (pair.function == 0) {
                continue;
            }
            if (call.caller == 0) {
                if (pair.writer_path == pair.reader_path) {
                    found.emplace(std::make_pair(call.location, call.entity),
                                  AliasLines{lines.end, lines.read, call.has_object});
                }
            } else if (pair.writer_path.size() <= kFactFields && pair.reader_path.size() <= kFactFields
                       && facts.emplace(pair, lines).second) {
                work.emplace_back(std::move(pair), lines);
            }
        }
    }
    for (const auto& [call, lines] : found) {
        Place const place = place_of(call.first, Scope::quarantine);
        if (place.file != nullptr) {
            add_finding(Kind::two_names, nullptr, place, call.second);
            alias_lines.emplace(FindingKey{place.spelling, call.second}, lines);
        }
    }
    alias_calls.clear();
}

// True when the homes with the questions ONE and OTHER are of two paths that join, as the paths of a loop
// with one pass and with two.  A call on one path replaces the form that it finds by forms with different
// homes for its question, so two forms of one path differ in the home of a common question.  Two paths
// can also ask different questions after the join, because the owner is at a different place on each one.
// Complexity: the product of the two counts of questions.
bool are_of_two_paths(const std::set<HomeCall>& one, const std::set<HomeCall>& other) {
    auto const has_same_homes = [](const std::set<HomeCall>& from, const std::set<HomeCall>& to) {
        return std::all_of(from.begin(), from.end(), [&](const HomeCall& call) {
            return to.count(call) != 0 || std::none_of(to.begin(), to.end(), [&](const HomeCall& known) {
                       return known.key == call.key && known.callee == call.callee;
                   });
        });
    };
    return one != other && has_same_homes(one, other) && has_same_homes(other, one);
}

// The end that makes USE stale, with its text, or an empty text (the homes of an owner).  The
// homes that count are the ones whose questions all have the answer yes.  When no one has, each home
// counts that no turn of a body proves wrong: then the owner is in one of them, and the walk does not
// know in which one.  The use is stale when the owner ended in each home of one path that counts.  Two
// forms with the same questions are one home on two paths that join before the use, so an end on one of
// the paths is enough, and the same holds for two forms of two paths (are_of_two_paths).  The homes of a
// call that are paths through its body count as one home too (HomeCall::is_path).
std::string stale_text(const StaleUse& use, const JudgedEnd*& found) {
    auto const text_of = [&](const JudgedEnd& end, bool is_own) {
        bool const is_lent = !use.is_holder || use.is_receiver || ends_of(use.lender).is_lent;
        return !is_lent ? std::string() : use.is_through && is_own ? judged_through_text(use, end) : judged_text(end);
    };
    // The call of END gave an owner of an object with more than one to its result.  Then an end of
    // that owner in the body is no end of an owner that stays in the object.
    auto const is_beside_given = [](const JudgedEnd& end, const HomeOfLoan& home) {
        bool const stays = home.calls.count(HomeCall{end.taking.key, end.taking.callee, kOwnHome, false}) != 0
                        || home.calls.count(HomeCall{end.taking.key, end.taking.callee, kOwnHome, true}) != 0;
        return home.is_of_many && stays && given_homes.count({end.taking.key, kResultHome}) != 0;
    };
    auto const first_text = [&](const std::vector<JudgedEnd>& ends, bool is_own, const HomeOfLoan& home) {
        for (const JudgedEnd& end : ends) {
            JudgedEnd judged = end;
            judged.taking.is_inner = end.taking.is_inner || (end.kind == EndKind::call && is_beside_given(end, home));
            std::string text = text_of(judged, is_own);
            if (!text.empty()) {
                found = &end;
                return text;
            }
        }
        return std::string();
    };
    if (use.homes.empty()) {
        return first_text(use.ends, true, HomeOfLoan{});
    }
    // The homes of which each question that ASKS picks has the answer yes.
    auto const homes_with = [&](auto asks) {
        std::vector<const HomeOfLoan*> chosen;
        for (const HomeOfLoan& home : use.homes) {
            if (std::all_of(home.calls.begin(), home.calls.end(),
                            [&](const HomeCall& call) { return !asks(call) || gives_home(call); })) {
                chosen.push_back(&home);
            }
        }
        return chosen;
    };
    std::vector<const HomeOfLoan*> counted = homes_with([](const HomeCall&) { return true; });
    if (counted.empty()) {
        counted = homes_with([](const HomeCall& call) { return call.is_turn; });
    }
    if (counted.empty()) {
        counted = homes_with([](const HomeCall&) { return false; });
    }
    // The questions of a home, with one name for the homes of a call that are paths.
    auto const home_of = [](const HomeOfLoan& form) {
        std::set<HomeCall> calls;
        for (HomeCall call : form.calls) {
            call.home = call.is_path ? kResultHome : call.home;
            calls.insert(call);
        }
        return calls;
    };
    std::map<std::set<HomeCall>, std::pair<std::string, const JudgedEnd*>> texts;
    for (const HomeOfLoan* const form : counted) {
        auto& [text, end] = texts[home_of(*form)];
        if (text.empty()) {
            text = first_text(form->ends, form == &use.homes.front(), *form);
            end = found;
        }
    }
    for (const HomeOfLoan* const form : counted) {
        std::set<HomeCall> const calls = home_of(*form);
        auto const& [text, end] = texts.at(calls);
        bool const is_stale = !text.empty() && std::all_of(texts.begin(), texts.end(), [&](const auto& other) {
            return !other.second.first.empty() || are_of_two_paths(calls, other.first);
        });
        if (is_stale) {
            found = end;
            return text;
        }
    }
    return std::string();
}

// True when the later call CALL of a chain can store the borrow in its holder.  The low half of the key of a
// parameter is its index (parameter_key).  A closure can keep each argument that it gets (fail closed).
bool can_store_again(const StoreCall& call) {
    return call.callee == kNoCallee || can_carry(call.callee, static_cast<int>(call.holder & 0xFFFFFFFFU), call.source);
}

// True when no call stored the borrow of USE, or when the first call stores it, by the fixed point WITH_MARK of
// the unit, and each later call can carry it on into its holder (the stores).  The later calls only take a
// finding away, so each one that carry.cpp cannot prove to store nothing keeps it (fail closed).  A borrow that
// only a bound function brings has no such finding without them.  So each later call must be known to store it
// there (the bound calls).  Complexity: linear in the carriers, apart from the bodies that can_carry() asks.
bool reaches_holder(const StaleUse& use, const std::set<StoredPair>& with_mark) {
    auto const is_known = [&with_mark](const StoreCall& call) {
        return store_answer(call, with_mark) != StoreAnswer::none;
    };
    return use.store.source < 0
        || (is_known(use.store)
            && (use.is_bound ? std::all_of(use.carriers.begin(), use.carriers.end(), is_known)
                             : std::all_of(use.carriers.begin(), use.carriers.end(), can_store_again)));
}

// True when USE needs no fact of a callee, or when FACTS have it (the order in a body).
bool has_order(const StaleUse& use, const std::set<OrderPair>& facts) {
    return use.needs.lender == 0 || facts.count(use.needs) != 0;
}

// The least fixed point of the reads after an end: the pairs whose body reads the borrow after the end of
// the owner, itself or in a callee.  WITH_MARK has the stores of the unit.  Complexity: the uses with a pair
// times the depth of the calls.
std::set<OrderPair> close_orders(const std::set<StoredPair>& with_mark) {
    std::vector<const StaleUse*> open;
    for (const StaleUse& use : stale_uses) {
        const JudgedEnd* end = nullptr;
        bool const is_stored = reaches_holder(use, with_mark);
        if (use.pair.lender != 0 && use.alias.function == 0 && is_stored && !stale_text(use, end).empty()) {
            open.push_back(&use);
        }
    }
    std::set<OrderPair> facts;
    for (bool is_grown = true; is_grown;) {
        is_grown = false;
        for (const StaleUse* const use : open) {
            is_grown = (has_order(*use, facts) && facts.insert(use->pair).second) || is_grown;
        }
    }
    return facts;
}

// The record of parameter 0 of each bound function becomes the record of the capture of the closure that
// stands for it (the bound calls).  Each other parameter of the function is an argument of that closure.
// Complexity: linear in the records of the bound functions.
void adopt_bound_calls() {
    for (unsigned const function : bound_functions) {
        auto const known = unit_effects.find(static_cast<std::uint64_t>(function) << 32);
        if (known == unit_effects.end()) {
            continue;
        }
        Effect adopted = known->second;
        Stores stores;
        for (int const source : adopted.stores.sources) {
            if (source > 0) {
                stores.add_source(kFromArgument, adopted.stores.objects.count(source) != 0);
            }
        }
        for (StoreStep step : adopted.stores.steps) {
            if (step.source > 0) {
                step.source = kFromArgument;
                stores.steps.insert(std::move(step));
            }
        }
        adopted.stores = std::move(stores);
        unit_effects.emplace(capture_key(function | kBoundCall, kBoundObject), std::move(adopted));
    }
    bound_functions.clear();
}

// True when an opt-out region takes a finding of the kind stale-borrow at PLACE away.  Each region is complete at the
// end of the unit.  Complexity: linear in the regions.
bool is_covered_by_region(const Place& place) {
    Finding finding;
    finding.kind = Kind::stale_borrow;
    finding.file = place.file;
    finding.line = place.line;
    return is_opted_out(finding);
}

void finish_live_borrows() {
    for (StaleUse& use : stale_uses) {
        if (use.destructor != 0) {
            keep_read_ends(use);
        }
    }
    auto const is_unread = [](const StaleUse& use) { return use.destructor != 0 && use.ends.empty(); };
    stale_uses.erase(std::remove_if(stale_uses.begin(), stale_uses.end(), is_unread), stale_uses.end());
    destructor_reads.clear();
    declared_reads.clear();
    adopt_bound_calls();
    close_homes();
    auto const is_of_call = [](const auto& record) { return record.store.source >= 0; };
    bool const has_store = std::any_of(stale_uses.begin(), stale_uses.end(), is_of_call)
                        || std::any_of(sibling_borrows.begin(), sibling_borrows.end(), is_of_call);
    std::set<StoredPair> const with_mark = has_store ? close_stores(Guess::closure) : std::set<StoredPair>{};
    if (!store_definitions.empty()) {
        check_store_marks(close_stores(Guess::direct));
    }
    if (!frame_stores.empty()) {
        judge_frame_stores(close_stores(Guess::none));
    }
    check_static_marks();
    judge_static_calls();
    store_definitions.clear();
    store_definition_ids.clear();
    // The runs of destructors come after the uses by a name, which tell of the same end.
    std::stable_partition(stale_uses.begin(), stale_uses.end(),
                          [](const StaleUse& use) { return use.destructor == 0; });
    std::set<std::pair<int, int>> told;
    // A use through a capture comes after each other use, so a finding of a
    // different form at the same place keeps its text.  A plain borrow beside a
    // writer keeps its place in the first pass.
    std::map<AliasPair, AliasLines> alias_facts;
    std::set<OrderPair> const facts = close_orders(with_mark);
    for (bool const is_through_pass : {false, true}) {
        for (const StaleUse& use : stale_uses) {
            if (use.pair.lender != 0 || !has_order(use, facts)) {
                continue;
            }
            bool const is_late = use.is_through && !use.is_plain;
            Place place = is_late == is_through_pass ? place_of(use.location, Scope::quarantine) : Place{};
            if (place.file == nullptr) {
                continue;
            }
            // A loan of a store holds only when each call of the store stores the borrow.
            if (!reaches_holder(use, with_mark)) {
                continue;
            }
            // A use that is stale only for two names of one object is a fact of the
            // body, and a call that gives the two names is the finding.
            if (use.alias.function != 0) {
                if (!judged_text(use.ends.front()).empty()) {
                    alias_facts.emplace(use.alias, AliasLines{use.ends.front().location, use.location, false});
                }
                continue;
            }
            if (use.destructor != 0 && told.count(use.held) != 0) {
                continue;
            }
            const JudgedEnd* end = nullptr;
            std::string const text = stale_text(use, end);
            if (!text.empty()) {
                // A region can opt the use by the name out.  Then the destructor outside of the region tells of the end.
                if (use.destructor == 0 && use.held.first != 0 && !is_covered_by_region(place)) {
                    told.insert(use.held);
                }
                add_finding(Kind::stale_borrow, nullptr, place, use.borrow + " after " + text);
                end_locations.emplace(place.spelling, end->location);
                if (is_displacement(*end)) {
                    displaced_uses.insert(place.spelling);
                }
                if (use.stored_at != UNKNOWN_LOCATION) {
                    store_locations.emplace(place.spelling, use.stored_at);
                }
            }
        }
    }
    judge_alias_calls(alias_facts);
    for (const SiblingBorrow& store : sibling_borrows) {
        Place const place = place_of(store.location, Scope::quarantine);
        // A store of a call holds only when the call stores the borrow.
        bool const is_stored = store.store.source < 0 || store_answer(store.store, with_mark) != StoreAnswer::none;
        bool const is_borrow = store.copied_member == 0 || own_borrow_members.count(store.copied_member) != 0;
        if (place.file != nullptr && is_stored && is_borrow) {
            add_finding(Kind::sibling_borrow, nullptr, place, store.entity);
            sibling_texts.emplace(FindingKey{place.spelling, store.entity}, std::make_pair(store.reason, store.cure));
        }
    }
    check_hidden_moves();
    judge_moved_uses();
    sibling_borrows.clear();
    own_borrow_members.clear();
    stale_uses.clear();
    turned_homes.clear();
    unit_effects.clear();
    taking_ends.clear();
    member_chains_of_classes.clear();
    finish_carries();
    finish_keeps();
}

void report_moved_use(const Finding& finding) {
    error_at(finding.spelling, "this use reads %s", finding.entity.c_str());
    bool const is_unbound = unbound_uses.count(finding.spelling) != 0;
    auto end = end_locations.find(finding.spelling);
    if (end != end_locations.end()) {
        inform(end->second, is_unbound ? "the object can be unbound here, so the use reads an empty binding"
                                       : "the object can be moved from here, so the use reads a moved-from object");
    }
    inform(finding.spelling, is_unbound ? "use the object before the call that unbinds it, and read only its state "
                                          "after the call, with a state test of the base"
                                        : "use the object before the move, or assign it a new value after the move "
                                          "and before the use");
    inform(finding.spelling, "a test of this refusal is a fixture that must not compile");
}

void note_function_values(tree variable) {
    tree initial = DECL_INITIAL(variable);
    if (initial != NULL_TREE && initial != error_mark_node) {
        static_cast<void>(cp_walk_tree_without_duplicates(&initial, note_value_of_initializer, nullptr));
    }
}

void report_hidden_move(const Finding& finding) {
    error_at(finding.spelling,
             "this body moves or unbinds an object of the caller that it gets through a parameter, by a reference, a "
             "pointer or a member, and a caller %s cannot see the move: %s",
             moves_behind_pointers.count(finding.spelling) != 0 ? "through a function pointer" : "in a different unit",
             finding.entity.c_str());
    inform(finding.spelling, "such a caller reads the call as no move, so its use after the call reads a moved-from "
                             "object or an empty binding");
    inform(finding.spelling, "take the object itself by an rvalue reference or by value, or give the member the "
                             "%<&&%> qualifier, so the signature states the move");
    inform(finding.spelling, "a test of this refusal is a fixture that must not compile");
}

void report_stale_borrow(const Finding& finding) {
    if (unjudged_functions.count(finding.spelling) != 0) {
        error_at(finding.spelling,
                 "this function has more borrows than the walk of the live borrows follows, so it judges %s",
                 finding.entity.c_str());
        inform(finding.spelling,
               "one name can hold %wu borrows at one time, and one function can have %wu.  Split the "
               "function, or end each borrow in a scope of its own before the next owner moves",
               static_cast<unsigned HOST_WIDE_INT>(kMostLoansOfName), static_cast<unsigned HOST_WIDE_INT>(kMostLoans));
        return;
    }
    error_at(finding.spelling, "this use reads a %s", finding.entity.c_str());
    auto const store = store_locations.find(finding.spelling);
    if (store != store_locations.end()) {
        inform(store->second, "this call keeps the borrow in the object that the use reads later");
    }
    auto end = end_locations.find(finding.spelling);
    if (end != end_locations.end()) {
        inform(end->second, displaced_uses.count(finding.spelling) != 0
                                ? "this call can end or move an element of the borrowed object, so the use reads an "
                                  "old count or a different element"
                                : "the borrowed object can end here, so the use reads dead storage");
    }
    inform(finding.spelling, "take the borrow again after the change, from the object that holds the owner then, such "
                             "as a member or an Option, or change the owner after the last use of the borrow");
    inform(finding.spelling,
           "an object that keeps a borrow in a member counts as a holder of each borrow that it got.  So assign an "
           "empty value to the whole object, or use a new object, before it takes the next borrow and before the "
           "borrowed object ends");
    inform(finding.spelling, "a test of this refusal is a fixture that must not compile");
    inform(finding.spelling, "a run-time test of a stale borrow takes a route that the plugin does not see by design, "
                             "such as a number word");
}

void report_two_names(const Finding& finding) {
    error_at(finding.spelling, "this call gives one object to two parameters: %s", finding.entity.c_str());
    auto const lines = alias_lines.find(FindingKey{finding.spelling, finding.entity});
    if (lines != alias_lines.end()) {
        if (lines->second.has_object) {
            inform(finding.spelling, "the argument 0 is the object of the member function");
        }
        inform(lines->second.end, "with one object for the two, this line of the callee can give back the storage of a "
                                  "borrow that it took before");
        inform(lines->second.read,
               "the callee reads a borrow here after it can end the borrowed object under the other name");
        inform(finding.spelling, "give the callee two different objects.  Or change the callee: let it read the borrow "
                                 "before the line that ends the object, or take the borrow again after that line");
        inform(finding.spelling, "a test of this refusal is a fixture that must not compile");
        return;
    }
    inform(finding.spelling, "the object is linear or a unique borrow, so the callee can write or move it under one "
                             "name and then use it under the other name");
    inform(finding.spelling, "give the object once, or give the two parts that the callee needs");
    inform(finding.spelling, "a test of this refusal is a fixture that must not compile");
}

void report_sibling_borrow(const Finding& finding) {
    error_at(finding.spelling, "this store keeps a %s", finding.entity.c_str());
    auto const texts = sibling_texts.find(FindingKey{finding.spelling, finding.entity});
    if (texts != sibling_texts.end()) {
        inform(finding.spelling, "%s", texts->second.first.c_str());
        inform(finding.spelling, "%s", texts->second.second.c_str());
    }
    inform(finding.spelling, "a test of this refusal is a fixture that must not compile");
}

void register_live_borrows(const char* plugin_name) {
    register_callback(plugin_name, PLUGIN_PRE_GENERICIZE, on_pre_genericize, nullptr);
    register_callback(plugin_name, PLUGIN_FINISH_TYPE, on_finish_type, nullptr);
    register_callback(plugin_name, PLUGIN_GGC_MARKING, drop_freed_bodies, nullptr);
}

}  // namespace crucible_plugin
