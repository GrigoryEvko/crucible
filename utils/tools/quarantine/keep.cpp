// The static stores: a body puts an address out of a parameter into static storage.  A caller with no body cannot see
// that, so the function needs CRUCIBLE_LIFETIMEBOUND on the parameter, or it gives the kind unmarked-store of the rule
// lifetime-twin (check_static_marks of live.cpp).  A caller that gives such a parameter an object with an end gives the
// kind stored-borrow (the statics of escape.cpp).  The chain of stores does not rest on this rule (carry.cpp).
//
// Question
//     The family asks which bodies of the unit do put the address there.  carry.cpp asks the opposite question, if a
//     body can be proved to store nothing.  That proof fails for most bodies, so it cannot tell which function needs a
//     mark.
//
// Values
//     Each value has the objects that it points into, as Targets tells.  A statement gives its target the targets of
//     its value, and never the other way.  Only a value whose type can name an object counts, so an index and a count
//     carry none.  A write into an object is not a write behind a pointer that the object holds.  So a swap of the
//     members of a local list writes no static list that gave the local its elements.
//
// Stores
//     These forms put the address into an object outside the frame, at each depth of the calls:
//       an assignment of a pointer, a reference or a class that holds one to a part of the object
//       an atomic builtin, a copy of a run of bytes and a copy that the compiler writes, each one into its first
//       argument
//       a call through a pointer and an asm statement, each one from every argument into every other one
//       a call that gets the object and the address in different arguments, when its body puts one into the other
//       a call of a function with no body in the unit whose mark states the store
//     A function that never returns keeps nothing that a caller can read.
//
// Bodies
//     The family reads a body only at the first question about it, when the whole unit is parsed (facts_of).  So it
//     reads the body that GCC lowered.  There a parameter by value of a class whose copy runs code is a hidden
//     reference, and the code of a constructor and of a destructor stands in their clones (body_in_unit).
//
// Limits
//     The reading has no order, with one exception.  A store into a static pointer counts as none when a later
//     statement at the top of the same noexcept body sets the pointer to null, and no return stands between the two
//     (ClearedStores).  Each other form of a clear needs the mark (fail closed).  A class of a library with its own
//     destructor and its own copy counts as an owner that holds only what its type arguments name, as the counted
//     pointer of a tensor does.  Such a class with a different borrow inside gives no store (fail open).  A library
//     function that keeps its argument gives none at its caller, and neither does an address that travels as a number
//     (fail open).  A constructor and a destructor of a class with a virtual base count as functions with no body, so
//     they give no store here (fail open) and one in a chain.  The rule asks no function of internal linkage and no
//     closure, because a caller through a pointer reads no mark (fail open).
//     The units static_keep, static_call and far_keepers of the plant plant-stored-borrows and the units static_keep,
//     static_call and static_near of the control control-stored-borrows of utils/plants/view-escape/ pin these forms.

#include "plugin.h"

namespace crucible_plugin {

namespace {

// One bit for each parameter of a body, and one for static storage.
using Mask = std::uint64_t;
constexpr int kMostParameters = 62;
constexpr Mask kStatic = Mask{1} << 63;

// The holder of a store that is static storage, and no parameter.
constexpr int kStaticPlace = -1;

// The objects that a value leads to.
struct Targets {
    Mask at = 0;  // the value points into the object of the parameter, or into static storage
    Mask behind = 0;  // the value points to an object behind a pointer that the object of the parameter holds
    Mask next = 0;  // a pointer that the object of the value holds leads to such an object

    Mask all() const { return at | behind | next; }

    // Adds the objects of OTHER, and tells if this grows.
    bool add(const Targets& other) {
        Targets const before = *this;
        at |= other.at;
        behind |= other.behind;
        next |= other.next;
        return before.at != at || before.behind != behind || before.next != next;
    }
};

// A store of an address out of the parameter LENDER into the object of the parameter HOLDER, or behind a pointer that
// this object holds.
struct KeptStore {
    int holder = kStaticPlace;
    int lender = 0;
    bool is_behind = false;

    bool operator<(const KeptStore& other) const {
        return std::tie(holder, lender, is_behind) < std::tie(other.holder, other.lender, other.is_behind);
    }
};

// The question if the function CALLEE, by its DECL_UID, makes the store.
struct KeptCall {
    unsigned callee = 0;
    KeptStore store;

