// Implementation of the single header library miniaudio.
// stb_vorbis adds the support for .ogg files.
#define STB_VORBIS_HEADER_ONLY
#include <extras/stb_vorbis.c>

#if defined(__APPLE__)
#define MA_NO_RUNTIME_LINKING
#endif
#define MINIAUDIO_IMPLEMENTATION
#include <miniaudio.h>

#undef STB_VORBIS_HEADER_ONLY
#include <extras/stb_vorbis.c>
