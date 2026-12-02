cmake_minimum_required(VERSION 3.16)
project(sdl_acq CXX)
set(CMAKE_CXX_STANDARD 17)
set(bgapi_DIR /opt/baumer/lib/cmake/bgapi)
find_package(bgapi 2.17 REQUIRED COMPONENTS genicam)
find_package(Threads REQUIRED)

# Camera interface libraries
add_library(c350 STATIC src/DeviceSession.cpp src/Configurator.cpp src/GrabEngine.cpp src/SsdRecorder.cpp)
target_include_directories(c350 PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(c350 PUBLIC bgapi::bgapi2_genicam)

add_executable(acquire main.cpp)
target_link_libraries(acquire PRIVATE bgapi::bgapi2_genicam Threads::Threads)
add_executable(c350_io_probe c350_io_probe.cpp)
target_link_libraries(c350_io_probe PRIVATE bgapi::bgapi2_genicam Threads::Threads)

add_executable(c350_grabEngineTest tests/c350_grabEngineTest.cpp)
target_link_libraries(c350_grabEngineTest PRIVATE c350)

add_executable(c350_recordTest tests/c350_recordTest.cpp)
target_link_libraries(c350_recordTest PRIVATE c350)

include(CTest)
if(BUILD_TESTING)
    add_executable(c350_ssdRecorderTest tests/c350_ssdRecorderTest.cpp)
    target_link_libraries(c350_ssdRecorderTest PRIVATE c350)
    add_test(NAME c350_ssdRecorderTest COMMAND c350_ssdRecorderTest)
endif()
