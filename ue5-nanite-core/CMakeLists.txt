cmake_minimum_required(VERSION 3.25)
project(ue5-nanite-viewer VERSION 1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_compile_definitions(UE5NANITECORE_EXPORTS)

# Find Vulkan SDK
find_package(Vulkan REQUIRED)

# Dependencies via vcpkg
find_package(fmt REQUIRED)
find_package(glfw3 REQUIRED)
find_package(assimp REQUIRED)
find_package(metis REQUIRED)
find_package(imgui REQUIRED)

# GLSL shader compiler
find_program(GLSLANG_VALIDATOR glslangValidator REQUIRED)

# Header-only libraries
add_subdirectory(rlib)
add_subdirectory(util)

# Static libraries
add_subdirectory(vk)
add_subdirectory(vk_win)
add_subdirectory(mesh)
add_subdirectory(mesh_simplification)
add_subdirectory(virtual_mesh)

# Unified viewer executable
add_subdirectory(program/unified_viewer)
