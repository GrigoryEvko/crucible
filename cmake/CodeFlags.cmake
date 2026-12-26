# The flags of the dialect that change the machine code.
#
# Each list has one definition, here.  crucible_dialect (CMakeLists.txt)
# applies the lists, so each unit of the tree compiles with them.
# crucible_release_code_target() applies the same lists to a target that
# must compile the code of a Release build in each build type, with no
# warning flag and no sanitizer other than the trap checks of a Release
# build.  The constant-time taint tests and the
# timing harness of test/ct are such targets.  So a change of a list changes
# the library and the taint tests together.
#
#   CRUCIBLE_CODE_FLAGS          the code flags that each build takes
#   CRUCIBLE_RELEASE_CODE_FLAGS  the code flags that each build other than
#                                Debug takes
#   CRUCIBLE_RELEASE_TRAP_FLAGS  the trap checks that each build other than
#                                Debug takes
#   CRUCIBLE_CODE_DEFINITIONS    the definitions that each build takes
#
# The FP floor is the INTERFACE library crucible_fp_strict
# (cmake/FpStrict.cmake), and crucible_release_code_target() links it.
#
# A code flag that a unit of the tree gets from another place does not reach
# a taint test.  The test ct_taint_flags (cmake/CodeFlagsCheck.cmake) reads
# the flags of each compile from the compile database, and it fails when a
# taint unit and a unit of the foundation library do not have the same code
# flags.
#
# Include this file after the option CRUCIBLE_UBSAN_STRICT, because
# CRUCIBLE_CODE_FLAGS reads it.  The functions at the end of this file use
# only list operations, so a script in -P mode can include the file.

# Control-flow integrity is ISA-specific: x86 = CET (-fcf-protection),
# aarch64 = BTI+PAC (-mbranch-protection). -fcf-protection=full is a hard
# error on aarch64 ("not supported for this target"), so select per-arch.
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
  set(_CRUCIBLE_CFI_FLAGS -fcf-protection=full)
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
  set(_CRUCIBLE_CFI_FLAGS -mbranch-protection=standard)
else()
  set(_CRUCIBLE_CFI_FLAGS)
endif()

# The atomics of aarch64 (243).  -mno-outline-atomics keeps each atomic of an
# aarch64 unit in line, so no unit calls an outline atomic __aarch64_* of
# libgcc, and no unit links its start code, which calls __getauxval.  At the
# floor Armv8.1-A of CMakeLists.txt, an atomic read-modify-write or
# compare-and-swap is then one LSE instruction.  The flag holds the rule for
# a -mcpu word of a build too.  CRUCIBLE_AARCH64_ATOMIC_FLAGS holds the words
# in each build, for the lowering probe of test/lowering.
set(CRUCIBLE_AARCH64_ATOMIC_FLAGS -mno-outline-atomics)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
  set(_CRUCIBLE_ATOMIC_FLAGS ${CRUCIBLE_AARCH64_ATOMIC_FLAGS})
else()
  set(_CRUCIBLE_ATOMIC_FLAGS)
endif()

# The fill of each local with no initializer (229, P2795R5).  Each preset
# other than ubsan-strict fills such a local with zero, so a read of it gives
# the same bits on each run (DetSafe).  A zero is also a plausible value, so
# a test does not see the read.  The preset ubsan-strict fills each byte of
# such a local with 0xFE.  A read then gives a value that no test expects,
# and the test set of that preset finds a local with no initializer.  The
# fill is a word that changes with the kind of build, so the compare of the
# code words leaves it out, and crucible_code_flag_problems() tests the fill
# of a Release unit apart.  CRUCIBLE_LOCAL_FILL names the fill of this build
# for a test.
set(CRUCIBLE_RELEASE_FILL_FLAG -ftrivial-auto-var-init=zero)
if(CRUCIBLE_UBSAN_STRICT)
  set(CRUCIBLE_LOCAL_FILL pattern)
else()
  set(CRUCIBLE_LOCAL_FILL zero)
endif()

