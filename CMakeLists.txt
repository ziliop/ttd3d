cmake_minimum_required(VERSION 3.20)
project(ttd3d LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(TTD3D_BUILD_TESTS "Build headless Catch2 unit tests" ON)

file(GLOB_RECURSE SIM_CORE_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/sim_core/*.cpp"
)

add_library(sim_core STATIC ${SIM_CORE_SOURCES})
target_compile_features(sim_core PUBLIC cxx_std_20)
set_target_properties(sim_core PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
target_include_directories(sim_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_compile_options(sim_core PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/W4 /permissive- /EHsc /utf-8>
    $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall -Wextra -Wpedantic>
)

file(GLOB PRESENTATION_3D_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/presentation_3d/*.cpp"
)

add_library(presentation_3d STATIC ${PRESENTATION_3D_SOURCES})
target_compile_features(presentation_3d PUBLIC cxx_std_20)
set_target_properties(presentation_3d PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
target_link_libraries(presentation_3d PUBLIC sim_core)
target_compile_options(presentation_3d PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/W4 /permissive- /EHsc /utf-8>
    $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall -Wextra -Wpedantic>
)

if(TTD3D_BUILD_TESTS)
    find_package(Catch2 3 QUIET)
    if(NOT Catch2_FOUND)
        include(FetchContent)
        FetchContent_Declare(
            Catch2
            URL https://github.com/catchorg/Catch2/archive/refs/tags/v3.7.1.zip
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        )
        FetchContent_MakeAvailable(Catch2)
    endif()

    file(GLOB TTD_TEST_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp"
    )

    add_executable(ttd_tests ${TTD_TEST_SOURCES})
    target_link_libraries(ttd_tests PRIVATE presentation_3d Catch2::Catch2WithMain)
    target_compile_features(ttd_tests PRIVATE cxx_std_20)
    set_target_properties(ttd_tests PROPERTIES
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    target_compile_options(ttd_tests PRIVATE
        $<$<CXX_COMPILER_ID:MSVC>:/W4 /permissive- /EHsc /utf-8>
        $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall -Wextra -Wpedantic>
    )

    enable_testing()
    if(DEFINED catch2_SOURCE_DIR AND EXISTS "${catch2_SOURCE_DIR}/extras")
        list(APPEND CMAKE_MODULE_PATH "${catch2_SOURCE_DIR}/extras")
    endif()
    include(Catch OPTIONAL RESULT_VARIABLE CATCH_CMAKE_FOUND)
    if(CATCH_CMAKE_FOUND)
        catch_discover_tests(ttd_tests)
    else()
        add_test(NAME ttd_tests COMMAND ttd_tests)
    endif()
endif()
