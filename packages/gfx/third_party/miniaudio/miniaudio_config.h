/* Decode-only build of miniaudio. Playback stays in SDL, so the device,
   thread, engine and generator pieces are not compiled. Include this before
   miniaudio.h in every translation unit that sees the header, so the public
   types match the implementation. */
#ifndef GS_MINIAUDIO_CONFIG_H
#define GS_MINIAUDIO_CONFIG_H
#define MA_NO_DEVICE_IO
#define MA_NO_THREADING
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MA_NO_ENGINE
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_NODE_GRAPH
#define MA_NO_RUNTIME_LINKING
#endif