# The numbers are the numbers of the flag catalog of CMakeLists.txt.  The
# list holds no fill flag: CRUCIBLE_CODE_FLAGS adds the fill of the build, and
# crucible_release_code_target() adds the zero fill.
set(_CRUCIBLE_COMMON_CODE_FLAGS
  -fno-omit-frame-pointer              #  53  frame ptr for profiling
  -fstack-protector-strong             #  54  stack canaries
  -fno-common                          #  55  no tentative definitions
  $<$<NOT:$<BOOL:${CRUCIBLE_UBSAN_STRICT}>>:-fno-strict-overflow>  #  56  signed overflow is UB→defined, but not under strict UBSan
  -fstrict-flex-arrays=3               #  57  strict flex array rules
  -fvisibility=hidden                  #  58  hide symbols by default
  -fvisibility-inlines-hidden          #  59  hide inline symbols
  -ffunction-sections                  #  60  one func per section
  -fdata-sections                      #  61  one var per section
  -fno-plt                             #  62  direct calls (no PLT)
  -fno-semantic-interposition          #  63  assume no interposition
  -fsized-deallocation                 #  64  sized delete support
  ${_CRUCIBLE_CFI_FLAGS}               # 194  control-flow integrity (x86 CET / arm BTI+PAC)
  -fstack-clash-protection             # 195  stack clash guard pages
  -fno-delete-null-pointer-checks      # 198  keep null checks
  -fstrict-enums                       # 203  assume valid enum values
  ${_CRUCIBLE_ATOMIC_FLAGS}            # 243  each atomic in line on aarch64
)
set(CRUCIBLE_CODE_FLAGS
  ${_CRUCIBLE_COMMON_CODE_FLAGS}
  -ftrivial-auto-var-init=${CRUCIBLE_LOCAL_FILL}  # 229  the fill of a local with no initializer
)

# A Debug build does not take 196.  The flag defends a binary against fault
# injection, and it finds no defect in a test.  No build takes
# -fharden-conditional-branches (197).  It defends only against fault
# injection, which is not a threat to this runtime, and it doubles the
# compares and the jumps of each hot branch.  The owner removed it on
# 2026-11-16.  No build takes -fharden-control-flow-redundancy.  It defends a
# binary against fault injection, it finds no defect in a test, and it cannot
# instrument a function that calls setjmp.
#
# A build other than Debug also takes the trap form of four checks of UBSan
# (196b).  An integer division or remainder by zero, a shift by a count
# outside [0, bits), the quotient and the remainder of the minimum by -1, and
# a cast of a float to an integer type that does not hold its value then end
# the process with a trap on each target.  With no check, the division by
# zero traps on x86_64 and gives 0 on aarch64, the minimum by -1 traps on
# x86_64 and gives the minimum on aarch64, and the cast gives 0x80...0 on
# x86_64 and a saturated value on aarch64.  So one input gave two results,
# and the optimizer could also delete code on such a path.  Under
# -fno-strict-overflow the check signed-integer-overflow reads only the
# division and the remainder, because a wrapping add, sub and mul are
# defined.  A check is one compare and one branch to the trap before the
# operation, and a constant operand folds it.  The trap form needs no
# runtime library, so the vessel loads the library with no libubsan.  A Debug
# build of the tests reports the same checks through UBSan.  Each check is a
# separate flag, so no comma stands in a generator expression.  A sanitizer
# word changes with the kind of build, so the compare of the code words
# (crucible_code_flag_problems) does not read the list.
set(CRUCIBLE_RELEASE_CODE_FLAGS
  -fharden-compares                    # 196  redundant compare checks
)
set(CRUCIBLE_RELEASE_TRAP_FLAGS
  -fsanitize=integer-divide-by-zero    # 196b the trap form of four checks of UBSan
  -fsanitize=shift
  -fsanitize=float-cast-overflow
  -fsanitize=signed-integer-overflow
  -fsanitize-trap=all
)

set(CRUCIBLE_CODE_DEFINITIONS
  _FORTIFY_SOURCE=3                    # 228  max glibc buffer checks
)

