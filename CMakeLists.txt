cmake_minimum_required(VERSION 3.14)

project(
    remotecontrolplugin
    VERSION 0.3.0
    DESCRIPTION "HTTP + WebSocket + OSC remote control plugin for Fooyin"
    HOMEPAGE_URL "https://github.com/dewiweb/fooyin-remote-control-plugin"
    LANGUAGES CXX
)

set(CMAKE_AUTOMOC ON)

find_package(Fooyin)
find_package(Qt6 REQUIRED COMPONENTS Network Widgets)

# Vendored oscpack (MIT) — only the OSC packet codecs are needed; transport
# goes through QUdpSocket so the ip/ platform layer is skipped.
set(OSCPACK_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/oscpack)
set(OSCPACK_SOURCES
    ${OSCPACK_DIR}/osc/OscReceivedElements.cpp
    ${OSCPACK_DIR}/osc/OscTypes.cpp
    ${OSCPACK_DIR}/osc/OscOutboundPacketStream.cpp
)

create_fooyin_plugin(
    remotecontrolplugin
    DEPENDS Fooyin::Core Fooyin::Utils Fooyin::Gui Qt6::Network Qt6::Widgets
    SOURCES remotecontrolplugin.cpp
            remotecontrolplugin.h
            remotelogging.h
            remotecontroller.cpp
            remotecontroller.h
            httpserver.cpp
            httpserver.h
            websocketpeer.cpp
            websocketpeer.h
            oscserver.cpp
            oscserver.h
            oscemitter.cpp
            oscemitter.h
            settings/remotecontrolpage.cpp
            settings/remotecontrolpage.h
            ${OSCPACK_SOURCES}
)

target_include_directories(remotecontrolplugin PRIVATE ${OSCPACK_DIR})

# Vendored code: not ours to fix — keep strict project warnings off it.
set_source_files_properties(${OSCPACK_SOURCES} PROPERTIES COMPILE_OPTIONS "-w")