    bool operator<(const KeptCall& other) const {
        return std::tie(callee, store) < std::tie(other.callee, other.store);
    }
};

// The stores that one body makes itself, and for each other store the calls that can make it.
struct KeepFacts {
    std::set<KeptStore> made;
    std::map<KeptStore, std::set<KeptCall>> passed;
};

// Each function whose body the unit has, by its DECL_UID.
std::unordered_map<unsigned, tree> bodies;

// The facts of each body that a question reached.
std::unordered_map<unsigned, KeepFacts> keep_facts;

// The parameters of the callees that CRUCIBLE_LIFETIMEBOUND marks, and the ones whose mark states a store into static
// storage (mark_states_static_store).
std::set<std::pair<unsigned, int>> marks;
std::set<std::pair<unsigned, int>> static_marks;

// The questions whose answer is no.  Each question that such a search reached has the same answer.
std::set<KeptCall> refuted;

// True when the class TYPE has a destructor that its author wrote.
bool has_written_destructor(tree type) {
    for (ovl_iterator item(CLASSTYPE_DESTRUCTOR(type)); item; ++item) {
        if (user_provided_p(*item)) {
            return true;
        }
    }
    return false;
}

// True when the class TYPE has a copy or a move constructor with the form of HAS_FORM.
template <typename HasForm>
bool has_copy_constructor(tree type, HasForm has_form) {
    for (ovl_iterator item(CLASSTYPE_CONSTRUCTORS(type)); item; ++item) {
        bool const is_copy =
            TREE_CODE(*item) == FUNCTION_DECL && (DECL_COPY_CONSTRUCTOR_P(*item) || DECL_MOVE_CONSTRUCTOR_P(*item));
        if (is_copy && has_form(*item)) {
            return true;
        }
    }
    return false;
}

// True when a library declares the class TYPE, and no file of the tree.
bool is_of_library(tree type) {
    tree const decl = TYPE_NAME(type);
    return decl != NULL_TREE && DECL_P(decl) && in_library_file_at(DECL_SOURCE_LOCATION(decl));
}

// True for an owner: a class of the base that states its storage, and a class of a library whose destructor and whose
// copy or move run code, as the ones of a std::shared_ptr do.  A copy of an owner keeps a share or a storage of its
// own, so its pointers name nothing of the source.  The form alone proves no share, so a class of the tree with this
// form is no owner: it can hide a borrow in a raw pointer.
bool is_owner(tree type) {
    return is_storage_owner(type) || states_its_storage(type)
        || (is_of_library(type) && TYPE_HAS_NONTRIVIAL_DESTRUCTOR(type)
            && (TYPE_HAS_COMPLEX_COPY_CTOR(type) || TYPE_HAS_COMPLEX_MOVE_CTOR(type)));
}

// True for a resource of a library that stays at its place, as the object behind a counted pointer: its author wrote
// the destructor, and no code copies it.  A class that derives from a resource is one too.  Complexity: linear in the
// bases.
bool is_resource(tree type) {
    type = TYPE_P(type) ? TYPE_MAIN_VARIANT(type) : NULL_TREE;
    if (type == NULL_TREE || !CLASS_TYPE_P(type) || !COMPLETE_TYPE_P(type) || !is_of_library(type)) {
        return false;
    }
    bool is_found =
        has_written_destructor(type) && !has_copy_constructor(type, [](tree one) { return !DECL_DELETED_FN(one); });
    tree const binfo = TYPE_BINFO(type);
    for (unsigned index = 0; !is_found && binfo != NULL_TREE && index < BINFO_N_BASE_BINFOS(binfo); ++index) {
        is_found = is_resource(BINFO_TYPE(BINFO_BASE_BINFO(binfo, index)));
    }
    return is_found;
}

// True when a value of TYPE can name an object that ends: a pointer, a reference, or a class with such a member, at
// each depth.  A pointer to a function names no such object, and neither does a borrow whose class or brand proves
// static storage (names_process_objects).  An owner names only what its type arguments name, as a list of Views does.
// An owner with no type argument, and one of a function type as std::function is, can hide each object (fail closed),
// and so can a class with no definition.  Complexity: linear in the members by value and in the type arguments, one
// time for each complete class.
bool can_name_object(tree type) {
    static std::unordered_map<unsigned, bool> known;
    static std::unordered_set<unsigned> open;
    static bool is_cut = false;  // the walk came back to a class that it still reads
    type = type != NULL_TREE && TYPE_P(type) ? TYPE_MAIN_VARIANT(strip_array_types(type)) : NULL_TREE;
    if (type == NULL_TREE || INDIRECT_TYPE_P(type)) {
        return type == NULL_TREE || !FUNC_OR_METHOD_TYPE_P(TREE_TYPE(type));
    }
    if (!CLASS_TYPE_P(type)) {
        return false;
    }
    if (!COMPLETE_TYPE_P(type)) {
        return true;
    }
    auto const found = known.find(TYPE_UID(type));
    if (found != known.end()) {
        return found->second;
    }
    if (!open.insert(TYPE_UID(type)).second) {
        is_cut = true;
        return false;
    }
    bool can_name = false;
    if (names_process_objects(type)) {
        can_name = false;
    } else if (is_borrow_class(type)) {
        can_name = true;
    } else if (is_owner(type)) {
        bool has_argument = false;
        visit_type_arguments(type, [&can_name, &has_argument](tree argument) {
            has_argument = true;
            can_name =
                can_name || FUNC_OR_METHOD_TYPE_P(argument) || (can_name_object(argument) && !is_resource(argument));
        });
        can_name = can_name || !has_argument;
    } else {
        for (tree member = TYPE_FIELDS(type); !can_name && member != NULL_TREE; member = DECL_CHAIN(member)) {
            can_name = TREE_CODE(member) == FIELD_DECL && can_name_object(TREE_TYPE(member));
        }
    }
    open.erase(TYPE_UID(type));
    // An answer "no" from inside of a cycle can change when the walk of the whole cycle ends.
    if (can_name || !is_cut || open.empty()) {
        known.emplace(TYPE_UID(type), can_name);
    }
    is_cut = is_cut && !open.empty();
    return can_name;
}

// True for a call that gives its argument back, as std::move and std::as_const do.
bool gives_argument_back(tree value) {
    tree const callee = TREE_CODE(value) == CALL_EXPR ? cp_get_callee_fndecl_nofold(value) : NULL_TREE;
    return callee != NULL_TREE && argument_count(value) == 1 && (is_std_move_cast(callee) || is_std_as_const(callee));
}

// VALUE with no cast around it, also in the form of a call of std::move.  A name that stands for an expression counts
// as this expression: a capture of a closure and a name of a structured binding.
tree strip_casts(tree value) {
    while (value != NULL_TREE) {
        value = tree_strip_any_location_wrapper(value);
        if (CONVERT_EXPR_P(value) || TREE_CODE(value) == NON_LVALUE_EXPR || TREE_CODE(value) == VIEW_CONVERT_EXPR
            || TREE_CODE(value) == SAVE_EXPR || TREE_CODE(value) == PAREN_EXPR
            || TREE_CODE(value) == CLEANUP_POINT_EXPR) {
            value = TREE_OPERAND(value, 0);
        } else if (VAR_P(value) && DECL_HAS_VALUE_EXPR_P(value)) {
            value = DECL_VALUE_EXPR(value);
        } else if (gives_argument_back(value)) {
            value = argument_at(value, 0);
        } else {
            break;
        }
    }
    return value;
}

// True for a parameter by value, or a result, of a class whose copy runs code.  In the lowered body it is a hidden
// reference to the object, so each use of the object goes through an INDIRECT_REF.
bool is_hidden_reference(tree decl) {
    return (TREE_CODE(decl) == PARM_DECL || TREE_CODE(decl) == RESULT_DECL) && DECL_BY_REFERENCE(decl);
}

// The parameter or the result whose object the lvalue OBJECT is through a hidden reference, or null.
tree hidden_object(tree object) {
    tree named = object != NULL_TREE && TREE_CODE(object) == INDIRECT_REF ? TREE_OPERAND(object, 0) : NULL_TREE;
    while (named != NULL_TREE && CONVERT_EXPR_P(named)) {
        named = TREE_OPERAND(named, 0);
    }
    return named != NULL_TREE && is_hidden_reference(named) ? named : NULL_TREE;
}

// True when the lvalue OBJECT is the object behind a pointer.  GCC writes the trivial copy of a class with padding at
// its end as a copy of bytes, through a MEM_REF.
bool is_behind_pointer(tree object) {
    return object != NULL_TREE && (TREE_CODE(object) == INDIRECT_REF || TREE_CODE(object) == MEM_REF)
        && hidden_object(object) == NULL_TREE;
}

// The type of the lvalue or of the value OBJECT.  The second operand of a MEM_REF has the type of a pointer to the
// class.
tree type_of_object(tree object) {
    tree const named = TREE_CODE(object) == MEM_REF ? TREE_TYPE(TREE_OPERAND(object, 1)) : NULL_TREE;
    return named != NULL_TREE && INDIRECT_TYPE_P(named) ? TREE_TYPE(named) : TREE_TYPE(object);
}

// The object that the lvalue OBJECT is, or is a part of.
tree whole_object(tree object) {
    object = strip_casts(object);
    while (object != NULL_TREE && (TREE_CODE(object) == COMPONENT_REF || TREE_CODE(object) == ARRAY_REF)) {
        object = strip_casts(TREE_OPERAND(object, 0));
    }
    return object;
}

// The pointer VALUE with no step inside of its run.
tree start_of_run(tree value) {
    value = strip_casts(value);
    while (value != NULL_TREE && TREE_CODE(value) == POINTER_PLUS_EXPR) {
        value = strip_casts(TREE_OPERAND(value, 0));
    }
    return value;
}

// True when VALUE can name an object, also before a cast: an atomic builtin takes a pointer as a number.
bool can_give_object(tree value) {
    return value != NULL_TREE && (can_name_object(TREE_TYPE(value)) || can_name_object(TREE_TYPE(strip_casts(value))));
}

bool is_static_variable(tree decl) { return VAR_P(decl) && (TREE_STATIC(decl) || DECL_EXTERNAL(decl)); }

// True when the code can write behind a value of TYPE with no cast.  So a constant text leads to no static object that
// can change.  Complexity: one walk for each complete class.
bool can_lead_to_write(tree type) {
    static std::unordered_map<unsigned, bool> known;
    type = type != NULL_TREE && TYPE_P(type) ? TYPE_MAIN_VARIANT(strip_array_types(type)) : NULL_TREE;
    if (type == NULL_TREE || !CLASS_TYPE_P(type) || !COMPLETE_TYPE_P(type)) {
        return type == NULL_TREE || gives_place_for_writing(type);
    }
    auto const [found, is_new] = known.try_emplace(TYPE_UID(type), true);
    if (is_new) {
        found->second = gives_place_for_writing(type);
    }
    return found->second;
}

// True when the builtin CALLEE can put an address into the object that its first argument names: an atomic operation,
// or a copy of a run of bytes.  Each other one, such as fprintf, keeps no argument.
bool is_storing_builtin(tree callee) {
    std::string_view const name = DECL_NAME(callee) != NULL_TREE ? IDENTIFIER_POINTER(DECL_NAME(callee)) : "";
    bool const is_atomic = name.rfind("__atomic_", 0) == 0 || name.rfind("__sync_", 0) == 0;
    return is_atomic || fndecl_built_in_p(callee, BUILT_IN_MEMCPY, BUILT_IN_MEMMOVE, BUILT_IN_MEMPCPY);
}

// The stores of a body into a static pointer that the same body clears before it returns (the cleared stores).
class ClearedStores {
public:
    explicit ClearedStores(tree function) {
        // An exception between the store and the clear would leave the address there.
        if (!TYPE_NOEXCEPT_P(TREE_TYPE(function))) {
            return;
        }
        add_statements(DECL_SAVED_TREE(function));
        for (Statement& statement : statements_) {
            static_cast<void>(cp_walk_tree_without_duplicates(&statement.node, &read_statement, &statement));
        }
        for (std::size_t at = 0; at < statements_.size(); ++at) {
            for (auto const& [store, variable] : statements_[at].stores) {
                if (is_cleared_after(at, variable)) {
                    cleared_.insert(store);
                }
            }
        }
    }

