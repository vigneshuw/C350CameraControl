cmake_minimum_required(VERSION 3.16)
project(sdl_acq CXX)
set(CMAKE_CXX_STANDARD 17)
set(bgapi_DIR /opt/baumer/lib/cmake/bgapi)
find_package(bgapi 2.17 REQUIRED COMPONENTS genicam)
find_package(Threads REQUIRED)

# Camera interface libraries
add_library(c350 STATIC src/DeviceSession.cpp src/Configurator.cpp src/GrabEngine.cpp src/SsdRecorder.cpp src/FrameQueue.cpp
    src/DaqClockAcquisition.cpp src/DaqClockRecording.cpp)
target_include_directories(c350 PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(c350 PUBLIC bgapi::bgapi2_genicam Threads::Threads)

add_executable(C350Camera_PulsedAcquire main.cpp)
target_link_libraries(C350Camera_PulsedAcquire PRIVATE bgapi::bgapi2_genicam Threads::Threads)
add_executable(c350_io_probe c350_io_probe.cpp)
target_link_libraries(c350_io_probe PRIVATE c350)

add_executable(c350_grabEngineTest tests/c350_grabEngineTest.cpp)
target_link_libraries(c350_grabEngineTest PRIVATE c350)

add_executable(c350_recordTest tests/c350_recordTest.cpp tests/queuedCapture.cpp)
target_link_libraries(c350_recordTest PRIVATE c350)

add_executable(c350_throughputTest tests/c350_throughputTest.cpp tests/queuedCapture.cpp)
target_link_libraries(c350_throughputTest PRIVATE c350)

add_executable(c350_plcRecord tests/c350_plcRecord.cpp)
target_link_libraries(c350_plcRecord PRIVATE c350)

add_executable(c350_daqClockRecord tests/c350_daqClockRecord.cpp)
target_link_libraries(c350_daqClockRecord PRIVATE c350)

include(CTest)
if(BUILD_TESTING)
    add_executable(c350_frameQueueTest tests/c350_frameQueueTest.cpp)
    target_link_libraries(c350_frameQueueTest PRIVATE c350)
    add_test(NAME c350_frameQueueTest COMMAND c350_frameQueueTest)
    set_tests_properties(c350_frameQueueTest PROPERTIES TIMEOUT 10)

    add_executable(c350_ssdRecorderTest tests/c350_ssdRecorderTest.cpp)
    target_link_libraries(c350_ssdRecorderTest PRIVATE c350)
    add_test(NAME c350_ssdRecorderTest COMMAND c350_ssdRecorderTest)
endif()
