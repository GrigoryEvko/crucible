// The family borrow route: how a borrow of one type reaches an object of another
// type.  live.cpp reads a call with these answers: the types alone tell which
// object of an argument a result can name, and which owners hold that object.
//
// Owners and ends
//     A class has an end when its destructor is not trivial.  An owner is a class
//     with an end: each pointer of it, and of its parts by value that have no end
//     of their own, names storage that it owns.  A borrow class of the base
//     (refers{}, refers_unique{} and refers_deep{} of foundation/Transfer.h) owns
//     nothing.  A class of the base that states owns_its_storage{} or
//     keeps_its_blocks{} of foundation/core/Owner.h keeps each block until its own
//     end, so it is one owner with no owner behind it.  When no code can move or assign such a class, a call through a reference
//     to it ends nothing.  Behind a pointer it ends with the owner of the pointer.  An
//     owner of the base owns the types of the arguments that its mark names, also when
//     it keeps its elements behind a pointer to void or their address as a number
//     (escape.cpp, the borrow).  A linear owner of a run outside of it, such as an
//     OwnedRegion, is an owner too, because it holds the right to write that run
//     (holds_write_right).
//
// Targets
//     The targets of a result are the types that its pointers name, also in the
//     fields and in the arguments of an owner, in each type argument of an owner of
//     its storage, and in the statement of a refers mark.  A pointer to void, to a
//     character or to std::byte can name each object, and char8_t is a typed
//     target.  The target of a class meets each target of its bases, in each
//     direction, as targets_meet_ of foundation/core/CaptureStore.h reads them.  A pointer of a class of the
//     base that states its storage (states_its_storage) names that storage, so a
//     target of one byte there is a typed target.  A pointer to void of such a
//     class, and of a class of the base that states names_data_bytes{}
//     (states_data_bytes), names no object of the program, so it is a typed target
//     void for escape.cpp and an erased target for the ids.  The targets of
//     escape.cpp read the same walk (borrow_targets): the type of each target,
//     whether a target names each object or each object that the code can write,
//     and whether a target of one byte can name the bytes of each object.  A block
//     of std::uint8_t or std::byte
//     can hold an object of each type, so it is on the route of a target that no
//     part of the argument names.  A pointer to a pointer names objects of the
//     pointer type, so the contents of an object hold each pointer in it and each
//     pointer that an owner keeps behind its own pointers.  A View of the void* of
//     a HeapArray reaches into the array, as a View of its int elements does.
//
// Numbers
//     A class that states owns_by_number{} of foundation/Transfer.h owns a resource
//     of the kernel by its number, and a class that states refers_by_number{}
//     refers to it.  No pointer names the resource, so the first type argument of
//     the class names it: it is a target of the borrow, a part of the contents of
//     the owner, and behind the owner.  A borrow class with no target, such as one
//     that holds a number and states no refers_by_number{}, is a finding of the
//     kind number-borrow of the rule view-escape, because no end can reach its loans.
//     The check reads the closed answer of the targets of each class that the
//     source defines with a borrow mark (live.cpp, the numbers), and of each class
//     whose targets a body asks for, as an instance of a template.
//
// Static texts
//     A class of the base that states refers_static{} of foundation/Transfer.h, such
//     as a StaticText, holds only pointers to static storage, and the header checks
//     each constructor and each part of it.  So its pointer to a character names no
//     object of the program: the class has no target and reaches nothing.
//
// Reach
//     A result reaches into an argument when a target is the argument, a part of
//     it or an object that it owns.  It reaches through the argument when a target
//     is only behind a borrow that the argument holds.  A copy of a borrow reaches
//     through it.  A result of the owner class of its argument is a new owner, so it
//     reaches only through the argument.
//
// Route
//     The route of a result into an argument holds each owner of the argument that
//     has a target behind it.  The end of such an owner ends the borrow, and a move
//     of it keeps the storage, so the borrow goes with it.  A target in the bytes
//     of the argument has no owner on its route.
//
// Blocks
//     A class that keeps its blocks (owns_its_storage{} or keeps_its_blocks{})
//     can keep an object of each type in a raw block.  Then it is on the route of each result, also when a part of the
//     argument has the type of a target.  A block is raw when a pointer of the owner
//     names bytes or void, and when a class behind a pointer holds an array of
//     bytes or of char or signed char.  A type argument of the owner is an element.  The bytes of an element
//     are no raw block, so a list of elements is on the route of its elements only.
//     An owner with no pointer keeps the address of its blocks as a number, so its
//     blocks are raw.  The state of such an owner is each part by value that holds its
//     pointers.  A result that names the state, such as a walk of a list, keeps a place
//     in the blocks, so the owner is on its route too.
//
// Slots of a list
//     A union of the base with the mark counted_slots{} of foundation/core/ByteMarks.h, such as
//     ListSlots, holds the elements of a list.  Beside them it has an array of bytes, which no code
//     reads and which only fills the union.  So that array is no raw block, and the walks leave it
//     out (only_fills_slots).  A View that leaves a list of Views by value, as take_last() gives it,
//     then names the run that it named before, and never the list.  The unit taken_borrows of the
//     control control-live-borrows pins this form.
//
// Answers
//     An answer is a set of TYPE_UID values, which no collection reuses.  The
//     family keeps an answer for the unit when the walk read each part of each
//     class.  A walk that meets an incomplete class counts an unread part, so the
//     body that asks waits for the end of the unit (the kept bodies of plugin.h).
//     A wide reading takes an incomplete class as one that can name, hold and own
//     each object, so each kind of reading has its own open answers (RouteReading).
//     When a part of the argument has the type of a target, a wide reading names that
//     part and no class behind a pointer that it cannot read.  But a class template
//     that the unit only names so far can hold the target too.  So the reading that
//     asks if a body must wait for the end of the unit guesses that it does
//     (make_route).  At the end the class is complete, and the narrow reading is exact.
//     A class that the unit never completes gives no such route (fail open).
//
//     An open answer holds the facts that it read and that can change before the
//     end of the unit: each incomplete class with its attributes, and the lazy
//     members of each class that is_fixed_class read.  The front end declares
//     such a member only when a lookup needs it, so a body can find a member that
//     a body before it did not.  The answer holds while each of its facts holds,
//     and each use of the answer checks them.  An owner whose answer of is_fixed
//     read such a member carries is_lazy, so a copy of the answer outside the
//     family, as the taken owners of live.cpp, waits for the end of the unit.  No class becomes complete and no
//     member is declared inside a reading, because no walk instantiates a
//     template or declares a member.  An answer with an unread part outside the
//     family, such as an open question of holds_borrow, holds only until
//     begin_route_reading().  The argument kept-check of plugin.cpp walks each
//     kept answer again at each use, and gives an error at a difference.
//
//     A collection can free a tree.  The tree of each fact and each typed target
//     of an answer is a part of the class of the key of its answer: a field, the
//     target of a pointer, a type argument, a type that a mark states or a main
//     variant, through complete classes, which no change reaches.  A use of an
//     answer gives a live class of the key, so the collections kept each tree that
//     this class reaches.  A collection frees the class of a key only when no tree
//     names it, and then no use gives that key again.
//
//     Each table is a std::unordered_map, whose nodes do not move when the table
//     grows, so a reference to an answer stays valid while other answers come.  The
//     answer of a key changes only when a fact that it read changes, and no fact
//     changes inside a reading.

#include "plugin.h"

