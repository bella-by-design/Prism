# -*- cmake -*-
cmake_minimum_required(VERSION 3.16)

project(prism_mcp CXX)

include(Variables)

if (WINDOWS)
    add_executable(prism-mcp
        prism_mcp_main.cpp
        prism_mcp_catalog.h
    )

    set_target_properties(prism-mcp PROPERTIES
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
        MSVC_RUNTIME_LIBRARY "MultiThreadedDLL"
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/newview"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/newview"
        RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}/newview"
    )

    target_include_directories(prism-mcp PRIVATE
        "${LIBS_PREBUILT_DIR}/include"
        "${ARCH_PREBUILT_DIRS_RELEASE}/../include"
    )

    target_compile_definitions(prism-mcp PRIVATE
        WIN32_LEAN_AND_MEAN
        NOMINMAX
        BOOST_JSON_NO_LIB
        _CRT_SECURE_NO_WARNINGS
    )

    target_compile_options(prism-mcp PRIVATE
        /MD
        /O2
        /EHsc
        /utf-8
        /W3
    )

    target_link_options(prism-mcp PRIVATE
        /SUBSYSTEM:CONSOLE
        /NODEFAULTLIB:MSVCRTD
        /NODEFAULTLIB:LIBCMT
        /NODEFAULTLIB:LIBCMTD
        /OPT:REF
        /OPT:ICF
    )

    target_link_libraries(prism-mcp PRIVATE
        advapi32
        kernel32
    )
endif (WINDOWS)
