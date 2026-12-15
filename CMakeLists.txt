cmake_minimum_required(VERSION 3.20)
project(PhosphorPathTracer VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()
set(embree_DIR "$ENV{HOME}/embree-3.13.5.x86_64.linux/lib/cmake/embree-3.13.5")

find_package(embree 3.0 REQUIRED)
find_package(TBB REQUIRED)
find_package(OpenGL REQUIRED)
find_package(glfw3 REQUIRED)

include(CTest)

add_library(renderer_core
    src/scene.cpp
)

target_include_directories(renderer_core PUBLIC
    include
)

target_link_libraries(renderer_core PUBLIC
    embree
)

add_executable(renderer_app
    src/main.cpp
    src/render_worker.cpp
)

target_link_libraries(renderer_app PRIVATE
    renderer_core
    TBB::tbb
    OpenGL::GL
    glfw
)

if(BUILD_TESTING)
    add_executable(renderer_tests
        tests/test_renderer.cpp
    )

    target_link_libraries(renderer_tests PRIVATE
        renderer_core
        TBB::tbb
    )

    add_test(NAME renderer_tests COMMAND renderer_tests)
endif()