namespace crucible_plugin {

namespace {

// The target of a pointer that can name each object, the content that can hold
// each object, and the storage of an owner behind a pointer to void.  No TYPE_UID
// has these values.
constexpr unsigned kErasedType = ~0U;
constexpr unsigned kRawBytes = ~0U - 1U;
constexpr unsigned kVoidStorage = ~0U - 2U;

// The reading in progress (the answers).
RouteReading reading_width = RouteReading::narrow;

// True in a wide reading and in a guessing one.
bool is_wide_reading() { return reading_width != RouteReading::narrow; }

// A fact that an open answer read and that can change before the end of the unit
// (the answers).
struct ReadFact {
    enum class Kind : std::uint8_t {
        incomplete,  // an incomplete class and its attributes
        lazy,  // the lazy members of a class that is_fixed_class read
    };

    Kind kind = Kind::incomplete;
    tree type = NULL_TREE;
    tree attributes = NULL_TREE;
    unsigned lazy_members = 0;
};

// The facts that the walk of one answer read, and the count of its unread parts
// that they explain.
struct ReadFacts {
    std::vector<ReadFact> facts;
    unsigned explained_parts = 0;
};

// The facts of the answer in progress, or null outside each answer.
ReadFacts* facts_in_progress = nullptr;

// The number of the reading in progress, which begin_route_reading() counts.
unsigned reading_number = 1;

// True in such a walk again, which reads no open answer and keeps no answer.
bool is_check_walk = false;

// The special members of the class TYPE that the front end did not declare and
// that is_fixed_class reads: one bit for each.
unsigned lazy_members_of(tree type) {
    return (CLASSTYPE_LAZY_MOVE_CTOR(type) ? 1U : 0U) | (CLASSTYPE_LAZY_MOVE_ASSIGN(type) ? 2U : 0U)
         | (CLASSTYPE_LAZY_COPY_ASSIGN(type) ? 4U : 0U);
}

// True while the fact FACT holds.  The tree compiles with
// -fannotations-on-definition-only (patch 0007 of utils/toolchain/gcc/patches/),
// so no declaration of an incomplete class adds a mark of the base.  A GNU
// attribute can change the list, so the compare stays.
bool holds_fact(const ReadFact& fact) {
    if (fact.kind == ReadFact::Kind::lazy) {
        return lazy_members_of(fact.type) == fact.lazy_members;
    }
    return !COMPLETE_TYPE_P(fact.type) && TYPE_ATTRIBUTES(fact.type) == fact.attributes;
}

// The walk in progress reads the incomplete class TYPE, an unread part.
void note_incomplete_class(tree type) {
    if (facts_in_progress != nullptr) {
        facts_in_progress->facts.push_back(ReadFact{ReadFact::Kind::incomplete, type, TYPE_ATTRIBUTES(type), 0});
        ++facts_in_progress->explained_parts;
    }
}

// The walk in progress reads the lazy members of the class TYPE.
void note_lazy_members(tree type) {
    if (facts_in_progress != nullptr) {
        facts_in_progress->facts.push_back(ReadFact{ReadFact::Kind::lazy, type, NULL_TREE, lazy_members_of(type)});
    }
}

// Sorts FACTS by the TYPE_UID of their classes, and drops each copy.  Complexity:
// O(n log n) in the facts of one answer, which are some.
void sort_facts(std::vector<ReadFact>& facts) {
    auto const before = [](const ReadFact& one, const ReadFact& other) {
        return TYPE_UID(one.type) < TYPE_UID(other.type)
            || (TYPE_UID(one.type) == TYPE_UID(other.type) && one.kind < other.kind);
    };
    auto const same = [](const ReadFact& one, const ReadFact& other) {
        return one.type == other.type && one.kind == other.kind;
    };
    std::sort(facts.begin(), facts.end(), before);
    facts.erase(std::unique(facts.begin(), facts.end(), same), facts.end());
}

void add_id(TypeSet& set, unsigned id) {
    auto const place = std::lower_bound(set.begin(), set.end(), id);
    if (place == set.end() || *place != id) {
        set.insert(place, id);
    }
}

bool has_id(const TypeSet& set, unsigned id) { return std::binary_search(set.begin(), set.end(), id); }

// True when an answer and the answer of a walk again are the same (the argument
// kept-check).  An owner compares the sets that it names.
bool is_same_answer(bool one, bool other) { return one == other; }

bool is_same_answer(const TypeSet& one, const TypeSet& other) { return one == other; }

bool is_same_answer(const TargetSet& one, const TargetSet& other) {
    return one.ids == other.ids && one.typed == other.typed && one.names_each == other.names_each
        && one.names_each_writable == other.names_each_writable && one.names_raw_bytes == other.names_raw_bytes
        && one.names_characters == other.names_characters && one.names_only_unread == other.names_only_unread;
}

bool is_same_answer(const BorrowRoute& one, const BorrowRoute& other) {
    return one.reach == other.reach && one.is_erased == other.is_erased && one.route == other.route
        && one.direct == other.direct && one.targets == other.targets;
}

bool is_same_answer(const std::vector<OwnerClass>& one, const std::vector<OwnerClass>& other) {
    auto const is_same_owner = [](const OwnerClass& first, const OwnerClass& second) {
        bool const has_same_state =
            first.state == nullptr ? second.state == nullptr : second.state != nullptr && *first.state == *second.state;
        return first.id == second.id && *first.behind == *second.behind && *first.own_behind == *second.own_behind
            && has_same_state && first.has_raw_blocks == second.has_raw_blocks && first.is_fixed == second.is_fixed
            && first.is_lazy == second.is_lazy && first.is_right == second.is_right;
    };
    return std::equal(one.begin(), one.end(), other.begin(), other.end(), is_same_owner);
}

// The answers of one question for each type or each pair of types.
template <typename Answer>
class RouteAnswers {
public:
    // NAME is the name of the question in the error of the argument kept-check.
    explicit RouteAnswers(const char* name) : name_(name) {}

    // The answer for KEY, which MAKE gives one time, and again after a change of
    // a fact that it read.  A reference to an answer lives until the next
    // begin_route_reading().
    template <typename Make>
    const Answer& get(std::uint64_t key, Make make) {
        auto found = closed_.find(key);
        if (found != closed_.end()) {
            return found->second;
        }
        if (is_check_walk) {
            return walk_for_check(make);
        }
        auto& open = open_[static_cast<std::size_t>(reading_width)];
        auto kept = open.find(key);
        if (kept != open.end() && holds(kept->second)) {
            if (checks_kept_answers) {
                check_again(kept->second, make);
            }
            give_to_answer_in_progress(kept->second);
            return kept->second.answer;
        }
        unsigned const unread = unread_parts;
        ReadFacts read;
        ReadFacts* const outer = std::exchange(facts_in_progress, &read);
        Answer answer = make();
        facts_in_progress = outer;
        unsigned const parts = unread_parts - unread;
        if (parts == 0 && read.facts.empty()) {
            return closed_.emplace(key, std::move(answer)).first->second;
        }
        sort_facts(read.facts);
        if (outer != nullptr) {
            outer->facts.insert(outer->facts.end(), read.facts.begin(), read.facts.end());
            outer->explained_parts += read.explained_parts;
        }
        OpenAnswer made{std::move(answer), std::move(read.facts), parts == read.explained_parts ? 0U : reading_number,
                        parts != 0};
        return open.insert_or_assign(key, std::move(made)).first->second.answer;
    }

private:
    // An answer that holds while each fact that it read holds.  An answer with an
    // unread part that no fact explains holds only for its reading.
    struct OpenAnswer {
        Answer answer;
        std::vector<ReadFact> facts;
        unsigned reading = 0;  // the reading of an answer that holds only for it, or 0
        bool has_unread_part = false;
    };

    static bool holds(const OpenAnswer& open) {
        if (open.reading != 0) {
            return open.reading == reading_number;
        }
        return std::all_of(open.facts.begin(), open.facts.end(), holds_fact);
    }

