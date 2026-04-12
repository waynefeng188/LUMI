#ifndef __LUMI_PLATFORM_H__
#define __LUMI_PLATFORM_H__

// QNX Platform
#if defined (QNX) || defined (__QNX__)
#	if !defined (LUMI_OS_TYPE)
#		define LUMI_OS_QNX 1
#		if !defined (LUMI_OS_STRING)
#			define LUMI_OS_STRING "qnx"
#		endif
#		define LUMI_OS_TYPE LUMI_OS_QNX
#	endif
#endif

// Android Platform
#if defined (ANDROID) || defined (__ANDROID__)
#	if !defined (LUMI_OS_TYPE)
#		define LUMI_OS_ANDROID 1
#		if !defined (LUMI_OS_STRING)
#			define LUMI_OS_STRING "Android"
#		endif
#		define LUMI_OS_TYPE LUMI_OS_ANDROID
#	endif
#endif

// Linux Platform
#if defined (linux) || defined (__linux__)
#	if !defined (LUMI_OS_TYPE)
#		define LUMI_OS_LINUX 1
#		if !defined (LUMI_OS_STRING)
#			define LUMI_OS_STRING "Linux"
#		endif
#		define LUMI_OS_TYPE LUMI_OS_LINUX
#	endif
#endif

// UNIX LIKE system
#if defined (__unix__)
#	if !defined (LUMI_OS_TYPE)
#		define LUMI_OS_UNIX 1
#		if !defined (LUMI_OS_STRING)
#			define LUMI_OS_STRING "Unix-like(generic)"
#		endif
#		define LUMI_OS_TYPE LUMI_OS_UNIX
#	endif
#endif

//// Mac Platform
//#if defined (__MACOSX__) || (defined (__APPLE__) && defined (__MACH__))
//#	if !defined (LUMI_OS_TYPE)
//#		define LUMI_OS_MACOS 1
//#		if !defined (LUMI_OS_STRING)
//#			define LUMI_OS_STRING "MacOS"
//#		endif
//#		define LUMI_OS_TYPE LUMI_OS_MACOS
//#	endif
//#endif

// iOS Mac Platform
#if defined (__APPLE__)
#   include "TargetConditionals.h"
#   if defined(TARGET_IPHONE_SIMULATOR)
#        if !defined (LUMI_OS_TYPE)
#           define LUMI_OS_IOS_SIM 1
#           if !defined (LUMI_OS_STRING)
#               define LUMI_OS_STRING "iOS-Sim"
#           endif
#           define LUMI_OS_TYPE LUMI_OS_IOS_SIM
#       endif
#   elif defined(TARGET_OS_IPHONE)
#        if !defined (LUMI_OS_TYPE)
#           define LUMI_OS_IOS 1
#           if !defined (LUMI_OS_STRING)
#               define LUMI_OS_STRING "iOS"
#           endif
#           define LUMI_OS_TYPE LUMI_OS_IOS
#       endif
#   elif defined(TARGET_OS_MAC)
#        if !defined (LUMI_OS_TYPE)
#           define LUMI_OS_MACOS 1
#           if !defined (LUMI_OS_STRING)
#               define LUMI_OS_STRING "MacOS"
#           endif
#           define LUMI_OS_TYPE LUMI_OS_MACOS
#        endif
#   endif
#endif


// Win Platform
#if defined (_WIN64)
#	if !defined (LUMI_OS_TYPE)
#		define LUMI_OS_WIN64 1
#		if !defined (LUMI_OS_STRING)
#			define LUMI_OS_STRING "Win64"
#		endif
#		define LUMI_OS_TYPE LUMI_OS_WIN64
#	endif
#endif

#if defined (_WIN32) || defined (__WIN32__)
#	if !defined (LUMI_OS_TYPE)
#		define LUMI_OS_WIN32 1
#		if !defined (LUMI_OS_STRING)
#			define LUMI_OS_STRING "Win32"
#		endif
#		define LUMI_OS_TYPE LUMI_OS_WIN32
#	endif
#endif

#endif // __LUMI_PLATFORM_H__
