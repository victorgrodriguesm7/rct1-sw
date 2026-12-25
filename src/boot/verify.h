#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool verify_init(const char *id, bool probe, const void *xbe, size_t size,
                 const char *game_dir);
void verify_set_dump_frames_dir(const char *dir);
void verify_set_dump_audio_path(const char *path);
void verify_fault(const char *kind, uint32_t va);
