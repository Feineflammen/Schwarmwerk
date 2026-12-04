# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)
project(Schwarmwerk VERSION 1.7.0 LANGUAGES CXX RC)
if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "Build for Windows x64.")
endif()
# Link the C runtime statically, so the plug-in loads without the Visual C++ Redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_library(Schwarmwerk MODULE src/engine.cpp src/processor.cpp src/controller.cpp src/editor.cpp src/factory.cpp assets/editor.rc)
target_compile_features(Schwarmwerk PRIVATE cxx_std_17)
target_include_directories(Schwarmwerk PRIVATE Steinberg assets)
target_link_libraries(Schwarmwerk PRIVATE comctl32 gdi32 user32 comdlg32 shell32)
set(licenses "${CMAKE_CURRENT_SOURCE_DIR}/../Schwarmwerk.vst3/Contents/Resources/Licenses")
set(license_files "${licenses}/Steinberg-MIT.txt")
if(MSVC)
    target_compile_options(Schwarmwerk PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/utf-8> $<$<COMPILE_LANGUAGE:CXX>:/fp:precise>)
    # Store only the file name of the .pdb in the DLL, not the local build path.
    target_link_options(Schwarmwerk PRIVATE /PDBALTPATH:%_PDB%)
elseif(MINGW)
    target_compile_options(Schwarmwerk PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-ffp-contract=off> $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions> $<$<COMPILE_LANGUAGE:CXX>:-fno-rtti>)
    target_link_options(Schwarmwerk PRIVATE -static)
    # The MinGW runtime is linked in, so its license texts ship with the plug-in.
    list(APPEND license_files "${licenses}/COPYING.MinGW-w64.txt" "${licenses}/COPYING.MinGW-w64-runtime.txt" "${licenses}/LLVM.txt")
endif()
set(bundle "${CMAKE_BINARY_DIR}/$<CONFIG>/Schwarmwerk.vst3/Contents")
set_target_properties(Schwarmwerk PROPERTIES PREFIX "" SUFFIX ".vst3"
    LIBRARY_OUTPUT_DIRECTORY "${bundle}/x86_64-win" RUNTIME_OUTPUT_DIRECTORY "${bundle}/x86_64-win")
add_custom_command(TARGET Schwarmwerk POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${bundle}/Resources/Licenses"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/moduleinfo.json" "${bundle}/Resources/moduleinfo.json"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/../LICENSE" "${bundle}/Resources/Licenses/Schwarmwerk-GPL-3.0.txt"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${license_files} "${bundle}/Resources/Licenses")