    // Gives the unread part and the facts of OPEN to the answer in progress, as
    // its walk gave them to OPEN.
    static void give_to_answer_in_progress(const OpenAnswer& open) {
        unread_parts += open.has_unread_part ? 1U : 0U;
        if (facts_in_progress != nullptr) {
            facts_in_progress->facts.insert(facts_in_progress->facts.end(), open.facts.begin(), open.facts.end());
            facts_in_progress->explained_parts += open.has_unread_part && open.reading == 0 ? 1U : 0U;
        }
    }

    // The answer of MAKE in a walk again.  It lives until the next reading.
    template <typename Make>
    const Answer& walk_for_check(Make make) {
        if (checked_reading_ != reading_number) {
            checked_.clear();
            checked_reading_ = reading_number;
        }
        Answer answer = make();
        std::size_t const place = checked_.size();
        return checked_.emplace(place, std::move(answer)).first->second;
    }

    // Walks the answer of OPEN again, as a new reading does, and gives an error
    // when the new answer differs (the argument kept-check).
    template <typename Make>
    void check_again(const OpenAnswer& open, Make make) {
        if (open.reading != 0) {
            return;
        }
        unsigned const unread = unread_parts;
        ReadFacts read;
        ReadFacts* const outer = std::exchange(facts_in_progress, &read);
        bool const was_check_walk = std::exchange(is_check_walk, true);
        Answer const again = make();
        is_check_walk = was_check_walk;
        facts_in_progress = outer;
        bool const is_open_again = unread_parts != unread || !read.facts.empty();
        unread_parts = unread;
        if (!is_open_again || !is_same_answer(again, open.answer)) {
            error("quarantine: the kept answer %qs of route.cpp differs from a new walk of its key; a fact that the "
                  "answer read changed, and the answer does not log it (the answers of route.cpp)",
                  name_);
        }
    }

