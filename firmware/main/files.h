#pragma once

#include <stdbool.h>
#include <stddef.h>

/* File helpers shared by the HTTP API and the serial console. Defined in main.c. */

bool file_exists(const char *path);
/** Joins lhs/rhs into dst. False if it does not fit. */
bool path_join(char *dst, size_t dst_size, const char *lhs, const char *rhs);
/** Deletes a file or a folder with everything in it. */
bool delete_tree(const char *path);
/** Creates a folder and its parents. */
bool ensure_dir(const char *path);
/** Creates the folders a file path needs. */
bool ensure_parent_dir(const char *path);

typedef struct {
    const char *root; /**< holds packs/, for example /sdcard */
    const char *kind; /**< "sd" or "flash" */
} storage_t;

/** The mounted folders with packs, the one new packs go to first. Returns how many, at most 2. */
int storage_list(storage_t out[2]);
