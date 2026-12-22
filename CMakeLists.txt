# MS-DOS Player
#
# One build for every platform and compiler:
#
#   cmake -B build                      # Release by default
#   cmake --build build -j
#
# Presets cover the usual setups (cmake --list-presets): native POSIX,
# Visual Studio (Win32/x64), and MinGW-w64 cross builds from Linux.
#
# Options
#   MSDOS_CPUS        CPU variants to build, e.g. "i286;i386", or "all".
#                     Each variant is its own executable, msdos_<cpu>.
#   MSDOS_IA32        also build msdos_ia32 (Neko Project 21/W CPU core, ON)
#   MSDOS_NTVDM       build the ntvdm helper (32-bit Windows only)
#   MSDOS_WINDOW      SDL2: window for graphics/text modes and audio (AUTO, ON, OFF)
#   MSDOS_DEBUGGER    built-in debugger (USE_DEBUGGER)
#   MSDOS_DEBUG_LOG   debug log (ENABLE_DEBUG_LOG)

cmake_minimum_required(VERSION 3.16)

project(msdos_player LANGUAGES C CXX)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
	set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# ---------------------------------------------------------------------------
# options
# ---------------------------------------------------------------------------

set(MSDOS_ALL_CPUS
	i86 i186 v30 i286 i386 i486
	pentium mediagx pentium_pro pentium_mmx pentium2 pentium3 pentium4)
set(MSDOS_CPUS "i86;v30;i286;i386;i486" CACHE STRING
	"CPU variants to build (${MSDOS_ALL_CPUS}), or 'all'")
if(MSDOS_CPUS STREQUAL "all")
	set(_cpus ${MSDOS_ALL_CPUS})
else()
	set(_cpus ${MSDOS_CPUS})
endif()

option(MSDOS_IA32 "Build msdos_ia32 with the Neko Project 21/W CPU core" ON)
set(MSDOS_WINDOW AUTO CACHE STRING "SDL2: window for graphics/text modes and audio (AUTO, ON, OFF)")
option(MSDOS_SDL2_STATIC "Windows: link SDL2 statically where the package offers it (one msdos.exe, no SDL2.dll)" ON)
set_property(CACHE MSDOS_WINDOW PROPERTY STRINGS AUTO ON OFF)
option(MSDOS_DEBUGGER "Build with the built-in debugger" OFF)
option(MSDOS_DEBUG_LOG "Build with the debug log" OFF)

# Speed. The CPU cores are interpreters, so the compiler matters: link-time
# optimisation lets it inline across files, and profile-guided optimisation
# lays out the instruction handlers by how often a real run uses them.
# tools/pgo-build.sh runs the whole GENERATE, train, USE cycle.
option(MSDOS_LTO "Release builds: link-time optimisation where the compiler supports it" ON)
set(MSDOS_PGO OFF CACHE STRING
	"Profile-guided optimisation: OFF, GENERATE (instrumented build to train) or USE (build from the training profile)")
set_property(CACHE MSDOS_PGO PROPERTY STRINGS OFF GENERATE USE)
set(MSDOS_PGO_DIR "${CMAKE_BINARY_DIR}/pgo" CACHE PATH
	"Profile-guided optimisation: where training writes the profile and USE reads it")
if(NOT MSDOS_PGO MATCHES "^(OFF|GENERATE|USE)$")
	message(FATAL_ERROR "MSDOS_PGO must be OFF, GENERATE or USE, not '${MSDOS_PGO}'")
endif()

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

# ---------------------------------------------------------------------------
# target platform
#
# Decided by the compiler, not by CMake's idea of the host: CMake from the
# MSYS2 "MSYS" environment reports CMAKE_SYSTEM_NAME=MSYS (WIN32 unset) even
# when it drives a MinGW compiler that builds native Windows programs.
# ---------------------------------------------------------------------------

include(CheckCSourceCompiles)
if(WIN32 OR MSVC)
	set(MSDOS_WIN32 ON)
else()
	check_c_source_compiles("#ifndef _WIN32\n#error not Windows\n#endif\nint main(void) { return 0; }" MSDOS_WIN32)
endif()
if(MSDOS_WIN32 AND NOT MSVC)
	set(MSDOS_MINGW ON)