    bool has(tree store) const { return cleared_.count(store) != 0; }

    // The static pointer that the assignment NODE writes, or null.
    static tree written_pointer(tree node) {
        tree const target = TREE_CODE(node) == MODIFY_EXPR ? strip_casts(TREE_OPERAND(node, 0)) : NULL_TREE;
        return target != NULL_TREE && is_static_variable(target) && INDIRECT_TYPE_P(TREE_TYPE(target)) ? target
                                                                                                       : NULL_TREE;
    }

private:
    // One statement that runs each time when the body reaches its end.
    struct Statement {
        tree node = NULL_TREE;
        std::vector<std::pair<tree, tree>> stores;  // each assignment to a static pointer, with the pointer
        bool has_return = false;
    };

    std::vector<Statement> statements_;
    std::unordered_set<tree> cleared_;

    // Adds the statements of NODE in their order.  A local with a destructor holds the rest of its block.
    void add_statements(tree node) {
        if (node == NULL_TREE) {
            return;
        }
        switch (TREE_CODE(node)) {
            case STATEMENT_LIST:
                for (tree_stmt_iterator item = tsi_start(node); !tsi_end_p(item); tsi_next(&item)) {
                    add_statements(tsi_stmt(item));
                }
                return;
            case BIND_EXPR:
                add_statements(BIND_EXPR_BODY(node));
                return;
            case CLEANUP_STMT:
                add_statements(CLEANUP_BODY(node));
                return;
            case MUST_NOT_THROW_EXPR:
                add_statements(TREE_OPERAND(node, 0));
                return;
            default:
                statements_.push_back(Statement{node, {}, false});
                return;
        }
    }

