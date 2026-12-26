/* Host stand-in for the file calls pomo_store.c uses: paths under $POMO_ROOT. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
bool kode_file_create_folder(const char *path);
bool kode_file_exists(const char *path);
bool kode_file_write(const char *path, const char *text);
bool kode_file_append(const char *path, const char *text);
const char *kode_file_read(const char *path);