endif()

# MSYS2's own gcc (/usr/bin/gcc, target x86_64-pc-msys) and Cygwin's build
# programs that need msys-2.0.dll / cygwin1.dll and see a POSIX world, not
# native Windows ones. It is easy to pick up by accident from a CLANG64 or
# MINGW64 shell when that environment's toolchain is not installed.
if(NOT MSDOS_WIN32)
	check_c_source_compiles("#ifndef __CYGWIN__\n#error no\n#endif\nint main(void) { return 0; }" MSDOS_CYGWIN_RUNTIME)
endif()
option(MSDOS_ALLOW_CYGWIN "Allow building against the Cygwin/MSYS runtime (POSIX layer, unsupported)" OFF)
if(MSDOS_CYGWIN_RUNTIME AND NOT MSDOS_ALLOW_CYGWIN)
	message(FATAL_ERROR
		"${CMAKE_CXX_COMPILER} (${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}) targets the Cygwin/MSYS runtime, "
		"not native Windows. In MSYS2 install and use the toolchain of the environment you are in, e.g. for CLANG64:\n"
		"  pacman -S mingw-w64-clang-x86_64-toolchain mingw-w64-clang-x86_64-cmake mingw-w64-clang-x86_64-ninja\n"
		"(MINGW64: mingw-w64-x86_64-..., UCRT64: mingw-w64-ucrt-x86_64-...), check that 'which cmake gcc clang' "
		"points into /clang64/bin (or /mingw64/bin, /ucrt64/bin) rather than /usr/bin, and configure a fresh build "
		"directory. Pass -DMSDOS_ALLOW_CYGWIN=ON to build the POSIX version against the Cygwin runtime anyway.")
endif()
if(MSDOS_WIN32)
	check_c_source_compiles("#ifdef _WIN64\n#error 64-bit\n#endif\nint main(void) { return 0; }" MSDOS_WIN32_X86)
endif()
option(MSDOS_NTVDM "Build the ntvdm helper (32-bit Windows only)" ${MSDOS_WIN32_X86})

# ---------------------------------------------------------------------------
# flags shared by every target
# ---------------------------------------------------------------------------

add_library(msdos_options INTERFACE)
target_include_directories(msdos_options INTERFACE ${CMAKE_SOURCE_DIR})
target_compile_definitions(msdos_options INTERFACE _MBCS
	$<$<CONFIG:Debug>:_DEBUG>
	$<$<NOT:$<CONFIG:Debug>>:NDEBUG>
	$<$<BOOL:${MSDOS_DEBUGGER}>:USE_DEBUGGER>
	$<$<BOOL:${MSDOS_DEBUG_LOG}>:ENABLE_DEBUG_LOG>)

if(MSVC)
	# static runtime, as the Visual Studio projects used
	set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
	target_compile_definitions(msdos_options INTERFACE WIN32 _CONSOLE _CRT_SECURE_NO_WARNINGS)
	target_compile_options(msdos_options INTERFACE /W3 /bigobj /wd4996 /wd4244 /wd4267 /wd4018
		$<$<NOT:$<CONFIG:Debug>>:/GF /Gy /Oi /GS- /guard:cf->)
else()
	# MinGW's CRT only provides the MBCS _tcs* functions through this mapping
	target_compile_definitions(msdos_options INTERFACE _MT _MB_MAP_DIRECT)
	target_compile_options(msdos_options INTERFACE
		-fno-strict-aliasing
		$<$<COMPILE_LANGUAGE:CXX>:-fpermissive>
		-Wall -Wno-unused-variable -Wno-unused-but-set-variable -Wno-unused-function
		-Wno-sign-compare -Wno-multichar -Wno-unknown-pragmas -Wno-parentheses
		-Wno-misleading-indentation -Wno-format-overflow -Wno-format-truncation
		-Wno-comment -Wno-switch -Wno-unused-result -Wno-stringop-truncation
		$<$<COMPILE_LANGUAGE:CXX>:-Wno-write-strings -Wno-narrowing -Wno-class-memaccess>)
	if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
		target_compile_options(msdos_options INTERFACE -Wno-unknown-warning-option)
	endif()
endif()