    static tree read_statement(tree* slot, int* walk_subtrees, void* data) {
        Statement& statement = *static_cast<Statement*>(data);
        if (TYPE_P(*slot)) {
            *walk_subtrees = 0;
        } else if (TREE_CODE(*slot) == RETURN_EXPR) {
            statement.has_return = true;
        } else if (tree const pointer = written_pointer(*slot)) {
            statement.stores.emplace_back(*slot, pointer);
        }
        return NULL_TREE;
    }

    // True when the whole statement NODE sets VARIABLE to null.
    static bool clears(tree node, tree variable) {
        while (node != NULL_TREE
               && (TREE_CODE(node) == EXPR_STMT || TREE_CODE(node) == CLEANUP_POINT_EXPR || CONVERT_EXPR_P(node))) {
            node = TREE_OPERAND(node, 0);
        }
        if (node == NULL_TREE || written_pointer(node) != variable) {
            return false;
        }
        tree const value = strip_casts(TREE_OPERAND(node, 1));
        return value != NULL_TREE && (integer_zerop(value) || NULLPTR_TYPE_P(TREE_TYPE(value)));
    }

    // True when a statement after the one at AT clears VARIABLE, and no return leaves the body before it.
    bool is_cleared_after(std::size_t at, tree variable) const {
        for (std::size_t later = at; later < statements_.size(); ++later) {
            if (later > at && clears(statements_[later].node, variable)) {
                return true;
            }
            if (statements_[later].has_return) {
                return false;
            }
        }
        return false;
    }
};

// The reading of one body.
class KeepScan {
public:
    explicit KeepScan(tree function) : function_{function} {
        int index = 0;
        for (tree parameter = DECL_ARGUMENTS(function); parameter != NULL_TREE && index < kMostParameters;
             parameter = DECL_CHAIN(parameter), ++index) {
            parameters_.emplace(parameter, index);
        }
        static_cast<void>(cp_walk_tree_without_duplicates(&DECL_SAVED_TREE(function), &read_node, this));
    }

