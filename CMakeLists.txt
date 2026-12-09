cmake_minimum_required (VERSION 3.6)

INCLUDE_DIRECTORIES(include . ${Boost_INCLUDE_DIR})

list(APPEND CMAKE_MODULE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/cmake)
set(BOT_NAME "BumbleCee")

project(${BOT_NAME})
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

aux_source_directory("src" coresrc)
aux_source_directory("src/Audio" commands)
aux_source_directory("src/Commands" commands)
aux_source_directory("src/Queue" settings)
aux_source_directory("src/Settings" settings)
aux_source_directory("src/Utils" settings)
aux_source_directory("src/Chat" settings)
add_executable(${BOT_NAME} ${coresrc} ${commands} ${settings})

set(CMAKE_POSITION_INDEPENDENT_CODE ON)
# set(CMAKE_BUILD_TYPE Debug)
set(CMAKE_BUILD_TYPE Release)

set(THREADS_PREFER_PTHREAD_FLAG TRUE)
add_definitions( -DBOOST_ALL_NO_LIB )
set( Boost_USE_STATIC_LIBS ON )
find_package(Threads REQUIRED)
find_package(OpenSSL REQUIRED)
find_package(Boost REQUIRED)

target_include_directories(${BOT_NAME} PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${OPENSSL_INCLUDE_DIR}
    /usr/include/opus
)

target_link_libraries(${BOT_NAME}
    dpp
    opus
    ogg
    oggz
    ${CMAKE_THREAD_LIBS_INIT}
    ${OPENSSL_CRYPTO_LIBRARY}
    ${OPENSSL_SSL_LIBRARY}
    ${Boost_LIBRARIES}
)

link_directories(/usr/lib)

