cmake_minimum_required(VERSION 3.10)

SET(MY_BUILD_TYPE RelWithDebInfo CACHE STRING "Used instead of CMAKE_BUILD_TYPE")
SET(CMAKE_BUILD_TYPE ${MY_BUILD_TYPE} CACHE STRING "..." FORCE)
MARK_AS_ADVANCED(CMAKE_BUILD_TYPE )

PROJECT(grainofsalt)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
SET(CMAKE_CXX_FLAGS_RELWITHDEBINFO "-O3 -Wall -ggdb -mtune=native  -Wno-deprecated")
SET(CMAKE_CXX_FLAGS_DEBUG "-Wall -O0 -ggdb -Wno-deprecated")
SET(CMAKE_CXX_FLAGS_RELEASE "-O3 -mtune=native -Wno-deprecated")

# header-only: Spirit, lexical_cast
if(EMSCRIPTEN)
    # as g++ on glibc: the code uses glibc's 'uint', which musl only has with this
    add_compile_definitions(_GNU_SOURCE)
    set(CMAKE_CXX_FLAGS_RELWITHDEBINFO "-O3 -Wall -Wno-deprecated")
    set(CMAKE_C_FLAGS_RELWITHDEBINFO "-O3")
    add_library(Boost::headers INTERFACE IMPORTED)
    set_target_properties(Boost::headers PROPERTIES
        INTERFACE_COMPILE_OPTIONS "-sUSE_BOOST_HEADERS=1"
        INTERFACE_LINK_OPTIONS "-sUSE_BOOST_HEADERS=1")
else()
    find_package(Boost 1.44 CONFIG REQUIRED)
endif()

find_library(GMP_LIBRARIES NAMES gmp libgmp)
find_path(GMP_INCLUDE_DIR gmp.h)
if (NOT GMP_LIBRARIES OR NOT GMP_INCLUDE_DIR)
    message(FATAL_ERROR "GMP not found -- install the GMP development package (e.g. libgmp-dev)")
endif()
include_directories( ${GMP_INCLUDE_DIR} )

add_subdirectory(espresso)
add_subdirectory(generator)

add_custom_target(copy ALL
    COMMENT "Copying binaries from subdirs to build directory")

if(EMSCRIPTEN)
    # grainofsalt.js loads grainofsalt.wasm from next to itself
    add_custom_command(
        TARGET copy POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:grainofsalt> $<TARGET_FILE_DIR:grainofsalt>/grainofsalt.wasm .
    )
    add_dependencies(copy grainofsalt)
else()
    add_custom_command(
        TARGET copy POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:grainofsalt> $<TARGET_FILE:espresso_exec> .
    )
    add_dependencies(copy espresso_exec grainofsalt)
endif()

set(CPACK_PACKAGE_NAME "grainofsalt")
set(CPACK_PACKAGE_VENDOR "www.msoos.org")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "A stream cipher tester")
set(CPACK_PACKAGE_VERSION "1.2.1")
set(CPACK_PACKAGE_VERSION_MAJOR "1")
set(CPACK_PACKAGE_VERSION_MINOR "2")
set(CPACK_PACKAGE_VERSION_PATCH "1")
set(CPACK_GENERATOR TGZ)
include(CPack)

