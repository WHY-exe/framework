file(GLOB_RECURSE FRAMEWORK_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_SOURCE_DIR}/src/*.h"
    "${CMAKE_SOURCE_DIR}/src/*.hpp"
    "${CMAKE_SOURCE_DIR}/src/*.c"
    "${CMAKE_SOURCE_DIR}/src/*.cpp"
)
list(FILTER FRAMEWORK_SOURCES EXCLUDE REGEX "(^|[/\\])Main\\.cpp$")

function(add_smoke_test target directory)
	file(GLOB test_sources CONFIGURE_DEPENDS
		"${CMAKE_CURRENT_SOURCE_DIR}/${directory}/*.cpp"
		"${CMAKE_CURRENT_SOURCE_DIR}/${directory}/*.c"
	)
	add_executable(${target} ${test_sources} ${FRAMEWORK_SOURCES})

    target_include_directories(${target} PRIVATE
        "${CMAKE_SOURCE_DIR}/src"
    )

    target_link_libraries(${target} PRIVATE
        ADV::Obfuscator
        Catch2::Catch2WithMain
        Boost::coroutine
        Boost::filesystem
        Boost::system
        Boost::thread
        breakpad_client
        Microsoft.GSL::GSL
        kcp
        crypto
        ssl
        spdlog::spdlog
        tl::expected
    )

    include("${CMAKE_SOURCE_DIR}/cmake/CompilerOptions.cmake")
    AddBuildOptions(${target})
endfunction()

file(GLOB smoke_test_directories RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" CONFIGURE_DEPENDS "*")

foreach(test_directory ${smoke_test_directories})
	if(IS_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/${test_directory}")
		file(GLOB test_sources CONFIGURE_DEPENDS
			"${CMAKE_CURRENT_SOURCE_DIR}/${test_directory}/*.cpp"
			"${CMAKE_CURRENT_SOURCE_DIR}/${test_directory}/*.c"
		)
		if(test_sources)
			get_filename_component(test_name "${test_directory}" NAME)
			add_smoke_test(${test_name} "${test_directory}")
			add_test(NAME ${test_name} COMMAND ${test_name})
		endif()
	endif()
endforeach()
