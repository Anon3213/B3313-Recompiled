# B3313 Recompiled, a fork of sm64-recomp for B3313 A2AE: the recompiled game (RecompiledFuncs/ or RecompiledFuncsMP/,
# from tools/recomp_a2ae.sh), or with A2AE_LIVE none of it, recompiled from the player's ROM at load time; with
# a2ae.toml's hooks in it (src/game/hooks.cpp), and RecompFrontend's launcher and menus on RT64. No patches replace any
# of the game's functions. The target keeps upstream's name, SuperMario64Recompiled; the programs are named below
# (B3313LiveRecompiled and the others). Upstream's web build (emcmake cmake; tools/build_web.sh, docs/web.md) is not
# kept up for this fork.
cmake_minimum_required(VERSION 3.20)

# The C and C++ runtimes are linked into the program, in every target, the lib/ checkouts' included (their own
# cmake_minimum_required may leave CMP0091 unset, so its default is given), so that players need no Visual C++
# redistributable installed. Only the prebuilt dxcompiler.dll and dxil.dll still load the runtime's DLLs, which
# tools/pack_live.py puts beside the program.
set(CMAKE_POLICY_DEFAULT_CMP0091 NEW)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if (APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum OS X deployment version")
endif()

project(SuperMario64Recompiled LANGUAGES C CXX)
set(CMAKE_C_STANDARD 17)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if (CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC")
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wno-everything /W4")
endif()

# Opt out of constexpr mutex constructor on windows to prevent vcruntime mismatch crashes
if (WIN32)
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -D_DISABLE_CONSTEXPR_MUTEX_CONSTRUCTOR")
endif()

if (APPLE)
    enable_language(OBJC OBJCXX)
endif()

if (CMAKE_VERSION VERSION_GREATER_EQUAL "3.24.0")
    cmake_policy(SET CMP0135 NEW)
endif()

if (EMSCRIPTEN)
    # Threads are pthreads (SharedArrayBuffer), and the runtime ends a game thread by throwing. -msimd128 is the web's
    # -march=nehalem: wasm SIMD, which every browser with WebGPU has, for hlslpp's wasm backend and the
    # auto-vectorizer. -mtail-call is wasm's tail calls: with it the recompiled code's jumps to other functions are
    # return_calls (N64Recomp-web's RECOMP_TAIL_CALL), not calls that grow the stack (N64Recomp-browser's README, "What
    # the build needs").
    add_compile_options(-pthread -fwasm-exceptions -msimd128 -mtail-call)
    # With -msimd128 xxHash would take its NEON path through Emscripten's arm_neon.h, which it includes inside its
    # extern "C", where the C++ headers that reaches don't compile. XXH_HAS_INCLUDE is used for nothing else.
    add_compile_options("-DXXH_HAS_INCLUDE(x)=0")
    add_link_options(-pthread -fwasm-exceptions -mtail-call)
    # ccache when it is on PATH, hitting across checkouts (its header says how).
    include(${CMAKE_SOURCE_DIR}/lib/N64Recomp-browser/frontend/build_speed.cmake)
    # The shaders the page specializes at build time and builds before the game needs them, in sections: the boot's
    # before the first frame, each course's when it first draws (src/rt64_shaders.txt says how it was recorded).
    if (EXISTS ${CMAKE_SOURCE_DIR}/src/rt64_shaders.txt)
        set(RT64_PREBUILT_SHADER_LIST ${CMAKE_SOURCE_DIR}/src/rt64_shaders.txt)
    endif()
else()
    # The desktop build's compiles go through ccache when it is on PATH, so a new build dir or another checkout of the
    # same code compiles only what changed since a build here. CCACHE_BASEDIR, the checkout, makes its paths relative
    # and CCACHE_NOHASHDIR leaves the build dir out of what a compile is hashed by: without both, clang-cl's compiles
    # in one checkout hit nothing of another's. Debug info goes in each object (/Z7), since /Zi's shared PDB can't be
    # cached, so a hit's names the checkout that compiled it first. Precompiled headers (RmlUi's) are off: ccache can't
    # cache a file that includes one.
    find_program(CCACHE_PROGRAM ccache)
    if (CCACHE_PROGRAM AND NOT CMAKE_C_COMPILER_LAUNCHER)
        set(CMAKE_C_COMPILER_LAUNCHER ${CMAKE_COMMAND} -E env CCACHE_BASEDIR=${CMAKE_SOURCE_DIR} CCACHE_NOHASHDIR=1
            ${CCACHE_PROGRAM})
        set(CMAKE_CXX_COMPILER_LAUNCHER ${CMAKE_C_COMPILER_LAUNCHER})
        set(CMAKE_DISABLE_PRECOMPILE_HEADERS ON)
        foreach (flags C_FLAGS_DEBUG CXX_FLAGS_DEBUG C_FLAGS_RELWITHDEBINFO CXX_FLAGS_RELWITHDEBINFO)
            string(REPLACE "/Zi" "/Z7" CMAKE_${flags} "${CMAKE_${flags}}")
        endforeach()
    endif()
endif()

set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

set(RT64_STATIC TRUE)
set(RT64_SDL_WINDOW_VULKAN TRUE)
add_compile_definitions(HLSL_CPU)

if (WIN32 AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    # SDL 2.30's SDL_endian.h defines _m_prefetch, which clang declares as a builtin in prfchwintrin.h
    add_compile_definitions(__PRFCHWINTRIN_H)
endif()

# lib/rt64, lib/N64ModernRuntime and lib/RecompFrontend are upstream's, at the commits N64Recomp-browser's web forks
# are built on, with its patches/ applied if tools/build_n64recomp.sh hasn't already. The desktop build takes them too:
# the code the patched N64Recomp writes uses the patched recomp.h (RECOMP_TAIL_CALL), and the web support in them is
# behind __EMSCRIPTEN__.
include(${CMAKE_SOURCE_DIR}/lib/N64Recomp-browser/patches/apply.cmake)
n64recomp_browser_apply_patches(${CMAKE_SOURCE_DIR}/lib)

# The game's own changes to them, on top: runtime-patches/<project>-<n>-*.patch, in order of name (runtime-patches/README.md).
# One that comes out again is in already.
file(GLOB SM64_RUNTIME_PATCHES ${CMAKE_SOURCE_DIR}/runtime-patches/*.patch)
list(SORT SM64_RUNTIME_PATCHES)
foreach (patch IN LISTS SM64_RUNTIME_PATCHES)
    get_filename_component(name ${patch} NAME)
    string(REGEX REPLACE "-[0-9]+-.*" "" project ${name})
    execute_process(COMMAND git apply --whitespace=nowarn --reverse --check ${patch}
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}/lib/${project} RESULT_VARIABLE result OUTPUT_QUIET ERROR_QUIET)
    if (NOT result EQUAL 0)
        execute_process(COMMAND git apply --whitespace=nowarn ${patch}
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}/lib/${project} RESULT_VARIABLE result ERROR_VARIABLE error)
        if (NOT result EQUAL 0)
            message(FATAL_ERROR "${name} doesn't apply to lib/${project}:
${error}")
        endif()
        message(STATUS "Patched lib/${project} with ${name}")
    endif()
endforeach()

# And this fork's own edits after those: lib-patches/<project>.patch, a project's whole change beyond the patches above
# (lib-patches/README.md; tools/capture_lib_edits.py writes them), N64Recomp's in the runtime's checkout of it. One that
# comes out again is in already.
file(GLOB A2AE_LIB_PATCHES ${CMAKE_SOURCE_DIR}/lib-patches/*.patch)
list(SORT A2AE_LIB_PATCHES)
foreach (patch IN LISTS A2AE_LIB_PATCHES)
    get_filename_component(project ${patch} NAME_WE)
    if (project STREQUAL "N64Recomp")
        set(dir N64ModernRuntime/N64Recomp)
    elseif (project STREQUAL "plume" OR project STREQUAL "hlslpp")
        set(dir rt64/src/contrib/${project})
    else()
        set(dir ${project})
    endif()
    execute_process(COMMAND git apply --whitespace=nowarn --reverse --check ${patch}
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}/lib/${dir} RESULT_VARIABLE result OUTPUT_QUIET ERROR_QUIET)
    if (NOT result EQUAL 0)
        execute_process(COMMAND git apply --whitespace=nowarn ${patch}
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}/lib/${dir} RESULT_VARIABLE result ERROR_VARIABLE error)
        if (NOT result EQUAL 0)
            message(FATAL_ERROR "lib-patches/${project}.patch doesn't apply to lib/${dir}:
${error}")
        endif()
        message(STATUS "Patched lib/${dir} with lib-patches/${project}.patch")
    endif()
endforeach()

add_subdirectory(${CMAKE_SOURCE_DIR}/lib/rt64 ${CMAKE_BINARY_DIR}/rt64)

set(BUILD_SHARED_LIBS OFF)
add_subdirectory(${CMAKE_SOURCE_DIR}/lib/N64ModernRuntime)

if (EMSCRIPTEN)
    add_subdirectory(${CMAKE_SOURCE_DIR}/lib/N64Recomp-browser/frontend ${CMAKE_BINARY_DIR}/web_frontend)
    # fmt 11.1 (N64Recomp's) leans on <cstdlib> arriving through other headers, which Emscripten's libc++ doesn't do.
    target_compile_options(fmt PRIVATE -include cstdlib)
endif()

target_include_directories(rt64 PRIVATE ${CMAKE_BINARY_DIR}/rt64/src)

# A2AE_MULTIPLAYER builds for B3313 Extended Multiplayer's a2ae-multiplayer.z64 instead of plain A2AE: its code from
# RecompiledFuncsMP (tools/recomp_a2ae.sh mp) and a program of its own name. Build it in a build directory of its own.
option(A2AE_MULTIPLAYER "Build for the multiplayer ROM (a2ae-mp.toml)" OFF)
# A2AE_LIVE is the multiplayer build with none of the game's code in it, which plays each version's multiplayer ROM: it
# recompiles the code from the player's ROM when the game starts (src/main/live_recomp.cpp), with N64Recomp's live
# recompiler, from the version's <version>-mp.toml and its syms file, which the program reads from its working
# directory.
option(A2AE_LIVE "Build the multiplayer ROMs' program that recompiles their code at load time" OFF)
# A2AE_LIVE runs the audio microcode from RDRAM, where the game loaded it from the ROM, with an interpreter of its own
# (src/main/rsp_interpreter.cpp), so RSPRecomp's translation of it is not built in either. A2AE_RSP_CHECK builds it with
# that translation beside the interpreter, to compare the two: run with A2AE_RSP_CHECK=1 in the environment, every
# audio task runs both ways and the first byte that differs is reported. A test program only, never one to give out.
# Build it in a build directory of its own.
option(A2AE_RSP_CHECK "Build the load-time program with RSPRecomp's audio microcode beside the interpreter" OFF)
if (A2AE_RSP_CHECK)
    set(A2AE_LIVE ON)
endif()
if (A2AE_LIVE)
    set(A2AE_MULTIPLAYER ON)
endif()
if (A2AE_MULTIPLAYER)
    set(A2AE_FUNCS_DIR ${CMAKE_SOURCE_DIR}/RecompiledFuncsMP)
else()
    set(A2AE_FUNCS_DIR ${CMAKE_SOURCE_DIR}/RecompiledFuncs)
endif()

# RecompiledFuncs: the game's code, from N64Recomp a2ae.toml, and its audio microcode, from RSPRecomp aspMain.us.toml
# (tools/recompile.sh). A2AE_LIVE builds neither (A2AE_RSP_CHECK builds the microcode through
# src/main/rsp_check_recompiled.cpp). The block inside is upstream's, left at its indentation so that its lines stay
# upstream's.
if (NOT A2AE_LIVE)
add_library(RecompiledFuncs STATIC)

target_compile_options(RecompiledFuncs PRIVATE
    -fno-strict-aliasing
    -Wno-unused-variable
    -Wno-implicit-function-declaration
)
# The microcode's vector unit (librecomp's rsp_vu_impl.hpp) uses SSE4.1 on x86-64, as the program does.
if (CMAKE_SIZEOF_VOID_P EQUAL 8 AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|amd64|AMD64")
    target_compile_options(RecompiledFuncs PRIVATE -march=nehalem)
endif()
# A call to an undeclared function links to a trap in WebAssembly, so it is an error there (N64Recomp-web's funcs.h
# declares every function the recompiled code calls).
if (EMSCRIPTEN)
    target_compile_options(RecompiledFuncs PRIVATE -Werror=implicit-function-declaration)
endif()

target_include_directories(RecompiledFuncs PRIVATE
    ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_SOURCE_DIR}/lib/N64ModernRuntime/ultramodern/include
    ${CMAKE_SOURCE_DIR}/lib/N64ModernRuntime/librecomp/include
    ${CMAKE_SOURCE_DIR}/lib/N64ModernRuntime/N64Recomp/include
)

file(GLOB FUNC_C_SOURCES ${A2AE_FUNCS_DIR}/*.c)
file(GLOB FUNC_CXX_SOURCES ${A2AE_FUNCS_DIR}/*.cpp)
target_sources(RecompiledFuncs PRIVATE ${FUNC_C_SOURCES} ${FUNC_CXX_SOURCES})
# The audio microcode is vanilla's in both builds, and aspMain.us.toml writes it into RecompiledFuncs only.
if (A2AE_MULTIPLAYER)
    target_sources(RecompiledFuncs PRIVATE ${CMAKE_SOURCE_DIR}/RecompiledFuncs/aspMain_rsp.cpp)
endif()
endif()

add_executable(SuperMario64Recompiled)

target_sources(SuperMario64Recompiled PRIVATE
    ${CMAKE_SOURCE_DIR}/src/main/main.cpp
    ${CMAKE_SOURCE_DIR}/src/main/games.cpp
    ${CMAKE_SOURCE_DIR}/src/main/register_overlays.cpp
    ${CMAKE_SOURCE_DIR}/src/game/config.cpp
    ${CMAKE_SOURCE_DIR}/src/game/recomp_api.cpp
    ${CMAKE_SOURCE_DIR}/src/game/hooks.cpp
    ${CMAKE_SOURCE_DIR}/src/game/hires_font.cpp
    ${CMAKE_SOURCE_DIR}/src/game/view_hooks.cpp
    ${CMAKE_SOURCE_DIR}/src/game/sound_hooks.cpp
    ${CMAKE_SOURCE_DIR}/src/game/rumble_hooks.cpp
    ${CMAKE_SOURCE_DIR}/src/game/camera_hooks.cpp
    ${CMAKE_SOURCE_DIR}/lib/xbrz/xbrz.cpp
)
if (A2AE_MULTIPLAYER)
    target_compile_definitions(SuperMario64Recompiled PRIVATE A2AE_MULTIPLAYER)
    # A version's multiplayer ROM's XXH3, from <version>-mp.toml's [rom] table, which tools/recomp_a2ae.sh writes from
    # the ROM, as <VERSION>_MP_ROM_HASH (src/main/games.cpp); the load-time build refuses .toml files of another ROM.
    function(define_rom_hash version)
        set(config ${CMAKE_SOURCE_DIR}/${version}-mp.toml)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${config})
        file(STRINGS ${config} xxh3 REGEX "^xxh3 = \"[0-9a-f]+\"$")
        string(REGEX REPLACE "^xxh3 = \"([0-9a-f]+)\"$" "\\1" xxh3 "${xxh3}")
        string(LENGTH "${xxh3}" xxh3_length)
        if (NOT xxh3_length EQUAL 16)
            message(FATAL_ERROR "${version}-mp.toml has no [rom] table with one xxh3 (tools/recomp_a2ae.sh writes it)")
        endif()
        string(TOUPPER ${version} name)
        target_compile_definitions(SuperMario64Recompiled PRIVATE ${name}_MP_ROM_HASH=0x${xxh3}ULL)
    endfunction()
    # The ahead-of-time program plays A2AE alone, whose code it is built with; the load-time one every version.
    define_rom_hash(a2ae)
    if (A2AE_LIVE)
        define_rom_hash(v102h3)
        define_rom_hash(v102h3ua)
    endif()
    set_target_properties(SuperMario64Recompiled PROPERTIES OUTPUT_NAME B3313MultiplayerRecompiled)
endif()
if (A2AE_LIVE)
    # The recompiler, N64Recomp's configuration reader (built only into its command line otherwise), and the names the
    # recompiled code is linked to by (live_links.cmake).
    add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/live_links.inl
        COMMAND ${CMAKE_COMMAND}
            -DSYMBOL_LISTS=${CMAKE_SOURCE_DIR}/lib/N64ModernRuntime/N64Recomp/src/symbol_lists.cpp
            -DOUT=${CMAKE_BINARY_DIR}/live_links.inl
            -P ${CMAKE_SOURCE_DIR}/live_links.cmake
        DEPENDS ${CMAKE_SOURCE_DIR}/live_links.cmake
            ${CMAKE_SOURCE_DIR}/lib/N64ModernRuntime/N64Recomp/src/symbol_lists.cpp
        COMMENT "Writing live_links.inl from N64Recomp's symbol lists"
    )
    target_sources(SuperMario64Recompiled PRIVATE
        ${CMAKE_SOURCE_DIR}/src/main/live_recomp.cpp
        ${CMAKE_SOURCE_DIR}/lib/N64ModernRuntime/N64Recomp/src/config.cpp
        ${CMAKE_BINARY_DIR}/live_links.inl
    )
    target_include_directories(SuperMario64Recompiled PRIVATE ${CMAKE_SOURCE_DIR}/lib/N64ModernRuntime/N64Recomp/src
        ${CMAKE_BINARY_DIR})
    target_link_libraries(SuperMario64Recompiled PRIVATE LiveRecomp N64Recomp fmt tomlplusplus::tomlplusplus)
    # Lua mods (src/lua): scripts written for sm64coopdx's Lua API, run by Lua 5.3, the version sm64coopdx has,
    # built as sm64coopdx builds it (with 5.2's names kept). Its command line programs are left out.
    file(GLOB LUA_SOURCES ${CMAKE_SOURCE_DIR}/third_party/lua/src/*.c)
    list(FILTER LUA_SOURCES EXCLUDE REGEX "/(lua|luac)\\.c$")
    # Built as C++, as Lua allows: a Lua error is then a C++ exception, which runs the destructors of this program's
    # functions it passes through (one puts the game's registers back), where C's longjmp would skip them.
    set_source_files_properties(${LUA_SOURCES} PROPERTIES LANGUAGE CXX)
    add_library(lua STATIC ${LUA_SOURCES})
    target_compile_definitions(lua PUBLIC LUA_COMPAT_5_2)
    target_include_directories(lua PUBLIC ${CMAKE_SOURCE_DIR}/third_party/lua/src)
    target_sources(SuperMario64Recompiled PRIVATE
        ${CMAKE_SOURCE_DIR}/src/lua/lua_mods.cpp
        ${CMAKE_SOURCE_DIR}/src/lua/game_font.cpp
        ${CMAKE_SOURCE_DIR}/src/lua/lua_draw.cpp
        ${CMAKE_SOURCE_DIR}/src/lua/lua_modlist.cpp
        ${CMAKE_SOURCE_DIR}/src/lua/lua_overlay.cpp
        ${CMAKE_SOURCE_DIR}/src/lua/lua_menu.cpp
        ${CMAKE_SOURCE_DIR}/src/lua/start_menu.cpp
        ${CMAKE_SOURCE_DIR}/src/lua/lua_net.cpp
        ${CMAKE_SOURCE_DIR}/src/lua/lua_theme.cpp
        ${CMAKE_SOURCE_DIR}/src/lua/menu_font.cpp
        ${CMAKE_SOURCE_DIR}/src/lua/sha256.cpp)
    target_include_directories(SuperMario64Recompiled PRIVATE ${CMAKE_SOURCE_DIR}/src/lua)
    target_link_libraries(SuperMario64Recompiled PRIVATE lua)
    target_compile_definitions(SuperMario64Recompiled PRIVATE A2AE_LIVE)
    set_target_properties(SuperMario64Recompiled PROPERTIES OUTPUT_NAME B3313LiveRecompiled)
    # The audio microcode's interpreter, which calls librecomp's vector unit (rsp_vu_impl.hpp) as the recompiled
    # microcode does, so it is built for SSE4.1 as RecompiledFuncs is.
    target_sources(SuperMario64Recompiled PRIVATE ${CMAKE_SOURCE_DIR}/src/main/rsp_interpreter.cpp)
    target_compile_definitions(SuperMario64Recompiled PRIVATE A2AE_RSP_INTERPRETER)
    if (CMAKE_SIZEOF_VOID_P EQUAL 8 AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|amd64|AMD64")
        set_source_files_properties(${CMAKE_SOURCE_DIR}/src/main/rsp_interpreter.cpp PROPERTIES
            COMPILE_OPTIONS -march=nehalem)
    endif()
    if (A2AE_RSP_CHECK)
        # RSPRecomp's translation of the vanilla ROM's aspMain, to compare the interpreter with
        target_sources(SuperMario64Recompiled PRIVATE ${CMAKE_SOURCE_DIR}/src/main/rsp_check_recompiled.cpp)
        if (CMAKE_SIZEOF_VOID_P EQUAL 8 AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|amd64|AMD64")
            set_source_files_properties(${CMAKE_SOURCE_DIR}/src/main/rsp_check_recompiled.cpp PROPERTIES
                COMPILE_OPTIONS -march=nehalem)
        endif()
        target_compile_definitions(SuperMario64Recompiled PRIVATE A2AE_RSP_CHECK)
        set_target_properties(SuperMario64Recompiled PROPERTIES OUTPUT_NAME B3313LiveRspCheck)
    endif()
endif()

target_include_directories(SuperMario64Recompiled PRIVATE
    ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_SOURCE_DIR}/lib/N64ModernRuntime/N64Recomp/include
    ${CMAKE_SOURCE_DIR}/lib/N64ModernRuntime/thirdparty
    ${CMAKE_SOURCE_DIR}/lib/N64ModernRuntime/thirdparty/sse2neon
    ${CMAKE_SOURCE_DIR}/lib/rt64/src/contrib
    ${CMAKE_SOURCE_DIR}/lib/rt64/src/contrib/hlslpp/include
    ${CMAKE_SOURCE_DIR}/lib/rt64/src/contrib/dxc/inc
    ${CMAKE_SOURCE_DIR}/lib/rt64/src
    ${CMAKE_SOURCE_DIR}/lib/rt64/src/rhi
    ${CMAKE_SOURCE_DIR}/lib/rt64/src/render
    ${CMAKE_SOURCE_DIR}/lib/RecompFrontend/recompinput/include
    ${CMAKE_SOURCE_DIR}/lib/RecompFrontend/recompui/include
    ${CMAKE_SOURCE_DIR}/lib/RecompFrontend/recompui/src
    ${CMAKE_SOURCE_DIR}/lib/rt64/src/contrib/nativefiledialog-extended/src/include
    ${CMAKE_CURRENT_BINARY_DIR}
)

# The launcher's thumbnail (icons/512.png, drawn by tools/icon.py from icons/icon.svg): no art from the game.
add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/icon_bytes.c ${CMAKE_CURRENT_BINARY_DIR}/icon_bytes.h
    COMMAND file_to_c ${CMAKE_SOURCE_DIR}/icons/512.png icon_bytes ${CMAKE_CURRENT_BINARY_DIR}/icon_bytes.c ${CMAKE_CURRENT_BINARY_DIR}/icon_bytes.h
    DEPENDS ${CMAKE_SOURCE_DIR}/icons/512.png
)

target_sources(SuperMario64Recompiled PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/icon_bytes.c)

if (CMAKE_SIZEOF_VOID_P EQUAL 8 AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|amd64|AMD64")
    target_compile_options(SuperMario64Recompiled PRIVATE
        -march=nehalem
        -fno-strict-aliasing
        -fms-extensions
    )
else()
    target_compile_options(SuperMario64Recompiled PRIVATE
        -fno-strict-aliasing
        -fms-extensions
    )
endif()

if (MSVC)
    # Disable identical code folding, since this breaks mod function patching as multiple functions can get merged into one.
    target_link_options(SuperMario64Recompiled PRIVATE /OPT:NOICF)
endif()

if (WIN32)
    include(FetchContent)

    # The release's SHA-256 as GitHub publishes it, checked for the default version alone.
    if (DEFINED ENV{SDL2_VERSION})
        set(SDL2_VERSION $ENV{SDL2_VERSION})
        set(SDL2_HASH "")
    else()
        set(SDL2_VERSION "2.32.10")
        set(SDL2_HASH URL_HASH SHA256=af347939395a58b365846aaea27391e69f9ec9d4dd650d6ac40802159b418a6e)
    endif()

    FetchContent_Declare(
        sdl2
        URL https://github.com/libsdl-org/SDL/releases/download/release-${SDL2_VERSION}/SDL2-devel-${SDL2_VERSION}-VC.zip
        ${SDL2_HASH}
    )
    FetchContent_MakeAvailable(sdl2)
    target_include_directories(SuperMario64Recompiled PRIVATE
        ${sdl2_SOURCE_DIR}/include
    )
    target_link_directories(SuperMario64Recompiled PRIVATE
        ${sdl2_SOURCE_DIR}/lib/x64
    )

    add_custom_command(TARGET SuperMario64Recompiled POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${sdl2_SOURCE_DIR}/lib/x64/SDL2.dll"
            "${CMAKE_SOURCE_DIR}/lib/rt64/src/contrib/dxc/bin/x64/dxil.dll"
            "${CMAKE_SOURCE_DIR}/lib/rt64/src/contrib/dxc/bin/x64/dxcompiler.dll"
            $<TARGET_FILE_DIR:SuperMario64Recompiled>)

    # A dev build (Debug, RelWithDebInfo) opens a console beside the window for its log; Release, which
    # tools/release.sh builds for players, is a windowed program only.
    set_target_properties(
        SuperMario64Recompiled
        PROPERTIES
            LINK_FLAGS_DEBUG "/SUBSYSTEM:CONSOLE"
            LINK_FLAGS_RELEASE "/SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup"
            LINK_FLAGS_RELWITHDEBINFO "/SUBSYSTEM:CONSOLE"
            LINK_FLAGS_MINSIZEREL "/SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup"
    )

    target_sources(SuperMario64Recompiled PRIVATE ${CMAKE_SOURCE_DIR}/icons/app.rc)
    # Dbghelp: the crash dump (catch_crashes in src/main/main.cpp).
    target_link_libraries(SuperMario64Recompiled PRIVATE SDL2 Winmm.lib Dbghelp.lib Ws2_32.lib)
    add_compile_definitions(NOMINMAX)
endif()

if (APPLE)
    find_package(SDL2 REQUIRED)
    target_include_directories(SuperMario64Recompiled PRIVATE ${SDL2_INCLUDE_DIRS})

    set(CMAKE_THREAD_PREFER_PTHREAD TRUE)
    set(THREADS_PREFER_PTHREAD_FLAG TRUE)
    find_package(Threads REQUIRED)

    target_link_libraries(SuperMario64Recompiled PRIVATE ${CMAKE_DL_LIBS} Threads::Threads SDL2::SDL2)
endif()

if (CMAKE_SYSTEM_NAME MATCHES "Linux")
    find_package(SDL2 REQUIRED)
    add_compile_definitions("PLUME_SDL_VULKAN_ENABLED")
    add_compile_definitions("RT64_SDL_WINDOW_VULKAN")
    target_include_directories(SuperMario64Recompiled PRIVATE ${SDL2_INCLUDE_DIRS})

    find_package(Freetype REQUIRED)
    include_directories(${FREETYPE_LIBRARIES})
    target_link_libraries(SuperMario64Recompiled PRIVATE ${FREETYPE_LIBRARIES} SDL2::SDL2)

    set(CMAKE_THREAD_PREFER_PTHREAD TRUE)
    set(THREADS_PREFER_PTHREAD_FLAG TRUE)
    find_package(Threads REQUIRED)

    target_link_libraries(SuperMario64Recompiled PRIVATE "-latomic -static-libstdc++" ${CMAKE_DL_LIBS} Threads::Threads)
    # The window's icon, built in (SDL_SetWindowIcon in src/main/main.cpp).
    add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/window_icon_bmp.c ${CMAKE_CURRENT_BINARY_DIR}/window_icon_bmp.h
        COMMAND file_to_c ${CMAKE_SOURCE_DIR}/icons/icon.bmp window_icon_bmp
            ${CMAKE_CURRENT_BINARY_DIR}/window_icon_bmp.c ${CMAKE_CURRENT_BINARY_DIR}/window_icon_bmp.h
        DEPENDS ${CMAKE_SOURCE_DIR}/icons/icon.bmp file_to_c
    )
    target_sources(SuperMario64Recompiled PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/window_icon_bmp.c)
endif()

# dxc, for recompui's shaders
set(DXC_COMMON_OPTS "-I${PROJECT_SOURCE_DIR}/src")
set(DXC_DXIL_OPTS "-Wno-ignored-attributes")
set(DXC_SPV_OPTS "-spirv" "-fspv-target-env=vulkan1.0" "-fvk-use-dx-layout")
set(DXC_PS_OPTS "${DXC_COMMON_OPTS}" "-E" "PSMain" "-T ps_6_0" "-D DYNAMIC_RENDER_PARAMS")
set(DXC_VS_OPTS "${DXC_COMMON_OPTS}" "-E" "VSMain" "-T vs_6_0" "-D DYNAMIC_RENDER_PARAMS" "-fvk-invert-y")
set(DXC_CS_OPTS "${DXC_COMMON_OPTS}" "-E" "CSMain" "-T cs_6_0")
set(DXC_GS_OPTS "${DXC_COMMON_OPTS}" "-E" "GSMain" "-T gs_6_0")
set(DXC_RT_OPTS "${DXC_COMMON_OPTS}" "-D" "RT_SHADER" "-T" "lib_6_3" "-fspv-target-env=vulkan1.1spirv1.4" "-fspv-extension=SPV_KHR_ray_tracing" "-fspv-extension=SPV_EXT_descriptor_indexing")

if (CMAKE_HOST_WIN32)
    set(DXC "${PROJECT_SOURCE_DIR}/lib/rt64/src/contrib/dxc/bin/x64/dxc.exe")
elseif (CMAKE_HOST_APPLE)
    # Apple's binary is universal, so it'll work on both x86_64 and arm64
    set(DXC "DYLD_LIBRARY_PATH=${PROJECT_SOURCE_DIR}/lib/rt64/src/contrib/dxc/lib/arm64" "${PROJECT_SOURCE_DIR}/lib/rt64/src/contrib/dxc/bin/arm64/dxc-macos")
elseif (CMAKE_HOST_SYSTEM_PROCESSOR MATCHES "x86_64|amd64|AMD64")
    set(DXC "LD_LIBRARY_PATH=${PROJECT_SOURCE_DIR}/lib/rt64/src/contrib/dxc/lib/x64" "${PROJECT_SOURCE_DIR}/lib/rt64/src/contrib/dxc/bin/x64/dxc-linux")
else()
    set(DXC "LD_LIBRARY_PATH=${PROJECT_SOURCE_DIR}/lib/rt64/src/contrib/dxc/lib/arm64" "${PROJECT_SOURCE_DIR}/lib/rt64/src/contrib/dxc/bin/arm64/dxc-linux")
endif()

set(RECOMP_FRONTEND_N64MODERNRUNTIME_PATH ${CMAKE_SOURCE_DIR}/lib/N64ModernRuntime)
set(RECOMP_FRONTEND_RT64_PATH ${CMAKE_SOURCE_DIR}/lib/rt64)
add_subdirectory(${CMAKE_SOURCE_DIR}/lib/RecompFrontend)

if (TARGET RecompiledFuncs)
    target_link_libraries(SuperMario64Recompiled PRIVATE RecompiledFuncs)
endif()
target_link_libraries(SuperMario64Recompiled PRIVATE
    recompui
    recompinput
    librecomp
    ultramodern
    rt64
)

if (EMSCRIPTEN)
    # The page (lib/N64Recomp-browser/frontend), with the menus' fonts and icons and the controller mappings in its .data
    # file. No ROM: the player picks theirs in the launcher, and it stays in the browser.
    n64recomp_browser_frontend_page(SuperMario64Recompiled)
    target_link_options(SuperMario64Recompiled PRIVATE
        "SHELL:--preload-file ${CMAKE_SOURCE_DIR}/assets@/assets"
        "SHELL:--preload-file ${CMAKE_SOURCE_DIR}/recompcontrollerdb.txt@/recompcontrollerdb.txt")
else()
    target_link_libraries(SuperMario64Recompiled PRIVATE nfd)
endif()

set_property(TARGET SuperMario64Recompiled PROPERTY VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
