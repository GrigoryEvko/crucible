# Toolchain-gcc16.cmake: find the patched GCC 16.2.1 and its libstdc++ 16.
#
# Crucible needs GCC 16.2.1 with the fixes in utils/toolchain/gcc/patches.
# `python3 utils/bin/setup gcc PREFIX` builds that compiler from the commit of
# the pin gcc of utils/pins.txt and the patches.  The location of the compiler is
# different on each machine, so this
# file finds it in the order below, and the preset gives no path.  Then the
# probes in cmake/PatchedGccProbe.cmake identify the compiler by what it does.
# A compiler that fails a probe stops the configure step.
#
# Resolution order (highest priority first):
#   1. CRUCIBLE_CXX           — full path to the g++ binary. The sibling tools
#                               (gcc, gcc-ar, gcc-nm, gcc-ranlib) and the lib
#                               prefix are derived from it. Use this when the
#                               binaries do not follow the <prefix>/usr/bin
#                               layout, or carry non-default names.
#   2. CRUCIBLE_GCC16_PREFIX  — install prefix; binaries are expected at
#                               <prefix>/usr/bin/{gcc-16p,g++-16p,...} and libs
#                               at <prefix>/usr/lib64.
#   3. $HOME/.local/gcc16-patched-p13 — the canonical dev-box default, the
#                               install of the first thirteen patches of
#                               utils/toolchain/gcc/patches.  It keeps
#                               `cmake --preset default` working verbatim with
#                               no environment setup on the reference machine.
#                               The name holds the count of the patches that
#                               change the compiler of the host, so a tree of an
#                               older patch set keeps its compiler.  The patch
#                               0014 changes only the BPF back end, which the
#                               compiler of the host does not hold.
#
# Override on another machine:
#   export CRUCIBLE_GCC16_PREFIX=/opt/gcc16-patched
#   # or, for a non-standard binary name / layout:
#   export CRUCIBLE_CXX=/opt/toolchains/gcc16/bin/g++
#
# A resolved-but-missing compiler is a hard configure error (so a bogus env var
# fails fast rather than silently falling back to a system compiler that cannot
# build the tree).

# --- 1. Resolve the C++ compiler --------------------------------------------
if(DEFINED ENV{CRUCIBLE_CXX} AND NOT "$ENV{CRUCIBLE_CXX}" STREQUAL "")
  set(_crucible_cxx "$ENV{CRUCIBLE_CXX}")
  # Derive prefix as the grandparent of the binary (<prefix>/usr/bin/g++ ->
  # <prefix>/usr -> ... but we only need the lib dir, computed below from the
  # binary's directory).
  get_filename_component(_crucible_bindir "${_crucible_cxx}" DIRECTORY)        # .../usr/bin
  get_filename_component(_crucible_usrdir "${_crucible_bindir}" DIRECTORY)     # .../usr
  get_filename_component(_crucible_prefix "${_crucible_usrdir}" DIRECTORY)     # ...
  # Sibling tool names follow the binary's own suffix convention. Extract
  # whatever trails "g++" in the compiler basename and reuse it for the gcc /
  # gcc-ar / gcc-nm / gcc-ranlib wrappers, so the chosen compiler picks its
  # matching toolchain wrappers:
  #   g++      -> gcc,     gcc-ar,     gcc-nm,     gcc-ranlib        (stock Fedora)
  #   g++-16p  -> gcc-16p, gcc-ar-16p, gcc-nm-16p, gcc-ranlib-16p    (patched build)
  #   g++-16   -> gcc-16,  gcc-ar-16,  gcc-nm-16,  gcc-ranlib-16     (versioned)
  # The gcc-ar/gcc-ranlib wrappers (not bare ar/ranlib) are mandatory: they load
  # the GCC LTO plugin, without which -flto=auto archives drop symbols.
  get_filename_component(_crucible_cxx_name "${_crucible_cxx}" NAME)           # e.g. g++-16p
  string(REGEX REPLACE "^g\\+\\+" "" _crucible_suffix "${_crucible_cxx_name}") # e.g. -16p / ""
  set(_crucible_cc     "${_crucible_bindir}/gcc${_crucible_suffix}")
  set(_crucible_ar     "${_crucible_bindir}/gcc-ar${_crucible_suffix}")
  set(_crucible_nm     "${_crucible_bindir}/gcc-nm${_crucible_suffix}")
  set(_crucible_ranlib "${_crucible_bindir}/gcc-ranlib${_crucible_suffix}")