# Gives TARGET the code flags, the definitions and the FP floor of a Release
# unit of the tree, in each build type.  The target gets no warning flag, no
# contract semantic and no sanitizer other than the trap checks of
# CRUCIBLE_RELEASE_TRAP_FLAGS from this call.  The rule codegen-shapes
# takes the flags of a Release build from the compile of such a target.
function(crucible_release_code_target target)
  target_compile_options(${target} PRIVATE ${_CRUCIBLE_COMMON_CODE_FLAGS} ${CRUCIBLE_RELEASE_FILL_FLAG}
                                           ${CRUCIBLE_RELEASE_CODE_FLAGS} ${CRUCIBLE_RELEASE_TRAP_FLAGS})
  target_compile_definitions(${target} PRIVATE ${CRUCIBLE_CODE_DEFINITIONS})
  target_link_libraries(${target} PRIVATE crucible_fp_strict)
endfunction()

# The words of a compile that change with the kind of build, and the words
# that do not change the code.  The comparison of crucible_code_flag_problems()
# leaves them out.  A word of no class below is a code word, so a new flag of
# the tree counts until a class names it.
set(_CRUCIBLE_NOT_CODE_PREFIXES
  -W -pedantic -fdiagnostics- -fno-diagnostics- -ftemplate-backtrace-limit= -fconstexpr-ops-limit=
  -fplugin -fdebug-prefix-map= -ffile-prefix-map= -fmacro-prefix-map= -fmessage-length= -g -I -isystem -iquote
  -fvar-tracking -fno-var-tracking)
set(_CRUCIBLE_PER_BUILD_PREFIXES
  -O -march= -mtune= -mcpu= -fPIC -fPIE -fpic -fpie -fsanitize -fno-sanitize -fprofile- -fno-profile-
  -fbranch-probabilities -fauto-profile -fanalyzer -fcontract-evaluation-semantic= -ftrivial-auto-var-init=
  -mstringop-strategy=)
# A build with a sanitizer arms the consume tracker of fixy/Qtt.h on each unit
# of the tree, and a target of the Release code keeps the Release form.
# A build with no AddressSanitizer and no ThreadSanitizer picks the allocator
# of the base with CRUCIBLE_HEAP_ON_HEARTH (cmake/HeapDoor.cmake).  Only
# src/foundation/os/Heap.cpp reads it, so it changes the code of no other unit.
# In such a build, each unit that links foundation also has
# CRUCIBLE_HEAP_DOOR_INLINE.  It puts the take and the release of a Box into the
# unit.  A unit with no link to foundation calls the door out of line.
set(_CRUCIBLE_PER_BUILD_DEFINITIONS
  NDEBUG _GLIBCXX_ASSERTIONS _GLIBCXX_SANITIZE_VECTOR CRUCIBLE_PGO_PROFILE CRUCIBLE_QUARANTINE_ACTIVE
  CRUCIBLE_QTT_TRACK_CONSUME CRUCIBLE_HEAP_ON_HEARTH CRUCIBLE_HEAP_DOOR_INLINE)

# Sets OUT to the code word of WORD, or to an empty string when WORD does not
# change the code or changes with the kind of build.  A definition becomes
# -DNAME or -DNAME=VALUE, so a -D word of a fragment and a define of the file
# API compare equal.  An -U word is a per-build word: the build removes NDEBUG
# with it.
function(crucible_code_word out word)
  set(code "${word}")
  if(word MATCHES "^-U")
    set(code "")
  elseif(word MATCHES "^-D(.*)$" OR NOT word MATCHES "^-")
    if(word MATCHES "^-D(.*)$")
      set(definition "${CMAKE_MATCH_1}")
    else()
      set(definition "${word}")
    endif()
    string(REGEX REPLACE "=.*$" "" name "${definition}")
    set(code "-D${definition}")
    if(name IN_LIST _CRUCIBLE_PER_BUILD_DEFINITIONS)
      set(code "")
    endif()
  else()
    foreach(prefix IN LISTS _CRUCIBLE_NOT_CODE_PREFIXES _CRUCIBLE_PER_BUILD_PREFIXES)
      string(FIND "${word}" "${prefix}" at)
      if(at EQUAL 0)
        set(code "")
        break()
      endif()
    endforeach()
  endif()
  set(${out} "${code}" PARENT_SCOPE)