# link-time optimisation (Release-type builds; PGO with MSVC needs it anyway)
if(MSDOS_LTO OR (MSVC AND NOT MSDOS_PGO STREQUAL "OFF"))
	include(CheckIPOSupported)
	check_ipo_supported(RESULT _ipo OUTPUT _ipo_why LANGUAGES C CXX)
	if(_ipo)
		set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
		set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO ON)
		set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_MINSIZEREL ON)
		if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
			add_link_options($<$<NOT:$<CONFIG:Debug>>:-flto=auto>)	# LTO in parallel
		endif()
	else()
		message(STATUS "Link-time optimisation not available: ${_ipo_why}")
	endif()
endif()

# profile-guided optimisation, per executable: each one is trained and
# optimised from its own profile, in MSDOS_PGO_DIR/<name>
function(msdos_pgo name)
	set(_dir "${MSDOS_PGO_DIR}/${name}")
	# MSVC: a trained program writes <name>!N.pgc next to itself, and
	# /USEPROFILE merges those found beside the .pgd: keep the .pgd there
	set(_pgd "$<TARGET_FILE_DIR:${name}>/${name}.pgd")
	if(MSDOS_PGO STREQUAL "GENERATE")
		if(NOT MSVC)
			file(MAKE_DIRECTORY "${_dir}")
		endif()
		if(MSVC)
			target_link_options(${name} PRIVATE /LTCG "/GENPROFILE:PGD=${_pgd}")
		elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
			target_compile_options(${name} PRIVATE "-fprofile-generate=${_dir}")
			target_link_options(${name} PRIVATE "-fprofile-generate=${_dir}")
		else()
			# the emulator has threads: keep the counters atomic
			target_compile_options(${name} PRIVATE "-fprofile-generate=${_dir}" -fprofile-update=prefer-atomic)
			target_link_options(${name} PRIVATE "-fprofile-generate=${_dir}")
		endif()
	elseif(MSDOS_PGO STREQUAL "USE")
		if(MSVC)
			target_link_options(${name} PRIVATE /LTCG "/USEPROFILE:PGD=${_pgd}")
		elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
			# llvm-profdata merge -o <dir>/<name>.profdata <dir>/*.profraw
			target_compile_options(${name} PRIVATE "-fprofile-use=${_dir}/${name}.profdata"
				-Wno-profile-instr-unprofiled -Wno-profile-instr-out-of-date)
			target_link_options(${name} PRIVATE "-fprofile-use=${_dir}/${name}.profdata")
		else()
			# code the training did not reach is still optimised normally
			target_compile_options(${name} PRIVATE "-fprofile-use=${_dir}" -fprofile-partial-training
				-Wno-missing-profile)
			target_link_options(${name} PRIVATE "-fprofile-use=${_dir}")
		endif()
	endif()
endfunction()

# ---------------------------------------------------------------------------
# platform layer
# ---------------------------------------------------------------------------

