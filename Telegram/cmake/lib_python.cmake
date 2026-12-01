# This file is part of Telegram Desktop,
# the official desktop application for the Telegram messaging service.
#
# For license and copyright information please follow this link:
# https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL

# m3eGram: in-process CPython for Python plugins.
#
# The interpreter is NOT part of the build: python-build-standalone is
# downloaded at runtime into tdata/python and loaded dynamically
# (LoadLibrary/dlopen), so compiling Telegram never needs a Python SDK
# and cannot fail because of it. Set M3E_PYTHON_PLUGIN=OFF to compile
# the stub instead (plugins then report "not available").

option(M3E_PYTHON_PLUGIN "Enable in-process Python plugin support" ON)

if (M3E_PYTHON_PLUGIN)
	target_compile_definitions(Telegram PRIVATE M3E_PYTHON_PLUGIN=1)
	if (UNIX AND NOT APPLE)
		target_link_libraries(Telegram PRIVATE ${CMAKE_DL_LIBS})
	endif()
	message(STATUS "m3eGram: Python plugin support enabled (runtime download)")
else()
	message(STATUS "m3eGram: Python plugin support disabled")
endif()
