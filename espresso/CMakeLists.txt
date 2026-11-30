# K&R-style C: does not compile as C23 (the GCC 15+ default)
set(CMAKE_C_STANDARD 90)
set(CMAKE_C_EXTENSIONS ON)
include(CheckCCompilerFlag)
foreach(flag return-mismatch deprecated-non-prototype)
    check_c_compiler_flag(-W${flag} HAVE_W_${flag})
    if (HAVE_W_${flag})
        add_compile_options(-Wno-${flag})
    endif()
endforeach()

include_directories(${grainofsalt_SOURCE_DIR}/espresso/main)
include_directories(${grainofsalt_SOURCE_DIR}/espresso/util)
include_directories(${grainofsalt_SOURCE_DIR}/espresso/mincov)
include_directories(${grainofsalt_SOURCE_DIR}/espresso/sparse)

add_subdirectory(main)
add_subdirectory(util)
add_subdirectory(mincov)
add_subdirectory(sparse)

add_library(MV main/main.c)
target_link_libraries(MV main util mincov sparse)

if(NOT EMSCRIPTEN)
    add_executable(espresso_exec main/main_original.c)
    target_link_libraries(espresso_exec main_original util mincov sparse)
endif()

