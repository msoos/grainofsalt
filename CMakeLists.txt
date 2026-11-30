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

find_package( Boost 1.44 CONFIG COMPONENTS filesystem program_options REQUIRED)
link_directories ( ${Boost_LIBRARY_DIRS} )
include_directories ( ${Boost_INCLUDE_DIRS} )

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

add_custom_command(
    TARGET copy POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy generator/grainofsalt .
    COMMAND ${CMAKE_COMMAND} -E copy espresso/espresso_exec .
)

add_dependencies(copy espresso_exec grainofsalt)

set(CPACK_PACKAGE_NAME "grainofsalt")
set(CPACK_PACKAGE_VENDOR "www.msoos.org")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "A stream cipher tester")
set(CPACK_PACKAGE_VERSION "1.2.1")
set(CPACK_PACKAGE_VERSION_MAJOR "1")
set(CPACK_PACKAGE_VERSION_MINOR "2")
set(CPACK_PACKAGE_VERSION_PATCH "1")
set(CPACK_GENERATOR TGZ)
include(CPack)

