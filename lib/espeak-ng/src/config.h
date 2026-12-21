#pragma once

#define PACKAGE_VERSION "1.52.0"
#define DATA_FROM_SOURCETREE 0

/* Disable threading */
#define USE_ASYNC 0

/* Disable optional voice engines */
#define USE_MBROLA 0
#define USE_LIBSONIC 0
#define USE_LIBPCAUDIO 0
#define USE_SPEECHPLAYER 0
#define USE_KLATT 1

/* Platform POSIX */
#define PLATFORM_POSIX 1
