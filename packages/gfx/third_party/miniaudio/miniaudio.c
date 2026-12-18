/* miniaudio 0.11.22, plus the stb_vorbis.c shipped in that release's extras/.
   The header-only include turns on miniaudio's Vorbis backend; the
   implementation include after miniaudio.h is how that backend is meant to
   be built. This file is third-party code. */
#include "miniaudio_config.h"

#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"

#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"

#undef STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"
