cmake_minimum_required(VERSION 3.25)
project(ShardsOfScintillation LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(SHARDS_GPU vulkan CACHE STRING "GPU backend: compiles src/gpu_<name>.cpp. none: CPU renderer only, no window")

find_package(glm CONFIG REQUIRED)
find_package(Stb REQUIRED)
find_package(WebP CONFIG REQUIRED)
find_package(Threads REQUIRED)

add_executable(shards src/main.cpp src/cpu.cpp src/output.cpp)
target_include_directories(shards PRIVATE ${Stb_INCLUDE_DIR})
target_link_libraries(shards PRIVATE glm::glm WebP::webp WebP::libwebpmux Threads::Threads)
# The CPU renderer lives on inlined float maths; it never relies on NaN or signed zero.
if(MSVC)
    set_source_files_properties(src/cpu.cpp PROPERTIES COMPILE_OPTIONS "/O2;/Ob3;/fp:fast")
else()
    set_source_files_properties(src/cpu.cpp PROPERTIES COMPILE_OPTIONS "-O3;-ffast-math")
endif()

if(MSVC)
    target_compile_options(shards PRIVATE /W4 /wd4100 /wd4505)
    target_compile_definitions(shards PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(shards PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
endif()

if(SHARDS_GPU STREQUAL "none")
    target_compile_definitions(shards PRIVATE SHARDS_NO_GPU)
else()
    find_package(SDL3 CONFIG REQUIRED)
    find_package(imgui CONFIG REQUIRED)
    find_program(GLSLANG NAMES glslang glslangValidator REQUIRED
        HINTS "${VCPKG_INSTALLED_DIR}/${VCPKG_HOST_TRIPLET}/tools/glslang")
    target_sources(shards PRIVATE src/app.cpp src/gpu_${SHARDS_GPU}.cpp)
    target_include_directories(shards PRIVATE ${CMAKE_BINARY_DIR}/spv)
    target_link_libraries(shards PRIVATE SDL3::SDL3 imgui::imgui)

    if(SHARDS_GPU STREQUAL "vulkan")
        find_package(Vulkan REQUIRED)
        find_package(vk-bootstrap CONFIG REQUIRED)
        find_package(VulkanMemoryAllocator CONFIG REQUIRED)
        target_link_libraries(shards PRIVATE Vulkan::Vulkan vk-bootstrap::vk-bootstrap GPUOpen::VulkanMemoryAllocator)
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
endif()

enable_testing()
add_test(NAME selftest COMMAND shards --selftest)
# Vulkan names must stay inside the backend.
add_test(NAME api_neutral COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_SOURCE_DIR}/src -P ${CMAKE_SOURCE_DIR}/cmake/api_neutral.cmake)

# PC preview of the 680x0 version. Also bakes its tables, and fails if the integer maths strays from exact.
add_executable(amiga_forest amiga/pc.cpp amiga/forest.c amiga/ilbm.c src/output.cpp)
target_include_directories(amiga_forest PRIVATE ${Stb_INCLUDE_DIR})
target_link_libraries(amiga_forest PRIVATE glm::glm WebP::webp WebP::libwebpmux)
add_test(NAME amiga_forest COMMAND amiga_forest ${CMAKE_BINARY_DIR})
