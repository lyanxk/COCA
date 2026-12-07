cmake_minimum_required(VERSION 3.24)
project(COCA VERSION 0.1.0 LANGUAGES CXX)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE "Release" CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Third-party paths
set(COCA_OPENCV_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/opencv/build")
set(COCA_ORT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/onnxruntime")
set(COCA_HTTPLIB_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/httplib")
set(COCA_NLOHMANN_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/nlohmann")

set(COCA_OPENCV_LIB "${COCA_OPENCV_DIR}/x64/vc16/lib/opencv_world4100.lib")
set(COCA_OPENCV_DLL "${COCA_OPENCV_DIR}/x64/vc16/bin/opencv_world4100.dll")
set(COCA_ORT_LIB "${COCA_ORT_DIR}/lib/onnxruntime.lib")
set(COCA_ORT_DLL "${COCA_ORT_DIR}/bin/onnxruntime.dll")
set(COCA_ORT_SHARED_DLL "${COCA_ORT_DIR}/bin/onnxruntime_providers_shared.dll")

# Shared application sources (everything except src/main.cpp)
file(GLOB COCA_CORE_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/core/*.cpp")
file(GLOB COCA_DRIVER_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/driver/*.cpp")
file(GLOB COCA_VISION_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/vision/*.cpp")
file(GLOB COCA_TASKS_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/tasks/*.cpp")
file(GLOB COCA_WEB_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/web/*.cpp")

set(COCA_LIB_SOURCES
    ${COCA_CORE_SOURCES}
    ${COCA_DRIVER_SOURCES}
    ${COCA_VISION_SOURCES}
    ${COCA_TASKS_SOURCES}
    ${COCA_WEB_SOURCES}
)

function(coca_configure_target target_name)
    target_include_directories(${target_name} PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${COCA_OPENCV_DIR}/include"
        "${COCA_ORT_DIR}/include"
        "${COCA_HTTPLIB_DIR}"
        "${COCA_NLOHMANN_DIR}"
    )

    target_compile_definitions(${target_name} PRIVATE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        _WIN32_WINNT=0x0A00
        CPPHTTPLIB_USE_POLL=0
    )

    if(MSVC)
        target_compile_options(${target_name} PRIVATE
            /utf-8
            /W3
            /EHsc
            /bigobj
            $<$<OR:$<CONFIG:Release>,$<CONFIG:RelWithDebInfo>>:/O2>
        )
    endif()

    target_link_libraries(${target_name} PRIVATE
        "${COCA_OPENCV_LIB}"
        "${COCA_ORT_LIB}"
        ws2_32
        psapi
    )

    add_custom_command(TARGET ${target_name} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${COCA_OPENCV_DLL}"
            "$<TARGET_FILE_DIR:${target_name}>/opencv_world4100.dll"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${COCA_ORT_DLL}"
            "$<TARGET_FILE_DIR:${target_name}>/onnxruntime.dll"
        COMMENT "Copying runtime DLLs to $<TARGET_FILE_DIR:${target_name}>"
    )
    if(EXISTS "${COCA_ORT_SHARED_DLL}")
        add_custom_command(TARGET ${target_name} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${COCA_ORT_SHARED_DLL}"
                "$<TARGET_FILE_DIR:${target_name}>/onnxruntime_providers_shared.dll"
        )
    endif()
endfunction()

# Main executable
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp")
    add_executable(coca
        "${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp"
        ${COCA_LIB_SOURCES}
    )
    coca_configure_target(coca)
endif()

# Unit/integration test executable
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_main.cpp")
    file(GLOB COCA_TEST_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")
    add_executable(coca_tests
        ${COCA_TEST_SOURCES}
        ${COCA_LIB_SOURCES}
    )
    coca_configure_target(coca_tests)
endif()
