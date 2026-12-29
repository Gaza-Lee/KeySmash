/* Keep only the decoder and playback features used by keysmash. */
#define MA_NO_ENGINE
#define MA_NO_NODE_GRAPH
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_GENERATION
#define MA_NO_ENCODING
#define MA_NO_JACK
#define MA_NO_OSS
#define MA_NO_AUDIO4
#define MA_NO_SNDIO
#define MA_NO_CUSTOM
#define MA_NO_NULL

/* Vorbis is optional in miniaudio; include the pinned decoder explicitly. */
#include "stb_vorbis.c"

#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"
