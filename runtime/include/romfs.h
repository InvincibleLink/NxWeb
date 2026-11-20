#pragma once
#include <stdint.h>
#include <stddef.h>

int nx_romfs_init(const char *index_path);
int nx_romfs_lookup(const char *path, uint64_t *offset, uint64_t *size);
int nx_romfs_read(uint64_t offset, void *dst, size_t size);