    // Complexity: the statements of the body times the longest chain of its locals, and then the statements times the
    // pairs of the parameters that one of them names.
    KeepFacts facts() {
        for (bool is_grown = true; is_grown;) {
            is_grown = false;
            for (const Step& step : steps_) {
                is_grown = give(step.target, value_of(step.value)) || is_grown;
            }
            for (tree const call : calls_) {
                is_grown = pass_through(call) || is_grown;
            }
        }
        KeepFacts found;
        for (const Step& step : steps_) {
            Targets const value = value_of(step.value);
            Targets const place = place_of(step.target);
            add_made(place, value.at | value.behind, found);
        }
        for (tree const call : calls_) {
            add_call(call, found);
        }
        for (tree const statement : asm_statements_) {
            add_unknown(asm_values(statement), found);
        }
        return found;
    }

private:
    // An assignment or an initializer whose target can name an object.
    struct Step {
        tree target = NULL_TREE;
        tree value = NULL_TREE;
    };

    tree function_ = NULL_TREE;
    std::vector<ClearedStores> cleared_;  // one reading, and none for a body that writes no static pointer
    std::unordered_map<tree, int> parameters_;
    std::vector<Step> steps_;
    std::vector<tree> calls_;
    std::vector<tree> asm_statements_;
    std::unordered_map<tree, Targets> named_;  // the value of each local, and the result of each call
    std::unordered_map<tree, Targets> stored_;  // what the code put into a part of a local, or behind it

    // True when the body clears the static pointer that the assignment NODE writes.
    bool is_cleared(tree node) {
        if (ClearedStores::written_pointer(node) == NULL_TREE) {
            return false;
        }
        if (cleared_.empty()) {
            cleared_.emplace_back(function_);
        }
        return cleared_.front().has(node);
    }

    static tree read_node(tree* slot, int* walk_subtrees, void* data) {
        KeepScan& scan = *static_cast<KeepScan*>(data);
        tree const node = *slot;
        if (TYPE_P(node)) {
            *walk_subtrees = 0;
            return NULL_TREE;
        }
        switch (TREE_CODE(node)) {
            case DECL_EXPR:
                if (VAR_P(DECL_EXPR_DECL(node)) && !DECL_HAS_VALUE_EXPR_P(DECL_EXPR_DECL(node))) {
                    scan.read_step(DECL_EXPR_DECL(node), DECL_INITIAL(DECL_EXPR_DECL(node)));
                }
                break;
            case TARGET_EXPR:
                scan.read_step(TARGET_EXPR_SLOT(node), TARGET_EXPR_INITIAL(node));
                break;
            case INIT_EXPR:
            case MODIFY_EXPR:
                if (!scan.is_cleared(node)) {
                    scan.read_step(TREE_OPERAND(node, 0), TREE_OPERAND(node, 1));
                }
                break;
            case CALL_EXPR:
            case AGGR_INIT_EXPR:
                scan.calls_.push_back(node);
                break;
            case ASM_EXPR:
                scan.asm_statements_.push_back(node);
                break;
            default:
                break;
        }
        return NULL_TREE;
    }

    void read_step(tree target, tree value) {
        if (target != NULL_TREE && value != NULL_TREE && can_name_object(type_of_object(target))) {
            steps_.push_back(Step{target, value});
        }
    }

    static Targets find(const std::unordered_map<tree, Targets>& known, tree name) {
        auto const found = known.find(name);
        return found != known.end() ? found->second : Targets{};
    }

    // What a pointer that the object of VALUE holds points to.
    static Targets load(const Targets& value) {
        return Targets{value.next & kStatic, value.next & ~kStatic, value.next};
    }

    Targets joined(tree first, tree second) const {
        Targets found = value_of(first);
        static_cast<void>(found.add(value_of(second)));
        return found;
    }

    // The targets of the value VALUE.  Static storage counts only as a holder, so a value behind which no code can
    // write does not lead there.
    Targets value_of(tree value) const {
        value = strip_casts(value);
        Targets found = value != NULL_TREE ? read_value(value) : Targets{};
        if ((found.all() & kStatic) != 0 && !can_lead_to_write(type_of_object(value))) {
            found.at &= ~kStatic;
            found.next &= ~kStatic;
        }
        return found;
    }

    Targets read_value(tree value) const {
        if (tree const named = hidden_object(value)) {
            return can_name_object(TREE_TYPE(value)) ? value_of_name(named) : Targets{};
        }
        if (DECL_P(value) && is_hidden_reference(value)) {
            return Targets{0, 0, value_of_name(value).all()};
        }
        switch (TREE_CODE(value)) {
            case ADDR_EXPR:
                return address_of(TREE_OPERAND(value, 0));
            case POINTER_PLUS_EXPR:
                return value_of(TREE_OPERAND(value, 0));
            case COMPOUND_EXPR:
            case INIT_EXPR:
            case MODIFY_EXPR:
                return value_of(TREE_OPERAND(value, 1));
            case COND_EXPR:
                return joined(TREE_OPERAND(value, 1), TREE_OPERAND(value, 2));
            case TARGET_EXPR:
                return value_of_name(TARGET_EXPR_SLOT(value));
            case CONSTRUCTOR: {
                Targets found;
                unsigned index = 0;
                tree part = NULL_TREE;
                FOR_EACH_CONSTRUCTOR_VALUE(CONSTRUCTOR_ELTS(value), index, part) {
                    static_cast<void>(found.add(value_of(part)));
                }
                return found;
            }
            case VAR_DECL:
            case PARM_DECL:
            case RESULT_DECL:
            case CALL_EXPR:
            case AGGR_INIT_EXPR:
                return can_name_object(TREE_TYPE(value)) ? value_of_name(value) : Targets{};
            case COMPONENT_REF:
            case ARRAY_REF:
            case INDIRECT_REF:
            case MEM_REF:
                return can_name_object(type_of_object(value)) ? value_in(whole_object(value)) : Targets{};
            default:
                return Targets{};
        }
    }