endfunction()

# Sets OUT to the sorted code words of WORDS, each one time.
# Complexity: linear in the words, times the number of prefixes.
function(crucible_code_words out words)
  set(codes "")
  foreach(word IN LISTS words)
    crucible_code_word(code "${word}")
    if(NOT code STREQUAL "")
      list(APPEND codes "${code}")
    endif()
  endforeach()
  list(REMOVE_DUPLICATES codes)
  list(SORT codes)
  set(${out} "${codes}" PARENT_SCOPE)
endfunction()

# Sets OUT to at most four problems.  The first names the code words of
# BASE_WORDS that RELEASE_WORDS lacks.  The second names the flags of
# CRUCIBLE_RELEASE_CODE_FLAGS that RELEASE_WORDS lacks.  The third names the
# code words of RELEASE_WORDS that BASE_WORDS and CRUCIBLE_RELEASE_CODE_FLAGS
# lack.  The fourth names a release unit whose last fill word is not
# CRUCIBLE_RELEASE_FILL_FLAG: the compiler takes the last fill word, and the
# compare of the code words leaves the fill out, because the base unit of the
# preset ubsan-strict has the pattern fill.  BASE_WORDS are the words of a
# unit of the foundation library, and RELEASE_WORDS are the words of a unit
# that must compile the code of a Release build.  In a Debug build the base
# unit lacks
# CRUCIBLE_RELEASE_CODE_FLAGS, so the release unit must hold each flag of that
# list too.  NAME names the release unit in each problem.
# Complexity: quadratic in the code words, through IN_LIST.
function(crucible_code_flag_problems out name base_words release_words)
  crucible_code_words(base "${base_words}")
  crucible_code_words(release "${release_words}")
  set(missing_base "")
  foreach(code IN LISTS base)
    if(NOT code IN_LIST release)
      list(APPEND missing_base "${code}")
    endif()
  endforeach()
  set(missing_release "")
  foreach(code IN LISTS CRUCIBLE_RELEASE_CODE_FLAGS)
    if(NOT code IN_LIST release)
      list(APPEND missing_release "${code}")
    endif()
  endforeach()
  set(extra "")
  foreach(code IN LISTS release)
    if(NOT code IN_LIST base AND NOT code IN_LIST CRUCIBLE_RELEASE_CODE_FLAGS)
      list(APPEND extra "${code}")
    endif()
  endforeach()
  set(problems "")
  if(missing_base)
    list(JOIN missing_base " " words)
    string(CONCAT text "the unit of the foundation library compiles with ${words}, and ${name} does not.  Put each "
                       "flag in a list of cmake/CodeFlags.cmake, or add its class to that file when it does not "
                       "change the code")
    list(APPEND problems "${text}")
  endif()
  if(missing_release)
    list(JOIN missing_release " " words)
    string(CONCAT text "${name} compiles with no ${words} of CRUCIBLE_RELEASE_CODE_FLAGS.  Give the target the "
                       "flags through crucible_release_code_target()")
    list(APPEND problems "${text}")
  endif()
  if(extra)
    list(JOIN extra " " words)
    string(CONCAT text "${name} compiles with ${words}, and the unit of the foundation library does not.  Remove "
                       "each flag from the target, so that it compiles the code of a Release build")
    list(APPEND problems "${text}")
  endif()
  set(last_fill "")
  foreach(word IN LISTS release_words)
    if(word MATCHES "^-ftrivial-auto-var-init=")
      set(last_fill "${word}")
    endif()
  endforeach()
  if(NOT last_fill STREQUAL CRUCIBLE_RELEASE_FILL_FLAG)
    if(last_fill STREQUAL "")
      set(last_fill "no fill flag")
    endif()
    string(CONCAT text "${name} compiles with ${last_fill}, and a Release unit fills each local with no "
                       "initializer with zero.  Give the target ${CRUCIBLE_RELEASE_FILL_FLAG} through "
                       "crucible_release_code_target()")
    list(APPEND problems "${text}")
  endif()
  set(${out} "${problems}" PARENT_SCOPE)
endfunction()
