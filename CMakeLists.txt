cmake_minimum_required(VERSION 3.16)
project(gm86x_cmd_i2c_tools_cpp LANGUAGES CXX)

execute_process(
    COMMAND git -C "${CMAKE_CURRENT_SOURCE_DIR}" describe --always --long --dirty --abbrev=8 --tags
    OUTPUT_VARIABLE GM86X_GIT_COMMIT
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
)
if(NOT GM86X_GIT_COMMIT)
    set(GM86X_GIT_COMMIT "unknown")
endif()

execute_process(
    COMMAND git -C "${CMAKE_CURRENT_SOURCE_DIR}" describe --tags --abbrev=0
    OUTPUT_VARIABLE PROJECT_VERSION
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
)
if(NOT PROJECT_VERSION)
    set(PROJECT_VERSION "unknown")
endif()
string(TIMESTAMP GM86X_BUILD_TIME "%Y-%m-%d %H:%M:%S UTC" UTC)
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/build_info.hpp.in"
    "${CMAKE_CURRENT_BINARY_DIR}/generated/gm86x/build_info.hpp"
    @ONLY
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

function(gm86x_configure_build_info target)
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
    target_compile_definitions(${target} PRIVATE "GM86X_BUILD_TYPE=\"$<IF:$<BOOL:$<CONFIG>>,$<CONFIG>,Unspecified>\"")
endfunction()

function(gm86x_enable_warnings target)
    if(NOT MSVC)
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endfunction()

function(gm86x_strip_release_binary target)
    if(CMAKE_STRIP AND NOT MSVC)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "$<IF:$<CONFIG:Release>,${CMAKE_STRIP},${CMAKE_COMMAND}>"
                "$<IF:$<CONFIG:Release>,--strip-unneeded,-E>"
                "$<IF:$<CONFIG:Release>,$<TARGET_FILE:${target}>,true>"
            VERBATIM
        )
    endif()
endfunction()

add_subdirectory(tools/percipio_regaddr_convert)