if(MSDOS_WIN32)
	# Neko Project 21/W printer emulation (Windows spooler)
	file(GLOB_RECURSE MSDOS_PRINT_SOURCES CONFIGURE_DEPENDS
		${CMAKE_SOURCE_DIR}/np21_print/*.cpp)

	add_library(msdos_platform INTERFACE)
	target_link_libraries(msdos_platform INTERFACE
		winmm psapi wsock32 mpr gdi32 user32 uuid setupapi winspool)
	# as the old projects linked: fixed base, large-address-aware on x86
	if(MSVC)
		target_link_options(msdos_platform INTERFACE /DYNAMICBASE:NO
			$<$<BOOL:${MSDOS_WIN32_X86}>:/LARGEADDRESSAWARE>
			$<$<NOT:$<CONFIG:Debug>>:/OPT:REF /OPT:ICF>)
	else()
		target_link_options(msdos_platform INTERFACE -Wl,--disable-dynamicbase
			$<$<BOOL:${MSDOS_WIN32_X86}>:-Wl,--large-address-aware>)
	endif()
	if(MSDOS_MINGW)
		target_link_options(msdos_platform INTERFACE -mconsole -static -static-libgcc -static-libstdc++)
		# release builds without symbols (a static SDL2 brings megabytes of them)
		target_link_options(msdos_platform INTERFACE $<$<OR:$<CONFIG:Release>,$<CONFIG:MinSizeRel>>:-s>)
		# the manifest goes in as a resource. windres is run directly: CMake's
		# RC support assumes rc.exe syntax when it does not see Windows as the
		# platform (MSYS environment), which windres rejects.
		get_filename_component(_cc_name ${CMAKE_C_COMPILER} NAME_WE)
		string(REGEX REPLACE "(gcc|clang|cc)$" "" _prefix "${_cc_name}")
		get_filename_component(_cc_dir ${CMAKE_C_COMPILER} DIRECTORY)
		find_program(MSDOS_WINDRES NAMES ${_prefix}windres windres llvm-windres HINTS ${_cc_dir} REQUIRED)
		set(_manifest_rc ${CMAKE_BINARY_DIR}/msdos_manifest.rc)
		set(_manifest_obj ${CMAKE_BINARY_DIR}/msdos_manifest.o)
		file(WRITE ${_manifest_rc} "1 24 \"vista.manifest\"\n")
		# an unprefixed (llvm-)windres targets its own build's default machine
		if(MSDOS_WIN32_X86)
			set(_windres_target -F pe-i386)
		else()
			set(_windres_target -F pe-x86-64)
		endif()
		add_custom_command(OUTPUT ${_manifest_obj}
			COMMAND ${MSDOS_WINDRES} ${_windres_target} -I ${CMAKE_SOURCE_DIR} -i ${_manifest_rc} -o ${_manifest_obj}
			DEPENDS ${_manifest_rc} ${CMAKE_SOURCE_DIR}/vista.manifest
			COMMENT "Embedding vista.manifest")
		set_source_files_properties(${_manifest_obj} PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
		set(MSDOS_MANIFEST ${_manifest_obj})
	else()
		set(MSDOS_MANIFEST ${CMAKE_SOURCE_DIR}/vista.manifest)
	endif()
else()
	# Win32 API on POSIX (compat/). Win32's WCHAR is 16 bits, so everything
	# that includes the compat headers builds with -fshort-wchar.
	set(THREADS_PREFER_PTHREAD_FLAG ON)
	find_package(Threads REQUIRED)

	add_library(msdos_platform STATIC
		compat/w32_core.cpp
		compat/w32_console.cpp
		compat/w32_file.cpp
		compat/w32_string.cpp
		compat/w32_stubs.cpp
		compat/w32_window.cpp
		compat/w32_audio.cpp)
	target_include_directories(msdos_platform PUBLIC
		${CMAKE_SOURCE_DIR}/compat/win32 ${CMAKE_SOURCE_DIR}/compat)
	target_compile_options(msdos_platform PUBLIC -fshort-wchar)
	target_compile_definitions(msdos_platform PUBLIC _FILE_OFFSET_BITS=64)
	target_compile_features(msdos_platform PUBLIC cxx_std_17)
	target_link_libraries(msdos_platform PUBLIC msdos_options Threads::Threads)

endif()

# ---------------------------------------------------------------------------
# SDL2: the window for graphics modes (and MSDOS_WINDOW text), and audio
# ---------------------------------------------------------------------------

set(MSDOS_SDL2_TARGET "")
if(NOT MSDOS_WINDOW STREQUAL "OFF")
	# SDL's CMake package (vcpkg, SDL's development packages, MSYS2, most
	# Linux distributions), else pkg-config
	find_package(SDL2 CONFIG QUIET)
	if(SDL2_FOUND)
		if(MSDOS_SDL2_STATIC AND MSDOS_WIN32 AND TARGET SDL2::SDL2-static)
			set(MSDOS_SDL2_TARGET SDL2::SDL2-static)
		elseif(TARGET SDL2::SDL2)
			set(MSDOS_SDL2_TARGET SDL2::SDL2)
		elseif(TARGET SDL2::SDL2-static)
			set(MSDOS_SDL2_TARGET SDL2::SDL2-static)
		endif()
	endif()
	# (cross builds: only with pkg-config pointed at the target, else it
	# reports the build machine's SDL2)
	if(NOT MSDOS_SDL2_TARGET AND (NOT CMAKE_CROSSCOMPILING OR DEFINED ENV{PKG_CONFIG_LIBDIR} OR DEFINED ENV{PKG_CONFIG_SYSROOT_DIR}))
		find_package(PkgConfig QUIET)
		if(PKG_CONFIG_FOUND)
			pkg_check_modules(SDL2PC IMPORTED_TARGET sdl2)
			if(SDL2PC_FOUND)
				set(MSDOS_SDL2_TARGET PkgConfig::SDL2PC)
				set(SDL2_VERSION ${SDL2PC_VERSION})
			endif()
		endif()
	endif()
	if(MSDOS_SDL2_TARGET)
		message(STATUS "MSDOS_WINDOW: SDL2 ${SDL2_VERSION} (${MSDOS_SDL2_TARGET}): window and audio enabled")
	elseif(MSDOS_WINDOW STREQUAL "ON")
		message(FATAL_ERROR "MSDOS_WINDOW=ON but SDL2 was not found (CMake package or pkg-config sdl2)")
	else()
		message(STATUS "MSDOS_WINDOW: SDL2 not found, building without window and SDL audio")
	endif()
endif()

if(MSDOS_WIN32)
	# the window and audio front end, bridged to the real console
	set(_host_sources compat/win_bridge.cpp compat/w32_audio.cpp)
	if(MSDOS_SDL2_TARGET)
		list(APPEND _host_sources compat/w32_window.cpp)
	endif()
	add_library(msdos_host STATIC ${_host_sources})
	target_compile_features(msdos_host PRIVATE cxx_std_17)
	if(MSVC)
		target_compile_definitions(msdos_host PRIVATE _CRT_SECURE_NO_WARNINGS)
	endif()
	if(MSDOS_SDL2_TARGET)
		target_compile_definitions(msdos_host PRIVATE HAVE_SDL2)
		target_link_libraries(msdos_host PRIVATE ${MSDOS_SDL2_TARGET})
	endif()
	target_link_libraries(msdos_platform INTERFACE msdos_host)
elseif(MSDOS_SDL2_TARGET)
	target_compile_definitions(msdos_platform PRIVATE HAVE_SDL2)
	target_link_libraries(msdos_platform PRIVATE ${MSDOS_SDL2_TARGET})
endif()

# ---------------------------------------------------------------------------
# executables
# ---------------------------------------------------------------------------

# Sound Blaster 16, OPL3 (Nuked OPL3, LGPL-2.1+) and PC speaker mixing:
# independent of the CPU core, so built once
add_library(msdos_sound STATIC sound.cpp nuked_opl3/opl3.c dbopl/dbopl.cpp)
target_link_libraries(msdos_sound PUBLIC msdos_platform)
if(MSDOS_WIN32 AND MSDOS_SDL2_TARGET)
	target_compile_definitions(msdos_sound PRIVATE MSDOS_SDL_AUDIO)	# else waveOut
endif()
if(MSVC)
	target_compile_definitions(msdos_sound PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()

function(msdos_add_executable name)
	add_executable(${name} ${ARGN} ${CMAKE_SOURCE_DIR}/vga.cpp)
	target_link_libraries(${name} PRIVATE msdos_options msdos_platform msdos_sound)
	if(MSDOS_WIN32)
		target_sources(${name} PRIVATE ${MSDOS_PRINT_SOURCES} ${MSDOS_MANIFEST})
	endif()
	install(TARGETS ${name} RUNTIME DESTINATION bin)
	msdos_pgo(${name})
	# SDL2 as a DLL: put it next to the programs
	if(MSDOS_WIN32 AND MSDOS_SDL2_TARGET STREQUAL "SDL2::SDL2")
		add_custom_command(TARGET ${name} POST_BUILD
			COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:SDL2::SDL2> $<TARGET_FILE_DIR:${name}>)
	endif()
endfunction()

# MAME CPU cores: msdos.cpp includes the core selected by HAS_<CPU>
foreach(cpu IN LISTS _cpus)
	if(NOT cpu IN_LIST MSDOS_ALL_CPUS)
		message(FATAL_ERROR "unknown CPU '${cpu}' in MSDOS_CPUS (choose from ${MSDOS_ALL_CPUS})")
	endif()
	string(TOUPPER ${cpu} _def)
	msdos_add_executable(msdos_${cpu} msdos.cpp)
	target_compile_definitions(msdos_${cpu} PRIVATE HAS_${_def})
endforeach()

# Neko Project 21/W IA-32 core, compiled as separate units
if(MSDOS_IA32)
	file(GLOB_RECURSE _ia32_sources CONFIGURE_DEPENDS
		${CMAKE_SOURCE_DIR}/np21_i386c/*.c
		${CMAKE_SOURCE_DIR}/np21_i386c/*.cpp)
	list(FILTER _ia32_sources EXCLUDE REGEX "/ia32/disasm\\.cpp$")
	msdos_add_executable(msdos_ia32 msdos.cpp ${_ia32_sources})
	target_compile_definitions(msdos_ia32 PRIVATE HAS_IA32)
	if(MSVC)
		# the sources are Shift-JIS; without this only a Japanese-locale
		# Visual C++ reads them correctly (see below)
		set_source_files_properties(${_ia32_sources} PROPERTIES COMPILE_OPTIONS "/source-charset:.932")
	else()
		# (the few Shift-JIS comments ending in byte 0x5C, which a byte-oriented
		# compiler reads as a line continuation, are block comments in the tree,
		# so GCC and clang need no -finput-charset, which clang lacks anyway)
		set_source_files_properties(
			${CMAKE_SOURCE_DIR}/np21_i386c/cpumem.cpp
			${CMAKE_SOURCE_DIR}/np21_i386c/ia32/paging.cpp
			PROPERTIES COMPILE_OPTIONS "-include;${CMAKE_SOURCE_DIR}/cmake/np21_minmax.h")
	endif()
endif()

# ntvdm helper: lets 32-bit Windows run VDD-based programs
if(MSDOS_NTVDM)
	if(NOT MSDOS_WIN32_X86)
		message(FATAL_ERROR "MSDOS_NTVDM needs a 32-bit Windows target")
	endif()
	if(MSVC)
		add_library(ntvdm SHARED ntvdm.c ntvdm.def)
	else()
		# linked as a DLL by hand, like the old makefile: this works whatever
		# CMake thinks of the platform (MSYS environment included)
		add_executable(ntvdm ntvdm.c)
		target_link_options(ntvdm PRIVATE -shared -static-libgcc
			-Wl,--enable-stdcall-fixup -Wl,--kill-at ${CMAKE_SOURCE_DIR}/ntvdm.def)
		set_property(TARGET ntvdm APPEND PROPERTY LINK_DEPENDS ${CMAKE_SOURCE_DIR}/ntvdm.def)
	endif()
	target_link_libraries(ntvdm PRIVATE msdos_options)
	target_compile_definitions(ntvdm PRIVATE _WINDOWS _USRDLL NTVDM_EXPORTS)
	# shipped as ntvdm.exe next to msdos_*.exe, as upstream does
	set_target_properties(ntvdm PROPERTIES PREFIX "" SUFFIX ".exe"
		RUNTIME_OUTPUT_DIRECTORY ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}
		LIBRARY_OUTPUT_DIRECTORY ${CMAKE_RUNTIME_OUTPUT_DIRECTORY})
	install(TARGETS ntvdm RUNTIME DESTINATION bin LIBRARY DESTINATION bin)
endif()

# ---------------------------------------------------------------------------
# tests (POSIX): DOS programs run in a pseudo-terminal
# ---------------------------------------------------------------------------

include(CTest)
if(BUILD_TESTING AND NOT MSDOS_WIN32)
	find_program(NASM_EXECUTABLE nasm)
	find_package(Python3 COMPONENTS Interpreter)
	if(NASM_EXECUTABLE AND Python3_FOUND)
		foreach(cpu IN ITEMS i386 i286)
			if(TARGET msdos_${cpu})
				add_test(NAME posix_terminal
					COMMAND sh ${CMAKE_SOURCE_DIR}/tests/posix/run.sh $<TARGET_FILE:msdos_${cpu}>)
				break()
			endif()
		endforeach()
	else()
		message(STATUS "tests: nasm and python3 (with pyte) are needed for the terminal tests")
	endif()
endif()
