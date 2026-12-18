include(ExportDirectory)
set(SOURCE_FILES
	commandline.c
	mix/media.c
	mix/mix.c
	mix/script.c
	proxy-backend.c
	thread-proxy.c
	video-backend.c
	video-logger.c)

if(ENABLE_VFS)
	list(APPEND SOURCE_FILES
		updater.c)
endif()

if(M_CORE_GBA)
	list(APPEND SOURCE_FILES
		mix/mp2k.c)
endif()

set(GUI_FILES
	gui/cheats.c
	gui/gui-config.c
	gui/gui-runner.c
	gui/remap.c)

source_group("Extra features" FILES ${SOURCE_FILES})
source_group("Extra GUI source" FILES ${GUI_FILES})

set(TEST_FILES)
if(M_CORE_GBA AND ENABLE_VFS)
	list(APPEND TEST_FILES
		mix/test/mix.c)
endif()

export_directory(EXTRA SOURCE_FILES)
export_directory(EXTRA_GUI GUI_FILES)
export_directory(EXTRA_TEST TEST_FILES)
