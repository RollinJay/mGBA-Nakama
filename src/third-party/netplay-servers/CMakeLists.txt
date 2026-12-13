# netplay-servers: the server list, the region-first matchmaking and the community servers
# that the mGBA and melonDS forks share (MIT license; README.md). The two forks carry the
# same copy.
#
# The including project may set NETPLAY_SERVERS_QT to Qt5 or Qt6; otherwise Qt 6 is
# preferred. netplay-servers needs Qt's Core and Network; netplay-servers-ui, which holds
# the windows and the hosting, Widgets too.
cmake_minimum_required(VERSION 3.10)

if(NOT NETPLAY_SERVERS_QT)
	find_package(Qt6 COMPONENTS Core Network Widgets QUIET)
	if(Qt6Widgets_FOUND)
		set(NETPLAY_SERVERS_QT Qt6)
	else()
		set(NETPLAY_SERVERS_QT Qt5)
	endif()
endif()
find_package(${NETPLAY_SERVERS_QT} COMPONENTS Core Network Widgets REQUIRED)

add_library(netplay-servers STATIC
	MatchSearch.cpp
	MatchSearch.h
	Regions.cpp
	Regions.h
	Room.cpp
	Room.h
	ServerList.cpp
	ServerList.h)
target_link_libraries(netplay-servers PUBLIC ${NETPLAY_SERVERS_QT}::Core ${NETPLAY_SERVERS_QT}::Network)

add_library(netplay-servers-ui STATIC
	HostWindow.cpp
	HostWindow.h
	RelayDialog.cpp
	RelayDialog.h
	RoomWindow.cpp
	RoomWindow.h
	ServerListDialog.cpp
	ServerListDialog.h
	hosting/ProgramInstaller.cpp
	hosting/ProgramInstaller.h
	hosting/ServerConfig.cpp
	hosting/ServerConfig.h
	hosting/ServerHost.cpp
	hosting/ServerHost.h
	hosting/ServerManager.cpp
	hosting/ServerManager.h
	hosting/modules.qrc)
target_link_libraries(netplay-servers-ui PUBLIC netplay-servers ${NETPLAY_SERVERS_QT}::Widgets)
if(WIN32)
	target_link_libraries(netplay-servers-ui PUBLIC shell32)   # CommandLineToArgvW
endif()

foreach(target netplay-servers netplay-servers-ui)
	target_include_directories(${target} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
	set_target_properties(${target} PROPERTIES
		AUTOMOC ON
		AUTOUIC OFF
		AUTORCC ON
		CXX_STANDARD 17
		CXX_STANDARD_REQUIRED ON
		POSITION_INDEPENDENT_CODE ON)
endforeach()
if(MINGW AND CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
	set_property(TARGET netplay-servers-ui PROPERTY AUTORCC_OPTIONS "--no-zstd")
endif()
