cmake_minimum_required(VERSION 3.16)
project(WebServer LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CORE_SOURCES
    code/log/log.cpp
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
