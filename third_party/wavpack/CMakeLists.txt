# Unmodified WavPack 5.8.1 sources; float PCM encoder/decoder only, no CLI or assembly.
add_library(wavpack STATIC src/common_utils.c src/decorr_utils.c src/entropy_utils.c
 src/extra1.c src/extra2.c src/open_utils.c src/open_filename.c src/open_legacy.c
 src/open_raw.c src/pack.c src/pack_dns.c src/pack_floats.c src/pack_utils.c
 src/read_words.c src/tags.c src/tag_utils.c src/unpack.c src/unpack_floats.c
 src/unpack_seek.c src/unpack_utils.c src/write_words.c)
target_include_directories(wavpack PUBLIC include)
target_compile_definitions(wavpack PRIVATE HAVE_FSEEKO HAVE___BUILTIN_CLZ)