find_package(ZLIB QUIET)
set(GM86X_HAS_ZLIB OFF)
if(ZLIB_FOUND)
    include(CheckCXXSourceCompiles)
    include(CMakePushCheckState)
    cmake_push_check_state(RESET)
    set(CMAKE_REQUIRED_LIBRARIES ZLIB::ZLIB)
    unset(GM86X_ZLIB_LINKS CACHE)
    check_cxx_source_compiles("
        #include <zlib.h>
        int main() {
            z_stream stream{};
            if (inflateInit2(&stream, -MAX_WBITS) != Z_OK) return 1;
            inflate(&stream, Z_FINISH);
            inflateEnd(&stream);
            return static_cast<int>(crc32(0, nullptr, 0));
        }" GM86X_ZLIB_LINKS)
    cmake_pop_check_state()
    if(GM86X_ZLIB_LINKS)
        set(GM86X_HAS_ZLIB ON)
    endif()
endif()
if(NOT GM86X_HAS_ZLIB)
    message(STATUS "Compatible zlib not available: XML extraction disabled; raw ZIP download remains available")
endif()

add_library(gm86x_core
    core/src/cli.cpp
    core/src/commands/basic_commands.cpp
    core/src/commands/post_processor_commands.cpp
    core/src/commands/gige_commands.cpp
    core/src/commands/genicam_zip.cpp
    core/src/commands/register_commands.cpp
    core/src/commands/partition_commands.cpp
    core/src/commands.cpp
    core/src/bytes.cpp
    core/src/protocol.cpp
)
target_include_directories(gm86x_core PUBLIC core/include)
target_link_libraries(gm86x_core PRIVATE percipio_regaddr)
target_compile_definitions(gm86x_core PRIVATE GM86X_HAS_ZLIB=$<BOOL:${GM86X_HAS_ZLIB}>)
if(GM86X_HAS_ZLIB)
    target_link_libraries(gm86x_core PRIVATE ZLIB::ZLIB)
endif()
gm86x_enable_warnings(gm86x_core)

add_library(gm89x_upgrade_core
    core/src/cli.cpp
    core/src/commands/basic_commands.cpp
    core/src/commands/partition_commands.cpp
    core/src/commands.cpp
    core/src/bytes.cpp
    core/src/protocol.cpp
)
target_include_directories(gm89x_upgrade_core PUBLIC core/include)
target_compile_definitions(gm89x_upgrade_core PRIVATE GM86X_UPGRADE_ONLY)
target_link_libraries(gm89x_upgrade_core PRIVATE percipio_regaddr)
gm86x_enable_warnings(gm89x_upgrade_core)

function(gm89x_configure_upgrade_tool target transport)
    gm86x_configure_build_info(${target})
    target_link_libraries(${target} PRIVATE gm89x_upgrade_core)
    set(output_name "gm86x_upgrade_${transport}_tools")
    set_target_properties(${target} PROPERTIES
        OUTPUT_NAME "${output_name}"
        RUNTIME_OUTPUT_DIRECTORY "$<1:${CMAKE_CURRENT_BINARY_DIR}>")
    gm86x_enable_warnings(${target})
    gm86x_strip_release_binary(${target})
endfunction()

if(WIN32)
    add_subdirectory(windows_uvc/libusb_win)

	add_executable(gm86x_cmd_uvc_tools
    windows_uvc/windows_usb_xu.cpp
        windows_uvc/main.cpp)
    gm86x_configure_build_info(gm86x_cmd_uvc_tools)
	target_include_directories(gm86x_cmd_uvc_tools PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/windows_uvc/libusb_win)
	target_link_libraries(gm86x_cmd_uvc_tools PRIVATE
    libusb gm86x_core setupapi advapi32)
	target_compile_definitions(gm86x_cmd_uvc_tools PRIVATE NOMINMAX)
	set_target_properties(gm86x_cmd_uvc_tools PROPERTIES
	    RUNTIME_OUTPUT_DIRECTORY "$<1:${CMAKE_CURRENT_BINARY_DIR}>")
	gm86x_enable_warnings(gm86x_cmd_uvc_tools)
    gm86x_strip_release_binary(gm86x_cmd_uvc_tools)

    add_executable(gm89x_upgrade_uvc
        windows_uvc/windows_usb_xu.cpp
        windows_uvc/main.cpp)
    gm89x_configure_upgrade_tool(gm89x_upgrade_uvc uvc)
    target_include_directories(gm89x_upgrade_uvc PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/windows_uvc/libusb_win)
    target_link_libraries(gm89x_upgrade_uvc PRIVATE libusb setupapi advapi32)
    target_compile_definitions(gm89x_upgrade_uvc PRIVATE NOMINMAX)
else()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/linux_i2c/http_server.py")
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/linux_i2c/http_server.py" GM86X_HTTP_SCRIPT)
    configure_file(linux_i2c/http_script.hpp.in "${CMAKE_CURRENT_BINARY_DIR}/generated/http_script.hpp" @ONLY)
    add_executable(gm86x_cmd_i2c_tools 
        linux_i2c/linux_i2c.cpp
        linux_i2c/media_discovery.cpp
        linux_i2c/http_server.cpp
        linux_i2c/main.cpp)
    gm86x_configure_build_info(gm86x_cmd_i2c_tools)
    target_link_libraries(gm86x_cmd_i2c_tools PRIVATE gm86x_core)
    gm86x_enable_warnings(gm86x_cmd_i2c_tools)
    gm86x_strip_release_binary(gm86x_cmd_i2c_tools)

    add_executable(gm89x_upgrade_i2c
        linux_i2c/linux_i2c.cpp
        linux_i2c/media_discovery.cpp
        linux_i2c/main.cpp)
    gm89x_configure_upgrade_tool(gm89x_upgrade_i2c i2c)
    target_compile_definitions(gm89x_upgrade_i2c PRIVATE GM86X_UPGRADE_ONLY)

    find_package(PkgConfig)
    if(PkgConfig_FOUND)
        # libusb-1.0 is only available for the host toolchain; the aarch64 cross
        # toolchain sysroot doesn't bundle it. build.sh cross-compiles by swapping in
        # the aarch64 compiler binary without setting CMAKE_SYSTEM_NAME, so
        # CMAKE_CROSSCOMPILING stays OFF and pkg-config would otherwise still resolve
        # the (wrong-ABI) host libusb-1.0 -- detect the compiler's real target triple
        # instead and skip libusb whenever it doesn't match the host architecture.
        execute_process(
            COMMAND ${CMAKE_CXX_COMPILER} -dumpmachine
            OUTPUT_VARIABLE GM86X_CXX_TARGET_TRIPLE
            OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET
        )
        set(GM86X_IS_CROSS_TOOLCHAIN FALSE)
        if(GM86X_CXX_TARGET_TRIPLE AND NOT GM86X_CXX_TARGET_TRIPLE MATCHES "^${CMAKE_HOST_SYSTEM_PROCESSOR}")
            set(GM86X_IS_CROSS_TOOLCHAIN TRUE)
        endif()

        if(NOT GM86X_IS_CROSS_TOOLCHAIN)
            pkg_check_modules(LIBUSB QUIET IMPORTED_TARGET libusb-1.0)
        endif()

        if(LIBUSB_FOUND)
            add_executable(gm86x_cmd_uvc_tools 
                linux_uvc/linux_usb_xu.cpp
                linux_uvc/usb_discovery.cpp
                linux_uvc/main.cpp)
            gm86x_configure_build_info(gm86x_cmd_uvc_tools)
            target_link_libraries(gm86x_cmd_uvc_tools PRIVATE gm86x_core PkgConfig::LIBUSB)
            set_target_properties(gm86x_cmd_uvc_tools PROPERTIES
                RUNTIME_OUTPUT_DIRECTORY "$<1:${CMAKE_CURRENT_BINARY_DIR}>")
            gm86x_enable_warnings(gm86x_cmd_uvc_tools)
            gm86x_strip_release_binary(gm86x_cmd_uvc_tools)
            add_executable(gm89x_upgrade_uvc
                linux_uvc/linux_usb_xu.cpp
                linux_uvc/usb_discovery.cpp
                linux_uvc/main.cpp)
            gm89x_configure_upgrade_tool(gm89x_upgrade_uvc uvc)
            target_link_libraries(gm89x_upgrade_uvc PRIVATE PkgConfig::LIBUSB)
        else()
            message(STATUS "libusb-1.0 not available for '${GM86X_CXX_TARGET_TRIPLE}', skipping gm86x_cmd_uvc_tools (host-only tool)")
        endif()
    else()
        message(STATUS "PkgConfig not found, skipping gm86x_cmd_uvc_tools (host-only tool)")
    endif()
endif()