else()
  # Prefix-based resolution (env var or canonical default).
  if(DEFINED ENV{CRUCIBLE_GCC16_PREFIX} AND NOT "$ENV{CRUCIBLE_GCC16_PREFIX}" STREQUAL "")
    set(_crucible_prefix "$ENV{CRUCIBLE_GCC16_PREFIX}")
  else()
    set(_crucible_prefix "$ENV{HOME}/.local/gcc16-patched-p13")
  endif()
  set(_crucible_bindir "${_crucible_prefix}/usr/bin")
  set(_crucible_cxx    "${_crucible_bindir}/g++-16p")
  set(_crucible_cc     "${_crucible_bindir}/gcc-16p")
  set(_crucible_ar     "${_crucible_bindir}/gcc-ar-16p")
  set(_crucible_nm     "${_crucible_bindir}/gcc-nm-16p")
  set(_crucible_ranlib "${_crucible_bindir}/gcc-ranlib-16p")
endif()

# --- 2. Hard-fail on a missing compiler -------------------------------------
if(NOT EXISTS "${_crucible_cxx}")
  message(FATAL_ERROR
    "Crucible toolchain: patched g++ not found at '${_crucible_cxx}'.\n"
    "Set CRUCIBLE_GCC16_PREFIX to the install prefix "
    "(<prefix>/usr/bin/g++-16p), or CRUCIBLE_CXX to the full g++ path. "
    "See cmake/Toolchain-gcc16.cmake for resolution order.")
endif()

# --- 3. Refuse a cache that keeps a different compiler ----------------------
# A build directory keeps the compiler of its first configure.  When the
# resolution above gives a different compiler, such as a new default prefix,
# the configure stops with the command that configures the directory again
# (cmake/StaleCompiler.cmake).
include("${CMAKE_CURRENT_LIST_DIR}/StaleCompiler.cmake")
crucible_refuse_stale_compilers("${_crucible_cxx}" "${_crucible_cc}")

# --- 4. Refuse a compiler that does not have each fix -----------------------
# CMake reads this file again in each try_compile project, with the same
# compiler.  The probes run only in the top project.  The root CMakeLists.txt
# makes the same call after project(), for a configure without this file.
# This call makes a bad compiler fail before CMake tests it.
if(NOT CMAKE_IN_TRY_COMPILE)
  include("${CMAKE_CURRENT_LIST_DIR}/PatchedGccProbe.cmake")
  crucible_patched_gcc_problem("${_crucible_cxx}" _crucible_gcc_problem)
  if(NOT _crucible_gcc_problem STREQUAL "")
    message(FATAL_ERROR "${_crucible_gcc_problem}")
  endif()
endif()

set(CMAKE_C_COMPILER   "${_crucible_cc}"     CACHE FILEPATH "Crucible patched gcc-16p")
set(CMAKE_CXX_COMPILER "${_crucible_cxx}"    CACHE FILEPATH "Crucible patched g++-16p")
# The patched g++ itself, also when -DCMAKE_CXX_COMPILER names a wrapper of it,
# such as the afl-g++-fast of `loop fuzz`.  The quarantine plugin loads into the
# cc1plus of this compiler, and utils/tools/quarantine/Quarantine.cmake builds
# the plugin with it (the compiler of the plugin).
set(CRUCIBLE_TOOLCHAIN_CXX "${_crucible_cxx}")
set(CMAKE_AR           "${_crucible_ar}"     CACHE FILEPATH "Crucible patched gcc-ar-16p")
set(CMAKE_NM           "${_crucible_nm}"     CACHE FILEPATH "Crucible patched gcc-nm-16p")
set(CMAKE_RANLIB       "${_crucible_ranlib}" CACHE FILEPATH "Crucible patched gcc-ranlib-16p")

# --- 5. Derive the rpath from the SAME prefix -------------------------------
# Binaries compiled with the patched tree link against its newer libstdc++.so.6,
# which is not on the system path. The rpath is derived from the resolved
# prefix so it always matches the compiler that produced the binary.
# `setup gcc` configures GCC with --prefix=<prefix>/usr, so the libraries of
# the compiler are in <prefix>/usr/lib64 only.  The root CMakeLists.txt gives
# each link the rpath (cmake/ToolchainRunPath.cmake).
include("${CMAKE_CURRENT_LIST_DIR}/ToolchainRunPath.cmake")
crucible_toolchain_run_path("${_crucible_prefix}" "${_crucible_prefix}/usr/lib64")