include(CTest)
if(BUILD_TESTING)
    add_executable(ProcessRunnerTests
        tests/ProcessRunnerTests.cpp
        src/Utils/ProcessRunner.cpp
    )
    target_include_directories(ProcessRunnerTests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${Boost_INCLUDE_DIRS}
    )
    target_link_libraries(ProcessRunnerTests PRIVATE
        ${CMAKE_THREAD_LIBS_INIT}
        ${Boost_LIBRARIES}
    )
    add_test(NAME ProcessRunnerTests COMMAND ProcessRunnerTests)

    add_executable(PlaybackSessionTests
        tests/PlaybackSessionTests.cpp
        src/Audio/PlaybackSession.cpp
    )
    target_include_directories(PlaybackSessionTests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    )
    target_link_libraries(PlaybackSessionTests PRIVATE
        ${CMAKE_THREAD_LIBS_INIT}
    )
    add_test(NAME PlaybackSessionTests COMMAND PlaybackSessionTests)

    add_executable(TrackPreparerTests
        tests/TrackPreparerTests.cpp
        src/Audio/TrackPreparer.cpp
        src/Utils/ProcessRunner.cpp
    )
    target_include_directories(TrackPreparerTests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${Boost_INCLUDE_DIRS}
    )
    target_link_libraries(TrackPreparerTests PRIVATE
        ${CMAKE_THREAD_LIBS_INIT}
        ${Boost_LIBRARIES}
    )
    add_test(NAME TrackPreparerTests COMMAND TrackPreparerTests)

    add_executable(PacketTimelineTests
        tests/PacketTimelineTests.cpp
        src/Audio/PacketTimeline.cpp
    )
    target_include_directories(PacketTimelineTests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    )
    add_test(NAME PacketTimelineTests COMMAND PacketTimelineTests)

    add_executable(VoiceSenderTests
        tests/VoiceSenderTests.cpp
        src/Audio/VoiceSender.cpp
        src/Audio/PacketTimeline.cpp
    )
    target_include_directories(VoiceSenderTests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    )
    target_compile_definitions(VoiceSenderTests PRIVATE
        TEST_FIXTURE_PATH="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/silence.opus"
    )
    target_link_libraries(VoiceSenderTests PRIVATE
        ogg
        oggz
        opus
        ${CMAKE_THREAD_LIBS_INIT}
    )
    add_test(NAME VoiceSenderTests COMMAND VoiceSenderTests)

    add_executable(MusicQueueTests
        tests/MusicQueueTests.cpp
        src/Queue/MusicQueue.cpp
    )
    target_include_directories(MusicQueueTests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    )
    target_link_libraries(MusicQueueTests PRIVATE
        dpp
        ${CMAKE_THREAD_LIBS_INIT}
    )
    add_test(NAME MusicQueueTests COMMAND MusicQueueTests)

    add_executable(TrackMetadataTests
        tests/TrackMetadataTests.cpp
        src/Utils/TrackMetadata.cpp
    )
    target_include_directories(TrackMetadataTests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        /usr/include/dpp
    )
    add_test(NAME TrackMetadataTests COMMAND TrackMetadataTests)

    add_executable(VoicePacketPumpTests
        tests/VoicePacketPumpTests.cpp
        src/Audio/VoicePacketPump.cpp
    )
    target_include_directories(VoicePacketPumpTests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    )
    target_compile_definitions(VoicePacketPumpTests PRIVATE
        TEST_FIXTURE_PATH="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/silence.opus"
    )
    target_link_libraries(VoicePacketPumpTests PRIVATE
        oggz
        ogg
        opus
    )
    add_test(NAME VoicePacketPumpTests COMMAND VoicePacketPumpTests)

    add_executable(MusicPlayManagerTransitionTests tests/MusicPlayManagerTransitionTests.cpp src/Audio/MusicPlayManager.cpp src/Audio/TrackPreparer.cpp src/Utils/ProcessRunner.cpp src/Settings/SettingsManager.cpp src/Audio/PlaybackSession.cpp src/Audio/VoicePacketPump.cpp src/Queue/MusicQueue.cpp)
    target_include_directories(MusicPlayManagerTransitionTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include ${CMAKE_CURRENT_SOURCE_DIR}/.deps/dpp/usr/include /usr/include/opus)
    target_compile_definitions(MusicPlayManagerTransitionTests PRIVATE TEST_FIXTURE_PATH="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/silence.opus")
    target_link_libraries(MusicPlayManagerTransitionTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/.deps/dpp/usr/lib/libdpp.so oggz ogg opus ${CMAKE_THREAD_LIBS_INIT})
    add_test(NAME MusicPlayManagerTransitionTests COMMAND MusicPlayManagerTransitionTests)

    add_executable(ThreadSafeStateStoreTests
        tests/ThreadSafeStateStoreTests.cpp
    )
    target_include_directories(ThreadSafeStateStoreTests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    )
    target_link_libraries(ThreadSafeStateStoreTests PRIVATE
        ${CMAKE_THREAD_LIBS_INIT}
    )
    add_test(NAME ThreadSafeStateStoreTests COMMAND ThreadSafeStateStoreTests)
    add_executable(HermesChatTests tests/HermesChatTests.cpp src/Chat/HermesChat.cpp src/Utils/ProcessRunner.cpp)
    target_include_directories(HermesChatTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include ${CMAKE_CURRENT_SOURCE_DIR}/.deps/dpp/usr/include ${Boost_INCLUDE_DIRS})
    target_link_libraries(HermesChatTests PRIVATE ${CMAKE_THREAD_LIBS_INIT} ${Boost_LIBRARIES})
    add_test(NAME HermesChatTests COMMAND HermesChatTests)
    add_executable(GuestChatTests tests/GuestChatTests.cpp src/Chat/GuestChat.cpp src/Utils/ProcessRunner.cpp)
    target_include_directories(GuestChatTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include ${CMAKE_CURRENT_SOURCE_DIR}/.deps/dpp/usr/include ${Boost_INCLUDE_DIRS})
    target_link_libraries(GuestChatTests PRIVATE ${CMAKE_THREAD_LIBS_INIT} ${Boost_LIBRARIES})
    add_test(NAME GuestChatTests COMMAND GuestChatTests)
endif()
