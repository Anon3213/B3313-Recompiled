# Writes the native names the load-time recompiler (src/main/live_recomp.cpp, CMakeLists.txt's A2AE_LIVE) links the
# game's code to, none of them read from a ROM:
# - LIVE_NATIVE(name): N64Recomp's reimplemented and ignored libultra functions (src/symbol_lists.cpp), whose
#   <name>_recomp the runtime defines. One the runtime lacks falls back, through the linker's /alternatename, to a
#   function that says so, as the game never calls most of them.
# Usage: cmake -DSYMBOL_LISTS=<symbol_lists.cpp> -DOUT=<file> -P live_links.cmake

# Sets `out` to the quoted names in symbol_lists.cpp's `set` (N64Recomp::<set> { "name", ... }).
function(names_in_set file set out)
    file(READ ${file} text)
    string(FIND "${text}" "N64Recomp::${set} {" start)
    if (start EQUAL -1)
        message(FATAL_ERROR "${file} has no ${set}")
    endif()
    string(SUBSTRING "${text}" ${start} -1 text)
    string(FIND "${text}" "};" end)
    string(SUBSTRING "${text}" 0 ${end} text)
    string(REGEX MATCHALL "\"[A-Za-z0-9_]+\"" quoted "${text}")
    string(REPLACE "\"" "" names "${quoted}")
    set(${out} ${names} PARENT_SCOPE)
endfunction()

names_in_set(${SYMBOL_LISTS} reimplemented_funcs reimplemented)
names_in_set(${SYMBOL_LISTS} ignored_funcs ignored)
set(natives ${reimplemented} ${ignored})
list(REMOVE_DUPLICATES natives)

set(text "// Written by live_links.cmake: do not edit.\n")
foreach (name IN LISTS natives)
    string(APPEND text "LIVE_NATIVE(${name})\n")
endforeach()
file(WRITE ${OUT}.new "${text}")
file(COPY_FILE ${OUT}.new ${OUT} ONLY_IF_DIFFERENT)