    const char* name_;
    std::unordered_map<std::uint64_t, Answer> closed_;
    // The open answers of each kind of reading, in the order of RouteReading.
    std::unordered_map<std::uint64_t, OpenAnswer> open_[3];
    // The answers of the walks again of one reading, and its number.
    std::map<std::size_t, Answer> checked_;
    unsigned checked_reading_ = 0;
};

RouteAnswers<TargetSet> target_answers{"targets"};
RouteAnswers<TypeSet> owned_content_answers{"owned contents"};
RouteAnswers<TypeSet> content_answers{"contents"};
RouteAnswers<TypeSet> behind_answers{"types behind"};
RouteAnswers<TypeSet> own_behind_answers{"types behind itself"};
RouteAnswers<TypeSet> part_answers{"ended parts"};
RouteAnswers<TypeSet> cell_answers{"ended cells"};
RouteAnswers<TypeSet> inline_answers{"inline types"};
// One table for each reading of the runs outside and of the parts of a borrow.
RouteAnswers<TypeSet> held_answers[] = {
    RouteAnswers<TypeSet>{"held types"}, RouteAnswers<TypeSet>{"held types with no part of a borrow"},
    RouteAnswers<TypeSet>{"held types with no run outside"},
    RouteAnswers<TypeSet>{"held types with no run outside and no part of a borrow"}};
RouteAnswers<std::vector<OwnerClass>> owner_answers{"owners"};
RouteAnswers<BorrowRoute> route_answers{"borrow route"};
RouteAnswers<bool> keeps_answers{"keeps its blocks"};
RouteAnswers<bool> raw_block_answers{"raw blocks"};
RouteAnswers<TypeSet> state_answers{"state"};

std::uint64_t pair_key(tree first, tree second) {
    return (static_cast<std::uint64_t>(TYPE_UID(first)) << 32) | TYPE_UID(second);
}

// The classes that one walk visited, with two properties of the visit.
class Visits {
public:
    bool enter(tree type, bool first = false, bool second = false) {
        unsigned const properties = (first ? 1U : 0U) | (second ? 2U : 0U);
        return seen_.insert((static_cast<std::uint64_t>(TYPE_UID(type)) << 2) | properties).second;
    }

private:
    std::unordered_set<std::uint64_t> seen_;
};

// The class of TYPE when a walk can read its members.  An incomplete class is a
// part that the walk cannot read.  A wide reading adds the erased type and the raw
// bytes to SET for it.
tree readable_class(tree type, TypeSet* set = nullptr) {
    if (type == NULL_TREE || !RECORD_OR_UNION_TYPE_P(type)) {
        return NULL_TREE;
    }
    if (!COMPLETE_TYPE_P(type)) {
        ++unread_parts;
        note_incomplete_class(type);
        if (is_wide_reading() && set != nullptr) {
            add_id(*set, kErasedType);
            add_id(*set, kRawBytes);
        }
        return NULL_TREE;
    }
    return type;
}

// True for std::byte: an enumeration with the name byte at the scope of std.
// An enumeration of the tree with the name byte is no such type.
bool is_byte_enumeration(tree type) {
    return TREE_CODE(type) == ENUMERAL_TYPE && TYPE_NAME(type) != NULL_TREE && DECL_P(TYPE_NAME(type))
        && DECL_NAME(TYPE_NAME(type)) != NULL_TREE
        && std::strcmp(IDENTIFIER_POINTER(DECL_NAME(TYPE_NAME(type))), "byte") == 0 && is_std_scope(TYPE_NAME(type));
}

// True for void, an integer type of one byte and std::byte: char, signed char
// and unsigned char can name the bytes of each object.  char8_t has no such
// licence in C++, so it is a typed target, as is_erased_target_ of
// foundation/core/CaptureStore.h reads it.
bool is_erased_type(tree type) {
    bool const is_one_byte_integer = TREE_CODE(type) == INTEGER_TYPE && TYPE_PRECISION(type) == BITS_PER_UNIT
                                  && TYPE_MAIN_VARIANT(type) != char8_type_node;
    return VOID_TYPE_P(type) || is_one_byte_integer || is_byte_enumeration(type);
}

// True for a class whose values own the storage that its pointers name, or the right to
// write it.
bool is_owner_class(tree type) {
    return CLASS_TYPE_P(type) && (TYPE_HAS_NONTRIVIAL_DESTRUCTOR(type) || holds_write_right(type));
}

// Calls VISIT with each type argument that the values of the owner TYPE of the
// base hold (escape.cpp, the borrow).  Returns false for a class that is no such
// owner.
template <typename Visit>
bool visit_owner_arguments(tree type, Visit visit) {
    OwnedPositions const owned = CLASS_TYPE_P(type) ? held_owner_arguments(type) : OwnedPositions{};
    if (!owned.is_stated) {
        return false;
    }
    visit_owned_arguments(type, owned, visit);
    return true;
}

// True when the array of bytes FIELD of the union TYPE only fills the slots of the elements beside it
// (the slots of a list).  A union of byte elements has no such field here, because its elements are
// bytes too.
bool only_fills_slots(tree type, tree field) {
    static tree const mark = get_identifier("counted_slots");
    static tree const core = get_identifier("core");
    if (TREE_CODE(type) != UNION_TYPE || TREE_CODE(TREE_TYPE(field)) != ARRAY_TYPE
        || !is_raw_byte(TYPE_MAIN_VARIANT(TREE_TYPE(TREE_TYPE(field)))) || !is_of_base_namespace(type)
        || !carries_base_annotation(TYPE_ATTRIBUTES(type), mark, core)) {
        return false;
    }
    tree elements = NULL_TREE;
    visit_type_arguments(type, [&](tree argument) { elements = elements != NULL_TREE ? elements : argument; });
    tree const element = element_class(elements);
    return element != NULL_TREE && !is_erased_type(element);
}

template <typename Visit>
void visit_fields(tree type, Visit visit) {
    for (tree field = TYPE_FIELDS(type); field != NULL_TREE; field = DECL_CHAIN(field)) {
        if (TREE_CODE(field) == FIELD_DECL && !only_fills_slots(type, field)) {
            visit(field);
        }
    }
}

// The resource of a class that owns or borrows a resource by its number: its
// first type argument, or null for each other class (the numbers).
tree number_resource(tree type) {
    if (!is_number_owner_class(type) && !is_number_borrow_class(type)) {
        return NULL_TREE;
    }
    tree first = NULL_TREE;
    visit_type_arguments(type, [&](tree argument) {
        if (first == NULL_TREE) {
            first = TYPE_MAIN_VARIANT(argument);
        }
    });
    return first;
}

// Adds the resource of TYPE to SET when TYPE owns it by its number, or, with
// IS_BORROW_TOO, when TYPE borrows it by its number.
void add_number_resource(tree type, TypeSet& set, bool is_borrow_too) {
    tree const resource = number_resource(type);
    if (resource != NULL_TREE && (is_borrow_too || is_number_owner_class(type))) {
        add_id(set, TYPE_UID(resource));
    }
}

// The type TYPE with no array.
tree without_array(tree type) {
    while (type != NULL_TREE && TREE_CODE(type) == ARRAY_TYPE) {
        type = TREE_TYPE(type);
    }
    return type;
}

// Adds the type TARGET to the typed targets of SET, in the order of TYPE_UID.
void add_typed(TargetSet& set, tree target) {
    auto const before = [](tree one, unsigned id) { return TYPE_UID(one) < id; };
    unsigned const id = TYPE_UID(target);
    auto const place = std::lower_bound(set.typed.begin(), set.typed.end(), id, before);
    if (place == set.typed.end() || TYPE_UID(*place) != id) {
        set.typed.insert(place, target);
    }
}

// How a pointer reads a target of void or of one byte: as each object, as the
// storage of the class that holds the pointer and that states its storage
// (states_its_storage), or as the data bytes of the class that holds the pointer
// and that states names_data_bytes{} (states_data_bytes).
enum class ByteTarget : std::uint8_t {
    each_object,
    own_storage,
    data_bytes,
};

// Adds the TYPE_UID of each base of the class TYPE, at each depth, to SET.  A
// borrow of a class can name the part of a base in it, and a cast down gives a
// borrow of the class from a borrow of a base, so the targets of a class and of
// its bases meet, as targets_meet_ of foundation/core/CaptureStore.h reads them.
// An incomplete class adds no base.  It counts no unread part either: a
// target of an incomplete class is common, and an open answer would keep each
// body that reads it waiting for the end of the unit, where an error of the
// unit stops the judgment.  So a borrow of a class that the unit completes
// after an answer was kept meets no base of it until the end of the unit.
// Complexity: linear in the bases of the class.
void add_base_ids(tree type, TypeSet& set) {
    if (!CLASS_TYPE_P(type) || !COMPLETE_TYPE_P(type)) {
        return;
    }
    tree const binfo = TYPE_BINFO(type);
    for (unsigned index = 0; binfo != NULL_TREE && index < BINFO_N_BASE_BINFOS(binfo); ++index) {
        tree const base = TYPE_MAIN_VARIANT(BINFO_TYPE(BINFO_BASE_BINFO(binfo, index)));
        if (!has_id(set, TYPE_UID(base))) {
            add_id(set, TYPE_UID(base));
            add_base_ids(base, set);
        }
    }
}

// Adds the target of a pointer to SET.  POINTEE is the type of the object of the
// pointer with its qualifiers.  A pointer to const void names each object.  A
// pointer to void with no const names each object that the code can write
// (names_each_writable), because no cast of the tree gives such a pointer from a
// const object, and an erased address takes no const object.  A pointer to void
// of a class that states its storage or its data bytes names no object of the
// program, so it is a typed target void, as a View of void would be.  A pointer
// to a type of one byte names the bytes of each object, and an erased target to
// each reader of the ids, but a pointer of a class that states its storage names
// that storage.
void add_target(tree pointee, TargetSet& set, ByteTarget bytes) {
    tree const target = element_class(pointee);
    if (target == NULL_TREE) {
        return;
    }
    if (VOID_TYPE_P(target)) {
        add_id(set.ids, kErasedType);
        if (bytes != ByteTarget::each_object) {
            add_typed(set, target);
        } else if (TYPE_READONLY(pointee)) {
            set.names_each = true;
        } else {
            set.names_each_writable = true;
        }
        return;
    }
    if (!is_one_byte_type(target) || bytes == ByteTarget::own_storage) {
        add_id(set.ids, TYPE_UID(target));
        add_base_ids(target, set.ids);
        add_typed(set, target);
        return;
    }
    add_id(set.ids, kErasedType);
    add_typed(set, target);
    if (is_raw_byte(target)) {
        set.names_raw_bytes = true;
    } else {
        set.names_characters = true;
    }
}

// Adds the targets of TYPE to SET: the target of a pointer, the target that the
// statement of a refers mark names, the targets of the arguments of an owner of
// the base and of the standard library, of each type argument of an owner of its
// storage, and of each field of each other class.  A class that a wide reading
// cannot read and a part behind the bound of the walk name each object, as a
// pointer to void does (fail closed).  Complexity: linear in the classes and the
// fields that the walk reads, one time for each class and each reading of bytes.
void add_targets(tree type, TargetSet& set, Visits& visits, int depth, ByteTarget bytes) {
    if (depth > kTypeDepth) {
        add_id(set.ids, kErasedType);
        set.names_each = true;
        return;
    }
    if (is_indirect_type(type)) {
        add_target(TREE_TYPE(type), set, bytes);
        return;
    }
    tree const object = element_class(type);
    if (is_wide_reading() && object != NULL_TREE && RECORD_OR_UNION_TYPE_P(object) && !COMPLETE_TYPE_P(object)) {
        set.names_only_unread = true;  // targets_of() gives the two answers of such a class
    }
    type = readable_class(object, &set.ids);
    if (type == NULL_TREE || !visits.enter(type, bytes == ByteTarget::own_storage) || names_static_storage(type)) {
        return;
    }
    if (is_number_borrow_class(type)) {
        add_number_resource(type, set.ids, true);
        tree const resource = number_resource(type);
        if (resource != NULL_TREE) {
            add_typed(set, resource);
        }
    }
    // The statement of a refers mark names a target too, but only for the readers
    // of the typed targets: the ids hold the targets that a pointer names, so a
    // borrow class whose pointers name nothing stays the kind number-borrow.
    tree const stated = is_borrow_class(type) ? borrow_target(type) : NULL_TREE;
    if (stated != NULL_TREE) {
        TargetSet named;
        add_target(stated, named, bytes);
        for (tree each : named.typed) {
            add_typed(set, each);
        }
        set.names_each = set.names_each || named.names_each;
        set.names_each_writable = set.names_each_writable || named.names_each_writable;
        set.names_raw_bytes = set.names_raw_bytes || named.names_raw_bytes;
        set.names_characters = set.names_characters || named.names_characters;
    }
    auto add = [&](tree argument) { add_targets(argument, set, visits, depth + 1, ByteTarget::each_object); };
    // The pointers of an owner of its storage name its own blocks, and its
    // elements can hold a borrow, as a SegmentList of Views does.
    if (is_storage_owner(type)) {
        visit_type_arguments(type, add);
        return;
    }
    if (visit_owner_arguments(type, add)) {
        return;
    }
    // An owner of the standard library, such as a std::vector, owns the storage
    // that its pointers name.  A class of the scope of std or of a namespace
    // inside it is such an owner.
    if (is_owner_class(type) && TYPE_MAIN_DECL(type) != NULL_TREE && is_std_scope(TYPE_MAIN_DECL(type))) {
        visit_type_arguments(type, add);
        return;
    }
    ByteTarget const member_bytes = states_its_storage(type) ? ByteTarget::own_storage : ByteTarget::each_object;
    // The statement names_data_bytes speaks for a member that is a pointer, and for
    // no array of pointers and no member class, as the walk of an erased object of
    // foundation/core/Frame.h reads it.
    bool const states_data = member_bytes == ByteTarget::each_object && states_data_bytes(type);
    visit_fields(type, [&](tree field) {
        tree const field_type = TREE_TYPE(field);
        bool const is_data_pointer = states_data && TREE_CODE(field_type) == POINTER_TYPE;
        ByteTarget const field_bytes = is_data_pointer ? ByteTarget::data_bytes : member_bytes;
        add_targets(without_array(field_type), set, visits, depth + 1, field_bytes);
    });
}

// A borrow class with no target names no object, so the rule cannot end its
// loans.  A class that refers to a resource by a number states it with
// refers_by_number{}, and each other such class is a finding of the kind
// number-borrow (the numbers).
void add_number_borrow(tree type) {
    tree const decl = TYPE_MAIN_DECL(type);
    Place place = place_of(decl != NULL_TREE ? DECL_SOURCE_LOCATION(decl) : UNKNOWN_LOCATION, Scope::quarantine);
    if (place.file != nullptr) {
        add_finding(Kind::number_borrow, nullptr, place, type_text(type));
    }
}

// The targets of TYPE.  A closed answer is the same in each reading, so its
// finding of the kind number-borrow goes to the unit through check_or_wait, also
// when the reading that asks first waits or is wide (the numbers).
const TargetSet& targets_of(tree type) {
    return target_answers.get(TYPE_UID(type), [type] {
        TargetSet set;
        Visits visits;
        unsigned const unread = unread_parts;
        add_targets(type, set, visits, 0, ByteTarget::each_object);
        // A class that a wide reading cannot read names each object.
        bool const has_read_target = set.names_each || set.names_each_writable || set.names_raw_bytes
                                  || set.names_characters || !set.typed.empty();
        set.names_each = set.names_each || set.names_only_unread;
        set.names_only_unread = set.names_only_unread && !has_read_target;
        tree const object = element_class(type);
        // A walk again gives no finding: the first walk of the answer gave it.
        if (unread_parts == unread && !is_check_walk && set.ids.empty() && object != NULL_TREE && CLASS_TYPE_P(object)
            && is_borrow_class(object)) {
            check_or_wait(CheckSubject{object, NULL_TREE}, [object] { add_number_borrow(object); });
        }
        return set;
    });
}

// Adds each type that an object of TYPE holds or can reach to SET.  With IS_OWNED,
// the walk goes only through the pointers of owners.  IS_IN_OWNER tells that an
// owner holds the object, so its pointers are of that owner.
void add_contents(tree type, TypeSet& set, Visits& visits, bool is_owned, bool is_in_owner) {
    if (type == NULL_TREE) {
        return;
    }
    if (is_indirect_type(type)) {
        // A pointer is an object too, so a borrow of a run of pointers, such as a
        // View of void*, names the pointers that the object holds (the targets).
        if (TREE_CODE(type) == POINTER_TYPE) {
            add_id(set, TYPE_UID(TYPE_MAIN_VARIANT(type)));
        }
        if (!is_owned || is_in_owner) {
            add_contents(TREE_TYPE(type), set, visits, is_owned, false);
        }
        return;
    }
    type = element_class(type);
    if (type == NULL_TREE) {
        return;
    }
    if (is_erased_type(type)) {
        add_id(set, kErasedType);
        if (is_raw_byte(type)) {
            add_id(set, kRawBytes);
        }
        return;
    }
    add_id(set, TYPE_UID(type));
    // An owner by a number holds its resource, and a borrow by a number reaches it.
    add_number_resource(type, set, !is_owned);
    if (readable_class(type, &set) == NULL_TREE || !visits.enter(type, is_in_owner)
        || (is_owned && is_borrow_class(type)) || names_static_storage(type)) {
        return;
    }
    // A unique handle, such as a ViewMut, has no copy and a move, and it lends its
    // target as its own.  An atomic cell has no move, and a load of it copies a
    // pointer.
    bool const is_handle =
        CLASS_TYPE_P(type) && !trivially_copyable_p(type) && classtype_has_move_assign_or_move_ctor_p(type, true);
    bool const is_owner = is_in_owner || is_owner_class(type) || is_handle;
    visit_fields(type,
                 [&](tree field) { add_contents(without_array(TREE_TYPE(field)), set, visits, is_owned, is_owner); });
    // An owner of the base holds an object of each type argument that its mark
    // names, also when no member names the object by its type, as an owner that
    // keeps the address of its element as a number does (escape.cpp, the borrow).
    visit_owner_arguments(type, [&](tree argument) { add_contents(argument, set, visits, is_owned, true); });
}

const TypeSet& owned_contents_of(tree type) {
    return owned_content_answers.get(TYPE_UID(type), [type] {
        TypeSet set;
        Visits visits;
        add_contents(type, set, visits, true, false);
        return set;
    });
}

const TypeSet& contents_of(tree type) {
    return content_answers.get(TYPE_UID(type), [type] {
        TypeSet set;
        Visits visits;
        add_contents(type, set, visits, false, true);
        return set;
    });
}

// Adds each type that is behind a pointer of the owner TYPE or of a part of it to
// SET.  IS_IN_OWNER tells that an owner holds the object.  With IS_OWN, the walk reads
// no part by value that is an owner itself.
void add_behind(tree type, TypeSet& set, Visits& visits, bool is_in_owner, bool is_own) {
    type = readable_class(element_class(type), &set);
    if (type == NULL_TREE || is_borrow_class(type)) {
        return;
    }
    bool const is_owner = is_in_owner || is_owner_class(type);
    if (!visits.enter(type, is_owner)) {
        return;
    }
    // The number of an owner by a number names its resource, as an owned pointer does.
    add_number_resource(type, set, false);
    visit_fields(type, [&](tree field) {
        tree held = without_array(TREE_TYPE(field));
        if (!is_indirect_type(held)) {
            if (!is_own || !is_owner_class(element_class(held))) {
                add_behind(held, set, visits, is_owner, is_own);
            }
            return;
        }
        if (is_owner) {
            Visits behind;
            add_contents(TREE_TYPE(held), set, behind, true, true);
            if (VOID_TYPE_P(TREE_TYPE(held))) {
                add_id(set, kVoidStorage);
            }
        }
    });
}

// The types behind the owner TYPE.  An owner of the base with storage behind a
// pointer to void has the types of its arguments behind it.
const TypeSet& types_behind(tree type) {
    return behind_answers.get(TYPE_UID(type), [type] {
        TypeSet set;
        Visits visits;
        add_behind(type, set, visits, false, false);
        if (has_id(set, kVoidStorage)) {
            visit_owner_arguments(type, [&](tree argument) {
                Visits behind;
                add_contents(argument, set, behind, true, true);
            });
        }
        return set;
    });
}

// The types behind the pointers of the owner TYPE that no owner inside it has.  An
// owner of the base with storage behind a pointer to void keeps its elements itself.
const TypeSet& types_behind_itself(tree type) {
    return own_behind_answers.get(TYPE_UID(type), [type] {
        TypeSet set;
        Visits visits;
        add_behind(type, set, visits, false, true);
        if (has_id(set, kVoidStorage)) {
            add_types(set, types_behind(type));
        }
        return set;
    });
}

// What the pointers of an owner name (the blocks).
struct Blocks {
    bool have_pointer = false;
    bool are_raw = false;
};

void read_blocks(tree type, const TypeSet& elements, Blocks& blocks, Visits& visits);

// Reads the objects that the POINTER of an owner names.
void read_pointee(tree pointer, const TypeSet& elements, Blocks& blocks, Visits& visits) {
    tree const named = TYPE_MAIN_VARIANT(TREE_TYPE(pointer));
    if (FUNC_OR_METHOD_TYPE_P(named)) {
        return;
    }
    blocks.have_pointer = true;
    if (is_indirect_type(named)) {
        read_pointee(named, elements, blocks, visits);
    } else if (is_erased_type(element_class(named))) {
        blocks.are_raw = true;
    } else {
        read_blocks(named, elements, blocks, visits);
    }
}

// Reads the pointers and the arrays of bytes of TYPE, but not the content of an
// element.
void read_blocks(tree type, const TypeSet& elements, Blocks& blocks, Visits& visits) {
    tree const object = element_class(type);
    if (object == NULL_TREE || has_id(elements, TYPE_UID(object))) {
        return;
    }
    // An array of char or of signed char is storage too: C++ lets only unsigned
    // char and std::byte provide storage, but a placement new into an array of
    // char is a common idiom, and is_byte_storage_ of
    // foundation/core/TypeParts.h reads the four types as storage.
    bool const is_storage_byte = is_raw_byte(object) || object == char_type_node || object == signed_char_type_node;
    if (is_storage_byte) {
        blocks.are_raw = blocks.are_raw || TREE_CODE(type) == ARRAY_TYPE;
        return;
    }
    if (!RECORD_OR_UNION_TYPE_P(object)) {
        return;
    }
    if (readable_class(object) == NULL_TREE) {
        blocks.are_raw = true;
        return;
    }
    if (!visits.enter(object)) {
        return;
    }
    visit_fields(object, [&](tree field) {
        tree held = without_array(TREE_TYPE(field));
        if (is_indirect_type(held)) {
            read_pointee(held, elements, blocks, visits);
        } else {
            read_blocks(TREE_TYPE(field), elements, blocks, visits);
        }
    });
}

// True when a block of the owner TYPE can hold an object of each type (the blocks).
// The walk is linear in the count of the fields.
bool has_raw_blocks(tree type) {
    return raw_block_answers.get(TYPE_UID(type), [type] {
        TypeSet elements;
        visit_type_arguments(type, [&](tree argument) {
            tree element = element_class(argument);
            if (element != NULL_TREE) {
                add_id(elements, TYPE_UID(element));
            }
        });
        Blocks blocks;
        Visits visits;
        read_blocks(type, elements, blocks, visits);
        return blocks.are_raw || !blocks.have_pointer;
    });
}

// True when an object of TYPE holds a pointer in its bytes.
bool holds_pointer(tree type, Visits& visits) {
    type = without_array(type);
    if (is_indirect_type(type)) {
        return true;
    }
    type = readable_class(element_class(type));
    if (type == NULL_TREE || !visits.enter(type)) {
        return false;
    }
    bool is_held = false;
    visit_fields(type, [&](tree field) { is_held = is_held || holds_pointer(TREE_TYPE(field), visits); });
    return is_held;
}

// Adds each class part by value of TYPE that holds a pointer to SET.
void add_state(tree type, TypeSet& set, Visits& visits) {
    visit_fields(type, [&](tree field) {
        tree part = readable_class(element_class(TREE_TYPE(field)));
        Visits pointers;
        if (part != NULL_TREE && visits.enter(part) && holds_pointer(part, pointers)) {
            add_id(set, TYPE_UID(part));
            add_state(part, set, visits);
        }
    });
}

// The parts by value of the owner TYPE that hold its pointers (the blocks).  The walk
// is quadratic in the depth of the parts.
const TypeSet& state_of(tree type) {
    return state_answers.get(TYPE_UID(type), [type] {
        TypeSet set;
        Visits visits;
        add_state(type, set, visits);
        return set;
    });
}

// True when no code can take the value of an object of TYPE away: the class has no
// move constructor and no assignment that a caller can use.
bool is_fixed_class(tree type) {
    // A member that the front end did not declare can be one, and the walk declares
    // none.  A subsequent body can find the member declared, so the answer that
    // asks holds while the member stays lazy (the answers).
    if (lazy_members_of(type) != 0) {
        note_lazy_members(type);
        return false;
    }
    if (classtype_has_non_deleted_move_ctor(type)) {
        return false;
    }
    for (ovl_iterator each(get_class_binding_direct(type, assign_op_identifier)); each; ++each) {
        if (!DECL_DELETED_FN(STRIP_TEMPLATE(*each))) {
            return false;
        }
    }
    return true;
}

// Adds each owner that an object of TYPE is or owns to OWNERS.  IS_BEHIND tells that
// the object is behind a pointer, so the end of the owner of the pointer ends it, also
// when no code can move it.
void add_owners(tree type, std::vector<OwnerClass>& owners, Visits& visits, bool is_in_owner, bool is_behind) {
    tree const object = element_class(type);
    type = readable_class(object);
    // In a wide reading an incomplete class is an owner of each object.
    if (type == NULL_TREE && is_wide_reading() && object != NULL_TREE && RECORD_OR_UNION_TYPE_P(object)) {
        static const TypeSet each_object{kRawBytes, kErasedType};
        owners.push_back(OwnerClass{TYPE_UID(object), &each_object, &each_object, nullptr, false, false, false, false});
    }
    if (type == NULL_TREE || is_borrow_class(type)) {
        return;
    }
    bool const is_owner = is_owner_class(type);
    bool const owns_pointers = is_in_owner || is_owner;
    if (!visits.enter(type, owns_pointers, is_behind)) {
        return;
    }
    if (is_owner) {
        unsigned const id = TYPE_UID(type);
        bool const keeps_blocks = keeps_its_blocks(type);
        bool const is_fixed = keeps_blocks && !is_behind && is_fixed_class(type);
        bool const is_lazy = keeps_blocks && !is_behind && lazy_members_of(type) != 0;
        auto const known =
            std::find_if(owners.begin(), owners.end(), [id](const OwnerClass& owner) { return owner.id == id; });
        if (known == owners.end()) {
            owners.push_back(OwnerClass{id, &types_behind(type), &types_behind_itself(type),
                                        keeps_blocks ? &state_of(type) : nullptr, keeps_blocks && has_raw_blocks(type),
                                        is_fixed, is_lazy, holds_write_right(type)});
        } else {
            known->is_fixed = known->is_fixed && is_fixed;
            known->is_lazy = known->is_lazy || is_lazy;
        }
        if (keeps_blocks) {
            return;
        }
    }
    visit_fields(type, [&](tree field) {
        tree held = without_array(TREE_TYPE(field));
        if (!is_indirect_type(held)) {
            add_owners(held, owners, visits, owns_pointers, is_behind);
        } else if (owns_pointers) {
            add_owners(TREE_TYPE(held), owners, visits, false, true);
        }
    });
    if (is_owner && has_id(types_behind(type), kVoidStorage)) {
        visit_owner_arguments(type, [&](tree argument) { add_owners(argument, owners, visits, false, true); });
    }
}

const std::vector<OwnerClass>& owners_of(tree type) {
    return owner_answers.get(TYPE_UID(type), [type] {
        std::vector<OwnerClass> owners;
        Visits visits;
        add_owners(type, owners, visits, false, false);
        return owners;
    });
}

// Adds the classes with an end that the pointers of TYPE name to SET.
void add_ended_targets(tree type, TypeSet& set, Visits& visits) {
    if (is_indirect_type(type)) {
        tree target = element_class(TREE_TYPE(type));
        if (target != NULL_TREE && CLASS_TYPE_P(target)) {
            bool const is_readable = readable_class(target) != NULL_TREE;
            if (is_readable ? is_owner_class(target) : is_wide_reading()) {
                add_id(set, TYPE_UID(target));
            }
        }
        return;
    }
    type = readable_class(element_class(type));
    if (type == NULL_TREE || !visits.enter(type)) {
        return;
    }
    visit_fields(type, [&](tree field) { add_ended_targets(without_array(TREE_TYPE(field)), set, visits); });
}

// Adds TYPE and each part of it by value that has an end to SET.  A class with no destructor can
// still hold the right to write a run, which ends with no code (is_owner_class).
void add_parts(tree type, TypeSet& set, Visits& visits) {
    type = element_class(type);
    if (type == NULL_TREE || !CLASS_TYPE_P(type) || readable_class(type) == NULL_TREE || !visits.enter(type)) {
        return;
    }
    if (is_owner_class(type)) {
        add_id(set, TYPE_UID(type));
    }
    visit_fields(type, [&](tree field) { add_parts(TREE_TYPE(field), set, visits); });
}

// Adds TIMES to the count of TYPE and of each part of it by value that has an end.  Complexity: linear
// in the parts that hold an end.
void add_part_counts(tree type, std::uint64_t times, std::map<unsigned, std::uint64_t>& counts) {
    constexpr std::uint64_t kArrayLength = 1000;
    if (ended_parts(type).empty()) {
        return;
    }
    times *= TREE_CODE(type) == ARRAY_TYPE ? kArrayLength : 1;
    type = element_class(type);
    if (is_owner_class(type)) {
        counts[TYPE_UID(type)] += times;
    }
    visit_fields(type, [&](tree field) { add_part_counts(TREE_TYPE(field), times, counts); });
}

// Adds each class with an end that an object of TYPE holds in a member of a union
// to SET.
void add_cells(tree type, TypeSet& set, Visits& visits, bool is_in_union) {
    type = readable_class(element_class(type));
    if (type == NULL_TREE || !visits.enter(type, is_in_union)) {
        return;
    }
    if (is_in_union && TREE_CODE(type) == RECORD_TYPE) {
        Visits parts;
        add_parts(type, set, parts);
        return;
    }
    bool const is_union = TREE_CODE(type) == UNION_TYPE;
    visit_fields(type, [&](tree field) { add_cells(TREE_TYPE(field), set, visits, is_union); });
}

// Adds each type that an object of TYPE holds in its own bytes to SET: each class of
// a member by value, and the element type of each array, at each depth.  A scalar
// member that is no array element adds nothing, so a count beside a pointer does
// not meet a borrow of the run that the pointer names.  An element of one byte
// adds the erased type, because such a run can hold each object.  A pointer and a
// reference name storage outside the bytes.  Complexity: linear in the members
// that the walk reaches, one time for each class.
void add_inline(tree type, TypeSet& set, Visits& visits) {
    bool const is_array = TREE_CODE(type) == ARRAY_TYPE;
    tree const element = element_class(type);
    if (element == NULL_TREE) {
        return;
    }
    if (is_array) {
        add_id(set, is_erased_type(element) ? kErasedType : TYPE_UID(element));
    }
    tree const readable = readable_class(element);
    if (readable == NULL_TREE || !visits.enter(readable)) {
        return;
    }
    add_id(set, TYPE_UID(readable));
    visit_fields(readable, [&](tree field) {
        if (!is_indirect_type(TREE_TYPE(field))) {
            add_inline(TREE_TYPE(field), set, visits);
        }
    });
}

// Adds each type that a value of TYPE can hold to SET: its parts by value and its
// type arguments, at each depth.  With RUNS read, an owner whose run lives outside
// it (outside_run_core) holds no part through its type arguments or its core,
// which name the elements of the run.  With BORROWS stop, a borrow class holds no
// part, because it names its target and holds none of it.  The walk keeps its
// own stack, so it needs no bound.  Complexity: linear in the classes and the
// fields that it reaches, one time for each class.
void add_held(tree type, TypeSet& set, OutsideRuns runs, PartsOfBorrow borrows) {
    std::vector<tree> pending{type};
    auto add = [&](tree held) {
        held = element_class(held);
        if (held != NULL_TREE && !has_id(set, TYPE_UID(held))) {
            add_id(set, TYPE_UID(held));
            pending.push_back(held);
        }
    };
    while (!pending.empty()) {
        tree held = pending.back();
        pending.pop_back();
        if (!CLASS_TYPE_P(held) || (borrows == PartsOfBorrow::stop && is_borrow_class(held))) {
            continue;
        }
        tree const core = runs == OutsideRuns::read ? outside_run_core(held) : NULL_TREE;
        if (core == NULL_TREE) {
            visit_type_arguments(held, add);
        }
        // An incomplete class holds nothing here, so a move into it ends the owner.
        // It is an unread part, so the answer stays open until the class is
        // complete (the answers), and a later reading reads its members.
        if (readable_class(held) != NULL_TREE) {
            visit_fields(held, [&](tree field) {
                if (core == NULL_TREE || TYPE_MAIN_VARIANT(TREE_TYPE(field)) != core) {
                    add(TREE_TYPE(field));
                }
            });
        }
    }
}

// True when an object of TYPE holds an object of HELD in its bytes.
bool holds_in_bytes(tree type, tree held, Visits& visits) {
    type = element_class(type);
    if (type == held) {
        return true;
    }
    type = readable_class(type);
    if (type == NULL_TREE || !visits.enter(type)) {
        return false;
    }
    bool is_held = false;
    visit_fields(type, [&](tree field) { is_held = is_held || holds_in_bytes(TREE_TYPE(field), held, visits); });
    return is_held;
}

// True when HELD is a borrow and RESULT can hold a copy of it.
bool is_copy_of_borrow(tree result, tree held) {
    Visits visits;
    return CLASS_TYPE_P(held) && !is_indirect_type(result) && holds_borrow(held)
        && !TYPE_HAS_NONTRIVIAL_DESTRUCTOR(held) && holds_in_bytes(result, held, visits);
}

bool reaches_any(const TypeSet& targets, const TypeSet& contents) {
    return !targets.empty() && (has_id(contents, kErasedType) || have_common_type(targets, contents));
}

BorrowRoute make_route(tree result, tree held) {
    BorrowRoute answer;
    const TypeSet& targets = targets_of(result).ids;
    if (targets.empty()) {
        return answer;
    }
    bool const is_erased = has_id(targets, kErasedType);
    // A result of the owner class of its argument is a new owner of its own
    // storage, so it names no part of the argument.  It can hold a copy of each
    // borrow that the argument holds, as a copy of a list of Views does (the reach).
    if (result == held && is_owner_class(result)) {
        answer.reach = is_erased || reaches_any(targets, contents_of(held)) ? Reach::through : Reach::none;
        return answer;
    }
    if (!is_erased && !reaches_any(targets, owned_contents_of(held))) {
        answer.reach = reaches_any(targets, contents_of(held)) ? Reach::through : Reach::none;
        return answer;
    }
    if (is_copy_of_borrow(result, held)) {
        answer.reach = Reach::through;
        return answer;
    }
    answer.reach = Reach::into;
    answer.is_erased = is_erased;
    const TypeSet& contents = contents_of(held);
    // In a guessing reading the raw bytes behind an owner can stand for a class that is
    // not complete, and that class can hold each target (readable_class).
    bool can_be_raw = true;
    for (unsigned target : targets) {
        can_be_raw = can_be_raw
                  && (reading_width == RouteReading::guessing || target == kErasedType || !has_id(contents, target));
    }
    auto const is_behind = [&](const OwnerClass& owner, const TypeSet& behind) {
        return owner.has_raw_blocks || have_common_type(targets, behind)
            || (owner.state != nullptr && have_common_type(targets, *owner.state))
            || (can_be_raw && has_id(behind, kRawBytes));
    };
    for (const OwnerClass& owner : owners_of(held)) {
        if (is_behind(owner, *owner.behind)) {
            add_id(answer.route, owner.id);
        }
        if (is_behind(owner, *owner.own_behind)) {
            add_id(answer.direct, owner.id);
        }
    }
    Visits visits;
    add_ended_targets(result, answer.targets, visits);
    return answer;
}

}  // namespace

// True for std::uint8_t and std::byte, whose runs hold objects and no text.
bool is_raw_byte(tree type) { return type == unsigned_char_type_node || is_byte_enumeration(type); }

bool is_one_byte_type(tree type) { return type != NULL_TREE && !VOID_TYPE_P(type) && is_erased_type(type); }

void begin_route_reading(RouteReading reading) {
    reading_width = reading;
    ++reading_number;
}

bool have_common_type(const TypeSet& first, const TypeSet& second) {
    auto one = first.begin();
    auto other = second.begin();
    while (one != first.end() && other != second.end()) {
        if (*one == *other) {
            return true;
        }
        if (*one < *other) {
            ++one;
        } else {
            ++other;
        }
    }
    return false;
}

void add_types(TypeSet& set, const TypeSet& added) {
    for (unsigned id : added) {
        add_id(set, id);
    }
}

void add_typed_contents(TypeSet& set, const TypeSet& contents) {
    for (unsigned id : contents) {
        if (id != kErasedType) {
            add_id(set, id);
        }
    }
}

tree element_class(tree type) {
    type = without_array(type);
    return type != NULL_TREE && TYPE_P(type) ? TYPE_MAIN_VARIANT(type) : NULL_TREE;
}

bool is_indirect_type(tree type) {
    return type != NULL_TREE && (TREE_CODE(type) == POINTER_TYPE || TREE_CODE(type) == REFERENCE_TYPE);
}

bool keeps_its_blocks(tree type) {
    type = element_class(type);
    if (type == NULL_TREE || !CLASS_TYPE_P(type)) {
        return false;
    }
    return keeps_answers.get(TYPE_UID(type), [type] { return is_block_keeper(type); });
}

const BorrowRoute& borrow_route(tree result, tree held) {
    static const BorrowRoute none;
    result = result != NULL_TREE ? TYPE_MAIN_VARIANT(result) : NULL_TREE;
    held = element_class(held);
    if (result == NULL_TREE || held == NULL_TREE) {
        return none;
    }
    return route_answers.get(pair_key(result, held), [result, held] { return make_route(result, held); });
}

const TargetSet& borrow_targets(tree type) {
    static const TargetSet none;
    type = type != NULL_TREE && TYPE_P(type) ? TYPE_MAIN_VARIANT(type) : NULL_TREE;
    return type != NULL_TREE ? targets_of(type) : none;
}

const TypeSet& types_named_by(tree type) { return borrow_targets(type).ids; }

TypeSet class_ids(tree type) {
    TypeSet set;
    tree const object = element_class(type);
    if (object == NULL_TREE) {
        return set;
    }
    add_id(set, TYPE_UID(object));
    add_base_ids(object, set);
    return set;
}

bool can_name_one_object(const TypeSet& named, const TypeSet& lent) {
    bool const is_erased = has_id(named, kErasedType) || has_id(lent, kErasedType);
    return !named.empty() && !lent.empty() && (is_erased || have_common_type(named, lent));
}

const TypeSet& ended_parts(tree type) {
    static const TypeSet none;
    type = element_class(type);
    if (type == NULL_TREE || !CLASS_TYPE_P(type)) {
        return none;
    }
    return part_answers.get(TYPE_UID(type), [type] {
        TypeSet set;
        Visits visits;
        add_parts(type, set, visits);
        return set;
    });
}

std::map<unsigned, std::uint64_t> count_ended_parts(tree type) {
    std::map<unsigned, std::uint64_t> counts;
    add_part_counts(type, 1, counts);
    return counts;
}

const TypeSet& ended_cells(tree type) {
    static const TypeSet none;
    type = element_class(type);
    if (type == NULL_TREE || !RECORD_OR_UNION_TYPE_P(type)) {
        return none;
    }
    return cell_answers.get(TYPE_UID(type), [type] {
        TypeSet set;
        Visits visits;
        add_cells(type, set, visits, false);
        return set;
    });
}

const TypeSet& inline_types(tree type) {
    static const TypeSet none;
    if (type == NULL_TREE || !TYPE_P(type)) {
        return none;
    }
    type = TYPE_MAIN_VARIANT(type);
    return inline_answers.get(TYPE_UID(type), [type] {
        TypeSet set;
        Visits visits;
        tree const element = element_class(type);
        if (element != NULL_TREE) {
            add_id(set, is_erased_type(element) ? kErasedType : TYPE_UID(element));
        }
        add_inline(type, set, visits);
        return set;
    });
}

const TypeSet& held_types(tree type, OutsideRuns runs, PartsOfBorrow borrows) {
    static const TypeSet none;
    type = element_class(type);
    if (type == NULL_TREE) {
        return none;
    }
    std::size_t const reading = static_cast<std::size_t>(runs) * 2 + static_cast<std::size_t>(borrows);
    return held_answers[reading].get(TYPE_UID(type), [type, runs, borrows] {
        TypeSet set{static_cast<unsigned>(TYPE_UID(type))};
        add_held(type, set, runs, borrows);
        return set;
    });
}

bool can_hold_object(tree type, tree held) {
    type = element_class(type);
    held = element_class(held);
    return type != NULL_TREE && held != NULL_TREE
        && (type == held
            || (CLASS_TYPE_P(type)
                && has_id(held_types(type, OutsideRuns::ignore, PartsOfBorrow::enter), TYPE_UID(held))));
}

bool can_own_object(tree type, tree held) {
    type = element_class(type);
    held = element_class(held);
    return type != NULL_TREE && held != NULL_TREE
        && (type == held
            || (CLASS_TYPE_P(type)
                && has_id(held_types(type, OutsideRuns::ignore, PartsOfBorrow::stop), TYPE_UID(held))));
}

bool can_hold_owner(tree type, const TypeSet& owners) {
    type = element_class(type);
    return type != NULL_TREE && CLASS_TYPE_P(type)
        && have_common_type(owners, held_types(type, OutsideRuns::ignore, PartsOfBorrow::enter));
}

bool can_hold_each_owner(tree type, const TypeSet& owners) {
    type = element_class(type);
    if (type == NULL_TREE || !CLASS_TYPE_P(type)) {
        return owners.empty();
    }
    const TypeSet& held = held_types(type, OutsideRuns::ignore, PartsOfBorrow::enter);
    return std::all_of(owners.begin(), owners.end(), [&](unsigned id) { return has_id(held, id); });
}

const std::vector<OwnerClass>& owner_classes(tree type) {
    static const std::vector<OwnerClass> none;
    type = element_class(type);
    if (type == NULL_TREE || !RECORD_OR_UNION_TYPE_P(type)) {
        return none;
    }
    return owners_of(type);
}

}  // namespace crucible_plugin
