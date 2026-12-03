include_directories(${grainofsalt_SOURCE_DIR}/generator/MTRand ${CMAKE_CURRENT_SOURCE_DIR})

link_directories(${grainofsalt_BINARY_DIR}/espresso)

configure_file("${CMAKE_CURRENT_SOURCE_DIR}/GitSHA1.cpp.in"
  "${CMAKE_CURRENT_BINARY_DIR}/GitSHA1.cpp" @ONLY)

add_executable(grainofsalt
	${CMAKE_CURRENT_BINARY_DIR}/GitSHA1.cpp
	cipher.cpp
	cipherdesc.cpp
	runconfig.cpp
	cipherfile.cpp
	data_holder.cpp
	dataelement.cpp
	dataelementrange.cpp
	debug.cpp equation.cpp
	equationholder.cpp
	equationstosat.cpp
	extendedmonomial.cpp
	main.cpp
	grain-of-salt.cpp
	monomial.cpp
	mystack.cpp
	output_maker.cpp
	polynomial.cpp
	variables.cpp
	xor_computer.cpp
	solverattrib.cpp
)

target_link_libraries(grainofsalt
	MV
	Boost::headers
	${GMP_LIBRARIES}
)

if(EMSCRIPTEN)
    # a CLI tool the browser drives: write input files into FS, then callMain()
    target_link_options(grainofsalt PRIVATE
        "SHELL:-s WASM=1"
        "SHELL:-s ALLOW_MEMORY_GROWTH=1"
        "SHELL:-s FORCE_FILESYSTEM=1"
        "SHELL:-s INVOKE_RUN=0"
        "SHELL:-s EXPORTED_RUNTIME_METHODS='[\"callMain\", \"FS\"]'"
    )
endif()
