# This file is part of Telegram Desktop,
# the official desktop application for the Telegram messaging service.
#
# For license and copyright information please follow this link:
# https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL

# m3eGram: optional in-process CPython for Python plugins.
#
# Point M3E_PYTHON_ROOT at a Python installation root (the directory that
# contains include/Python.h, libs/python3xx.lib, python3xx.dll and Lib/).
# python-build-standalone "install_only" archives unpack to exactly this
# layout. When the SDK is not found the plugin runtime compiles its stub
# and Python plugins report a clean error instead of breaking the build.
#
# The produced binary needs python3xx.dll (+ python3.dll, Lib/, DLLs/)
# next to Telegram.exe or on PATH at runtime.

set(M3E_PYTHON_ROOT "" CACHE PATH
	"Python installation root for m3eGram Python plugins (include/, libs/, Lib/)")
option(M3E_PYTHON_PLUGIN "Enable in-process Python plugin support" ON)

set(m3e_python_found FALSE)
if (M3E_PYTHON_PLUGIN AND M3E_PYTHON_ROOT)
	file(TO_CMAKE_PATH "${M3E_PYTHON_ROOT}" m3e_python_root)
	if (NOT EXISTS "${m3e_python_root}/include/Python.h")
		# Allow pointing at the parent that contains a python/ subdir.
		if (EXISTS "${m3e_python_root}/python/include/Python.h")
			set(m3e_python_root "${m3e_python_root}/python")
		endif()
	endif()
	file(GLOB m3e_python_libs "${m3e_python_root}/libs/python3*.lib")
	list(SORT m3e_python_libs)
	list(REVERSE m3e_python_libs) # prefer the newest python3xx.lib
	foreach (candidate IN LISTS m3e_python_libs)
		get_filename_component(candidate_name "${candidate}" NAME)
		if (candidate_name STREQUAL "python3.lib")
			# python3.lib is the stable-ABI import library; PyConfig and
			# friends are not part of it, so prefer the versioned lib.
			continue()
		endif()
		set(m3e_python_lib "${candidate}")
		break()
	endforeach()
	file(GLOB m3e_python_dlls "${m3e_python_root}/python3??.dll")
	list(SORT m3e_python_dlls)
	list(REVERSE m3e_python_dlls)
	if (m3e_python_dlls)
		list(GET m3e_python_dlls 0 m3e_python_dll)
	endif()
	if (EXISTS "${m3e_python_root}/include/Python.h"
			AND m3e_python_lib
			AND m3e_python_dll)
		set(m3e_python_found TRUE)
		add_library(m3e_python SHARED IMPORTED GLOBAL)
		set_target_properties(m3e_python PROPERTIES
			IMPORTED_IMPLIB "${m3e_python_lib}"
			IMPORTED_LOCATION "${m3e_python_dll}"
			INTERFACE_INCLUDE_DIRECTORIES "${m3e_python_root}/include"
		)
		target_link_libraries(Telegram PRIVATE m3e_python)
		target_compile_definitions(Telegram PRIVATE
			M3E_PYTHON_PLUGIN=1
			M3E_PYTHON_ROOT="${m3e_python_root}"
		)
		message(STATUS "m3eGram: Python plugin support enabled (${m3e_python_root})")
	else()
		message(WARNING
			"m3eGram: M3E_PYTHON_ROOT='${M3E_PYTHON_ROOT}' is not a usable "
			"Python SDK root (need include/Python.h, libs/python3xx.lib, "
			"python3xx.dll); Python plugins disabled")
	endif()
elseif (M3E_PYTHON_PLUGIN)
	message(STATUS
		"m3eGram: Python plugin support disabled (set -DM3E_PYTHON_ROOT=... "
		"to enable)")
endif()