    // The value of a local, of a parameter, of a static variable, or of a call.
    Targets value_of_name(tree name) const {
        if (is_static_variable(name)) {
            return Targets{kStatic, 0, kStatic};
        }
        Targets found = find(named_, name);
        Targets const stored = find(stored_, name);
        auto const parameter = parameters_.find(name);
        if (parameter != parameters_.end()) {
            Mask const own = Mask{1} << parameter->second;
            static_cast<void>(found.add(Targets{own, 0, own}));
        }
        // A class holds its parts, and a pointer leads to what the code stored behind it.
        bool const is_class = CLASS_TYPE_P(TREE_TYPE(name)) || (DECL_P(name) && is_hidden_reference(name));
        static_cast<void>(found.add(is_class ? stored : Targets{0, 0, stored.all()}));
        return found;
    }

    // The value in a part of OBJECT.
    Targets value_in(tree object) const {
        if (!is_behind_pointer(object)) {
            return value_of(object);
        }
        tree const pointer = start_of_run(TREE_OPERAND(object, 0));
        Targets found = load(value_of(pointer));
        static_cast<void>(found.add(find(stored_, pointer)));
        return found;
    }

    // The address of a part of the lvalue OBJECT.  A local is an object of the frame, so only the way through it
    // counts.
    Targets address_of(tree object) const {
        object = whole_object(object);
        if (object == NULL_TREE) {
            return Targets{};
        }
        if (is_behind_pointer(object)) {
            return value_of(TREE_OPERAND(object, 0));
        }
        if (TREE_CODE(object) == COND_EXPR) {
            Targets found = address_of(TREE_OPERAND(object, 1));
            static_cast<void>(found.add(address_of(TREE_OPERAND(object, 2))));
            return found;
        }
        return is_static_variable(object) ? Targets{kStatic, 0, kStatic} : Targets{0, 0, value_of(object).all()};
    }

    // The objects that a write of the lvalue TARGET changes.
    Targets place_of(tree target) const {
        Targets const place = address_of(target);
        return Targets{place.at, place.behind, 0};
    }

    // The local TARGET, the local that TARGET is a part of, or the local that leads to TARGET, can hold VALUE.
    bool give(tree target, const Targets& value) {
        target = strip_casts(target);
        tree object = whole_object(target);
        bool const is_whole = target == object;
        bool const is_behind = is_behind_pointer(object);
        if (is_behind) {
            object = start_of_run(TREE_OPERAND(object, 0));
        }
        if (tree const named = hidden_object(object)) {
            object = named;
        }
        if (object != NULL_TREE && TREE_CODE(object) == TARGET_EXPR) {
            object = TARGET_EXPR_SLOT(object);
        }
        bool const is_name = object != NULL_TREE
                          && (TREE_CODE(object) == VAR_DECL || TREE_CODE(object) == PARM_DECL
                              || TREE_CODE(object) == RESULT_DECL || TREE_CODE(object) == CALL_EXPR);
        if (!is_name || is_static_variable(object)) {
            return false;
        }
        return (is_whole && !is_behind ? named_ : stored_)[object].add(value);
    }

    // The argument INDEX of CALL.  The object that an initializer of a class builds stands in the slot.
    Targets argument_targets(tree call, int index) const {
        bool const is_slot = index == 0 && TREE_CODE(call) == AGGR_INIT_EXPR && AGGR_INIT_EXPR_SLOT(call) != NULL_TREE
                          && AGGR_INIT_VIA_CTOR_P(call);
        return is_slot ? address_of(AGGR_INIT_EXPR_SLOT(call)) : value_of(argument_at(call, index));
    }

    // The result of CALL can name each object that an argument names, and a local that the callee can write can hold
    // each address of the other arguments.
    bool pass_through(tree call) {
        bool is_grown = false;
        int const count = argument_count(call);
        for (int lender = 0; lender < count; ++lender) {
            if (!can_give_object(argument_at(call, lender))) {
                continue;
            }
            Targets const given = argument_targets(call, lender);
            if (given.all() == 0) {
                continue;
            }
            is_grown = named_[call].add(given) || is_grown;
            is_grown = named_[call].add(load(given)) || is_grown;
            for (int holder = 0; holder < count; ++holder) {
                if (holder != lender) {
                    is_grown = give_through(call, holder, given) || is_grown;
                }
            }
        }
        return is_grown;
    }

    // The object that the argument HOLDER of CALL names can hold VALUE, when the callee can write it.
    bool give_through(tree call, int holder, const Targets& value) {
        tree const argument = argument_at(call, holder);
        if (holder == 0 && TREE_CODE(call) == AGGR_INIT_EXPR && AGGR_INIT_VIA_CTOR_P(call)) {
            return AGGR_INIT_EXPR_SLOT(call) != NULL_TREE && stored_[AGGR_INIT_EXPR_SLOT(call)].add(value);
        }
        tree const type = argument != NULL_TREE ? TREE_TYPE(argument) : NULL_TREE;
        if (type == NULL_TREE || !INDIRECT_TYPE_P(type) || TYPE_READONLY(TREE_TYPE(type))) {
            return false;
        }
        tree object = start_of_run(argument);
        if (object != NULL_TREE && TREE_CODE(object) == ADDR_EXPR) {
            object = whole_object(TREE_OPERAND(object, 0));
            if (is_behind_pointer(object)) {
                object = start_of_run(TREE_OPERAND(object, 0));
            }
        }
        bool const is_local = object != NULL_TREE && VAR_P(object) && !is_static_variable(object);
        return is_local && stored_[object].add(value);
    }

