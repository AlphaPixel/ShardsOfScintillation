cmake_minimum_required(VERSION 3.25)
project(ShardsOfScintillation LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(SHARDS_GPU vulkan CACHE STRING "GPU backend: compiles src/gpu_<name>.cpp")

find_package(SDL3 CONFIG REQUIRED)
find_package(glm CONFIG REQUIRED)
find_package(imgui CONFIG REQUIRED)
find_package(Stb REQUIRED)
find_program(GLSLANG NAMES glslang glslangValidator REQUIRED
    HINTS "${VCPKG_INSTALLED_DIR}/${VCPKG_HOST_TRIPLET}/tools/glslang")

add_executable(shards src/main.cpp src/gpu_${SHARDS_GPU}.cpp)
target_include_directories(shards PRIVATE ${Stb_INCLUDE_DIR} ${CMAKE_BINARY_DIR}/spv)
target_link_libraries(shards PRIVATE SDL3::SDL3 glm::glm imgui::imgui)

if(SHARDS_GPU STREQUAL "vulkan")
    find_package(Vulkan REQUIRED)
    find_package(vk-bootstrap CONFIG REQUIRED)
    find_package(VulkanMemoryAllocator CONFIG REQUIRED)
    target_link_libraries(shards PRIVATE Vulkan::Vulkan vk-bootstrap::vk-bootstrap GPUOpen::VulkanMemoryAllocator)
endif()

if(MSVC)
    target_compile_options(shards PRIVATE /W4 /wd4100 /wd4505)
    target_compile_definitions(shards PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(shards PRIVATE -Wall -Wextra)
endif()

file(GLOB includes CONFIGURE_DEPENDS src/shaders/*.glsl)
foreach(s full.vert proxy.vert gbuf.frag rays.frag blend.frag shade.frag resolve.frag)
    string(REPLACE "." "_" var ${s})
    set(out ${CMAKE_BINARY_DIR}/spv/${s}.h)
    add_custom_command(OUTPUT ${out}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_BINARY_DIR}/spv
        COMMAND ${GLSLANG} -V --target-env vulkan1.3 --quiet --vn ${var} -I${CMAKE_SOURCE_DIR}/src/shaders
                -o ${out} ${CMAKE_SOURCE_DIR}/src/shaders/${s}
        DEPENDS src/shaders/${s} ${includes} VERBATIM)
    target_sources(shards PRIVATE ${out})
endforeach()

enable_testing()
add_test(NAME selftest COMMAND shards --selftest)
# Vulkan names must stay inside the backend.
add_test(NAME api_neutral COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_SOURCE_DIR}/src -P ${CMAKE_SOURCE_DIR}/cmake/api_neutral.cmake)
