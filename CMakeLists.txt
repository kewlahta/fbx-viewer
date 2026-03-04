cmake_minimum_required(VERSION 3.20)
project(fbx_viewer CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(assimp CONFIG REQUIRED)

set(SOURCES
    src/main.cpp
    src/DX12Renderer.cpp
    src/Camera.cpp
    src/Model.cpp
)

add_executable(fbx_viewer WIN32 ${SOURCES})

target_include_directories(fbx_viewer PRIVATE src)

target_link_libraries(fbx_viewer PRIVATE
    assimp::assimp
    d3d12
    dxgi
    d3dcompiler
    dxguid
    comdlg32
)

# Set working directory for VS debugger so shaders are found relative to the exe
set_target_properties(fbx_viewer PROPERTIES
    VS_DEBUGGER_WORKING_DIRECTORY "$<TARGET_FILE_DIR:fbx_viewer>"
)

# Copy shaders folder next to the executable after each build
add_custom_command(TARGET fbx_viewer POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_SOURCE_DIR}/shaders"
        "$<TARGET_FILE_DIR:fbx_viewer>/shaders"
    COMMENT "Copying shaders to output directory"
)
