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
#   MSDOS_WINDOW      SDL2 text-mode window on POSIX (AUTO, ON, OFF)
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
set(_ntvdm_default OFF)
if(WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 4)
	set(_ntvdm_default ON)
endif()
option(MSDOS_NTVDM "Build the ntvdm helper (32-bit Windows only)" ${_ntvdm_default})
set(MSDOS_WINDOW AUTO CACHE STRING "SDL2 text-mode window on POSIX (AUTO, ON, OFF)")
set_property(CACHE MSDOS_WINDOW PROPERTY STRINGS AUTO ON OFF)
option(MSDOS_DEBUGGER "Build with the built-in debugger" OFF)
option(MSDOS_DEBUG_LOG "Build with the debug log" OFF)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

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
	target_compile_options(msdos_options INTERFACE /W3 /bigobj /wd4996 /wd4244 /wd4267 /wd4018)
else()
	target_compile_definitions(msdos_options INTERFACE _MT _MB_MAP_DIRECT)
	target_compile_options(msdos_options INTERFACE
		-fno-strict-aliasing -fno-omit-frame-pointer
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

# ---------------------------------------------------------------------------
# platform layer
# ---------------------------------------------------------------------------

if(WIN32)
	# Neko Project 21/W printer emulation (Windows spooler)
	file(GLOB_RECURSE MSDOS_PRINT_SOURCES CONFIGURE_DEPENDS
		${CMAKE_SOURCE_DIR}/np21_print/*.cpp)

	add_library(msdos_platform INTERFACE)
	target_link_libraries(msdos_platform INTERFACE
		winmm psapi wsock32 mpr gdi32 user32 uuid setupapi winspool)
	if(MINGW)
		target_link_options(msdos_platform INTERFACE -mconsole -static -static-libgcc -static-libstdc++)
		# the manifest goes in as a resource
		enable_language(RC)
		set(_manifest_rc ${CMAKE_BINARY_DIR}/msdos_manifest.rc)
		file(WRITE ${_manifest_rc} "1 24 \"${CMAKE_SOURCE_DIR}/vista.manifest\"\n")
		set(MSDOS_MANIFEST ${_manifest_rc})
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
		compat/w32_window.cpp)
	target_include_directories(msdos_platform PUBLIC
		${CMAKE_SOURCE_DIR}/compat/win32 ${CMAKE_SOURCE_DIR}/compat)
	target_compile_options(msdos_platform PUBLIC -fshort-wchar)
	target_compile_definitions(msdos_platform PUBLIC _FILE_OFFSET_BITS=64)
	target_compile_features(msdos_platform PUBLIC cxx_std_17)
	target_link_libraries(msdos_platform PUBLIC msdos_options Threads::Threads)

	if(NOT MSDOS_WINDOW STREQUAL "OFF")
		find_package(PkgConfig QUIET)
		if(PKG_CONFIG_FOUND)
			pkg_check_modules(SDL2 IMPORTED_TARGET sdl2)
		endif()
		if(SDL2_FOUND)
			target_compile_definitions(msdos_platform PRIVATE HAVE_SDL2)
			target_link_libraries(msdos_platform PRIVATE PkgConfig::SDL2)
			message(STATUS "MSDOS_WINDOW: SDL2 ${SDL2_VERSION}, text-mode window enabled")
		elseif(MSDOS_WINDOW STREQUAL "ON")
			message(FATAL_ERROR "MSDOS_WINDOW=ON but SDL2 was not found (pkg-config sdl2)")
		else()
			message(STATUS "MSDOS_WINDOW: SDL2 not found, building without the window")
		endif()
	endif()
endif()

# ---------------------------------------------------------------------------
# executables
# ---------------------------------------------------------------------------

function(msdos_add_executable name)
	add_executable(${name} ${ARGN})
	target_link_libraries(${name} PRIVATE msdos_options msdos_platform)
	if(WIN32)
		target_sources(${name} PRIVATE ${MSDOS_PRINT_SOURCES} ${MSDOS_MANIFEST})
	endif()
	install(TARGETS ${name} RUNTIME DESTINATION bin)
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
		# Shift-JIS comments: some characters end in 0x5C (a backslash), which GCC
		# would otherwise take as a line continuation eating the next line
		set_source_files_properties(${_ia32_sources} PROPERTIES COMPILE_OPTIONS "-finput-charset=CP932")
		set_source_files_properties(
			${CMAKE_SOURCE_DIR}/np21_i386c/cpumem.cpp
			${CMAKE_SOURCE_DIR}/np21_i386c/ia32/paging.cpp
			PROPERTIES COMPILE_OPTIONS "-finput-charset=CP932;-include;${CMAKE_SOURCE_DIR}/cmake/np21_minmax.h")
	endif()
endif()

# ntvdm helper: lets 32-bit Windows run VDD-based programs
if(MSDOS_NTVDM)
	if(NOT (WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 4))
		message(FATAL_ERROR "MSDOS_NTVDM needs a 32-bit Windows target")
	endif()
	add_library(ntvdm SHARED ntvdm.c ntvdm.def)
	target_link_libraries(ntvdm PRIVATE msdos_options)
	target_compile_definitions(ntvdm PRIVATE _WINDOWS _USRDLL NTVDM_EXPORTS)
	# shipped as ntvdm.exe next to msdos_*.exe, as upstream does
	set_target_properties(ntvdm PROPERTIES PREFIX "" SUFFIX ".exe")
	if(MINGW)
		target_link_options(ntvdm PRIVATE -static-libgcc -Wl,--enable-stdcall-fixup -Wl,--kill-at)
	endif()
	install(TARGETS ntvdm RUNTIME DESTINATION bin LIBRARY DESTINATION bin)
endif()

# ---------------------------------------------------------------------------
# tests (POSIX): DOS programs run in a pseudo-terminal
# ---------------------------------------------------------------------------

include(CTest)
if(BUILD_TESTING AND NOT WIN32)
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