    // Calls VISIT for each store of a lender of LENDERS into a holder of HOLDERS.
    template <typename Visit>
    void visit_stores(Mask holders, Mask lenders, bool is_behind, Visit visit) const {
        int const count = static_cast<int>(parameters_.size());
        for (int lender = 0; holders != 0 && lender < count; ++lender) {
            if ((lenders & (Mask{1} << lender)) == 0) {
                continue;
            }
            if ((holders & kStatic) != 0) {
                visit(KeptStore{kStaticPlace, lender, false});
            }
            for (int holder = 0; holder < count; ++holder) {
                if (holder != lender && (holders & (Mask{1} << holder)) != 0) {
                    visit(KeptStore{holder, lender, is_behind});
                }
            }
        }
    }

    // The body itself puts the addresses out of LENDERS into PLACE.
    void add_made(const Targets& place, Mask lenders, KeepFacts& found) const {
        auto const add = [&found](const KeptStore& store) { found.made.insert(store); };
        visit_stores(place.at, lenders, false, add);
        visit_stores(place.behind, lenders, true, add);
    }

    void add_call(tree call, KeepFacts& found) const {
        tree const callee = cp_get_callee_fndecl_nofold(call);
        bool const is_internal = TREE_CODE(call) == CALL_EXPR && CALL_EXPR_FN(call) == NULL_TREE;
        if (is_internal || (callee != NULL_TREE && TREE_THIS_VOLATILE(callee))) {
            return;
        }
        bool const is_builtin = callee != NULL_TREE && fndecl_built_in_p(callee);
        bool const is_copy =
            callee != NULL_TREE && !is_builtin && DECL_ARTIFICIAL(callee) && !LAMBDA_FUNCTION_P(callee);
        if (callee == NULL_TREE) {
            std::vector<Targets> values;
            for (int index = 0; index < argument_count(call); ++index) {
                values.push_back(argument_targets(call, index));
            }
            add_unknown(values, found);
            return;
        }
        if (is_builtin || is_copy) {
            if (is_copy || is_storing_builtin(callee)) {
                add_written_argument(call, is_copy, found);
            }
            return;
        }
        tree const function = DECL_CLONED_FUNCTION_P(callee) ? DECL_CLONED_FUNCTION(callee) : callee;
        note_marks(function);
        unsigned const id = DECL_UID(function);
        int const count = argument_count(call);
        for (int lender = 0; lender < count; ++lender) {
            Mask const lent = can_give_object(argument_at(call, lender)) ? argument_targets(call, lender).all() : 0;
            if ((lent & ~kStatic) == 0) {
                continue;
            }
            visit_stores(kStatic, lent, false, [&](const KeptStore& store) {
                found.passed[store].insert(KeptCall{id, KeptStore{kStaticPlace, lender, false}});
            });
            for (int holder = 0; holder < count; ++holder) {
                if (holder != lender) {
                    add_passed(KeptCall{id, KeptStore{holder, lender, false}}, argument_targets(call, holder), lent,
                               found);
                }
            }
        }
    }

    // The callee of CALL can put the addresses out of LENT into the object that its holder names, whose targets are
    // PLACE, or behind a pointer that this object holds.
    void add_passed(KeptCall call, const Targets& place, Mask lent, KeepFacts& found) const {
        auto const add = [&found, &call](const KeptStore& store) { found.passed[store].insert(call); };
        visit_stores(place.at, lent, false, add);
        visit_stores(place.behind, lent, true, add);
        call.store.is_behind = true;
        visit_stores(place.next, lent, true, add);
    }

    // An operation with no reading, which gets VALUES, can put each of them into the object of each other one, and
    // behind a pointer of it: a call through a pointer and an asm statement.  Complexity: the square of the values.
    void add_unknown(const std::vector<Targets>& values, KeepFacts& found) const {
        for (std::size_t holder = 0; holder < values.size(); ++holder) {
            Targets const place{values[holder].at, values[holder].behind | values[holder].next, 0};
            for (std::size_t lender = 0; lender < values.size(); ++lender) {
                if (holder != lender) {
                    add_made(place, values[lender].all(), found);
                }
            }
        }
    }

    // The values that the asm statement NODE reads, and the addresses of the objects that it writes.
    std::vector<Targets> asm_values(tree node) const {
        std::vector<Targets> values;
        for (tree output = ASM_OUTPUTS(node); output != NULL_TREE; output = TREE_CHAIN(output)) {
            values.push_back(address_of(TREE_VALUE(output)));
        }
        for (tree input = ASM_INPUTS(node); input != NULL_TREE; input = TREE_CHAIN(input)) {
            values.push_back(value_of(TREE_VALUE(input)));
        }
        return values;
    }

