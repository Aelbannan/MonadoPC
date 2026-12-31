# The game destroys objects by hand and reads their memory afterwards: MemManager looks for a region without a start
# address, which is what ~MemRegion left there. In C++ an object is gone after its destructor, so compilers may leave
# out what that writes last. GCC and Clang 23 do so.
#
# For all targets of this directory and those below. The unit test test_destructor_stores fails when the compiler
# leaves out such a write all the same, for example because it calls the option something else.
include(CheckCXXCompilerFlag)

if (MSVC)
    set(_monado_keep_stores_flag "/clang:-fno-lifetime-dse") # clang-cl; cl has no such option
    set(_monado_warnings_are_errors "/WX")
else ()
    set(_monado_keep_stores_flag "-fno-lifetime-dse")
    set(_monado_warnings_are_errors "-Werror")
endif ()

# Checked every time, not only once for each build directory: the compiler may have been updated since
unset(MONADO_HAS_NO_LIFETIME_DSE CACHE)
# Older versions of Clang only warn that they ignore the option, which not every CMake takes for a no
set(_monado_saved_required_flags "${CMAKE_REQUIRED_FLAGS}")
string(APPEND CMAKE_REQUIRED_FLAGS " ${_monado_warnings_are_errors}")
check_cxx_compiler_flag("${_monado_keep_stores_flag}" MONADO_HAS_NO_LIFETIME_DSE)
set(CMAKE_REQUIRED_FLAGS "${_monado_saved_required_flags}")
if (MONADO_HAS_NO_LIFETIME_DSE)
    add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:${_monado_keep_stores_flag}>")
endif ()
