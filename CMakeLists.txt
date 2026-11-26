cmake_minimum_required(VERSION 3.16)
project(WebServer LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CORE_SOURCES
    code/pool/sqlconnpool.cpp
    code/timer/heaptimer.cpp
    code/http/httpconn.cpp
    code/http/httprequest.cpp
    code/http/httpresponse.cpp
    code/http/router.cpp
    code/server/epoller.cpp
    code/server/webserver.cpp
    code/net/event_loop.cpp
    code/net/acceptor.cpp
    code/buffer/buffer.cpp
    code/oj/dockerpool.cpp
    code/oj/ojservice.cpp
)

# code/log is documented but not present in this tree. Keep the server
# target intact when the logger sources show up, without failing configure.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/code/log/log.cpp")
    list(APPEND CORE_SOURCES code/log/log.cpp)
endif()

add_executable(server ${CORE_SOURCES} code/main.cpp)
add_executable(oj_client tools/oj_client.cpp)
add_executable(test_runner ${CORE_SOURCES} test/test.cpp)

find_package(Threads REQUIRED)
find_library(MYSQLCLIENT_LIB mysqlclient)

if(MYSQLCLIENT_LIB)
    target_link_libraries(server PRIVATE Threads::Threads ${MYSQLCLIENT_LIB})
    target_link_libraries(test_runner PRIVATE Threads::Threads ${MYSQLCLIENT_LIB})
else()
    target_link_libraries(server PRIVATE Threads::Threads mysqlclient)
    target_link_libraries(test_runner PRIVATE Threads::Threads mysqlclient)
endif()

foreach(target_name IN ITEMS server oj_client test_runner)
    target_include_directories(${target_name} PRIVATE code)
endforeach()

option(WEBSERVER_BUILD_UNIT_TESTS "Build the GoogleTest unit test suite" ON)

if(WEBSERVER_BUILD_UNIT_TESTS)
    include(FetchContent)
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
    set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(
        googletest
        URL https://github.com/google/googletest/archive/refs/tags/v1.15.2.tar.gz
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_MakeAvailable(googletest)

    enable_testing()

    file(GLOB WEBSERVER_UNIT_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/test/unit/*.cpp")

    add_executable(unit_tests
        ${WEBSERVER_UNIT_SOURCES}
        code/server/epoller.cpp
        code/net/event_loop.cpp
        code/timer/heaptimer.cpp
        code/pool/sqlconnpool.cpp
    )
    # Prefer the real logger when code/log/log.cpp is in the tree. The
    # test stub under test/unit/log remains for includes that miss it.
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/code/log/log.cpp")
        target_sources(unit_tests PRIVATE code/log/log.cpp)
    endif()
    target_include_directories(unit_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/code
        ${CMAKE_CURRENT_SOURCE_DIR}/test/unit
        ${CMAKE_CURRENT_SOURCE_DIR}/test/unit/incroot
    )
    target_sources(unit_tests PRIVATE
        code/buffer/buffer.cpp
        code/http/httpconn.cpp
        code/http/httprequest.cpp
        code/http/httpresponse.cpp
        code/http/router.cpp
        code/net/acceptor.cpp
        code/oj/dockerpool.cpp
        code/oj/ojservice.cpp
    )
    target_link_libraries(unit_tests PRIVATE GTest::gtest_main Threads::Threads)

    include(GoogleTest)
    # PRE_TEST avoids executing the binary at build time. TSan aborts during
    # POST_BUILD discovery on this kernel, and CMake then deletes the executable.
    gtest_discover_tests(unit_tests DISCOVERY_MODE PRE_TEST)
endif()