    // A call with no reading writes its first argument.  A copy that the compiler writes takes the members of the
    // object that its argument names, and a builtin takes the argument.
    void add_written_argument(tree call, bool is_copy, KeepFacts& found) const {
        Targets const place = argument_count(call) > 1 ? argument_targets(call, 0) : Targets{};
        for (int lender = 1; lender < argument_count(call); ++lender) {
            tree const argument = argument_at(call, lender);
            bool const is_object = is_copy && argument != NULL_TREE && INDIRECT_TYPE_P(TREE_TYPE(argument));
            Targets const given = argument_targets(call, lender);
            if (is_object && can_name_object(TREE_TYPE(TREE_TYPE(argument)))) {
                add_made(place, given.next, found);
            } else if (!is_object && can_give_object(argument)) {
                add_made(place, given.at | given.behind, found);
            }
        }
    }

    static void note_marks(tree function) {
        int index = 0;
        for (tree parameter = DECL_ARGUMENTS(function); parameter != NULL_TREE;
             parameter = DECL_CHAIN(parameter), ++index) {
            if (!is_lifetime_bound_parameter(parameter)) {
                continue;
            }
            marks.emplace(DECL_UID(function), index);
            if (mark_states_static_store(function, index) && is_mark_of_each_instance(function, index)) {
                static_marks.emplace(DECL_UID(function), index);
            }
        }
    }
};

// The facts of the body of CALLEE, or null when the unit has no body of it.  The first question reads the body.  The
// copy and the move of an owner store no address of the source (is_owner).  Complexity: the reading of the body
// (KeepScan).
const KeepFacts* facts_of(unsigned callee) {
    auto const known = keep_facts.find(callee);
    if (known != keep_facts.end()) {
        return &known->second;
    }
    tree const function = body_in_unit(callee);
    if (function == NULL_TREE) {
        return nullptr;
    }
    bool const is_copy_of_owner = is_copy_of_class(function) && !can_name_object(DECL_CONTEXT(function));
    bool const is_read = DECL_ARGUMENTS(function) != NULL_TREE && !is_copy_of_owner;
    return &keep_facts.emplace(callee, is_read ? KeepScan{function}.facts() : KeepFacts{}).first->second;
}

// True when the callee of ASKED makes the store, in its own body or in a callee at some depth.  A function with no body
// in the unit puts a marked parameter into each holder, and into static storage when the mark states that.  Complexity:
// linear in the calls of the unit for all questions with the answer no.
bool makes_store(const KeptCall& asked) {
    std::set<KeptCall> seen{asked};
    std::vector<KeptCall> open{asked};
    while (!open.empty()) {
        KeptCall const call = open.back();
        open.pop_back();
        if (refuted.count(call) != 0) {
            continue;
        }
        const KeepFacts* const facts = facts_of(call.callee);
        if (facts == nullptr) {
            auto const& stated = call.store.holder == kStaticPlace ? static_marks : marks;
            if (stated.count({call.callee, call.store.lender}) != 0) {
                return true;
            }
            continue;
        }
        if (facts->made.count(call.store) != 0) {
            return true;
        }
        auto const calls = facts->passed.find(call.store);
        if (calls == facts->passed.end()) {
            continue;
        }
        for (const KeptCall& next : calls->second) {
            if (seen.insert(next).second) {
                open.push_back(next);
            }
        }
    }
    refuted.insert(seen.begin(), seen.end());
    return false;
}

}  // namespace

void note_body(tree function) { bodies.emplace(DECL_UID(function), function); }

// The collection marked each tree that it keeps.  Complexity: linear in the functions of the unit.
void drop_freed_bodies(void*, void*) {
    for (auto noted = bodies.begin(); noted != bodies.end();) {
        noted = ggc_marked_p(noted->second) ? std::next(noted) : bodies.erase(noted);
    }
}

// GCC moves the body of a constructor and of a destructor into its clones, and leaves a VOID_CST in its place.  The
// clones of a class with a virtual base get more parameters than the function, so there the unit counts as one with no
// body.  Complexity: the clones of the function.
tree body_in_unit(unsigned callee) {
    auto const has_code = [](tree function) {
        tree const body = DECL_SAVED_TREE(function);
        return body != NULL_TREE && body != error_mark_node && TREE_CODE(body) != VOID_CST;
    };
    auto const noted = bodies.find(callee);
    tree const function = noted != bodies.end() ? noted->second : NULL_TREE;
    if (function == NULL_TREE || DECL_HAS_VTT_PARM_P(function)) {
        return NULL_TREE;
    }
    if (has_code(function)) {
        return function;
    }
    tree clone = NULL_TREE;
    FOR_EACH_CLONE(clone, function) {
        if (has_code(clone)) {
            return clone;
        }
    }
    return NULL_TREE;
}

bool keeps_in_static(unsigned callee, int parameter) {
    return makes_store(KeptCall{callee, KeptStore{kStaticPlace, parameter, false}});
}

bool has_body_in_unit(unsigned callee) { return bodies.count(callee) != 0; }

void finish_keeps() {
    bodies.clear();
    keep_facts.clear();
    marks.clear();
    static_marks.clear();
    refuted.clear();
}

}  // namespace crucible_plugin
