#ifndef PARALLAX_LOADER_H
#define PARALLAX_LOADER_H
#include "parallax.h"

typedef struct { const char *name; const void *address; } plx_import;

extern const plx_import plx_imports[];
extern const unsigned plx_import_count;

size_t plx_module_size(const void *file, size_t length);
const plx_api *plx_module_load(const void *file, size_t length, void *memory, size_t capacity,
                               const plx_import *imports, unsigned count, char *error, size_t error_size);

#endif
