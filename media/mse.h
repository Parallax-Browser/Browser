#ifndef MSE_H
#define MSE_H
#include "media.h"
typedef struct mse mse;
mse   *mse_new(void);
media *mse_media(mse *s);
void   mse_release(mse *s);
int    mse_type_supported(const char *mime);
int    mse_add_buffer(mse *s, const char *mime);
int    mse_append(mse *s, int buffer, const uint8_t *d, size_t n);
void   mse_abort(mse *s, int buffer);
void   mse_remove(mse *s, int buffer, double from, double to);
int    mse_buffered(const mse *s, int buffer, double *ranges, int max);
void   mse_end(mse *s, int ended);
void   mse_set_duration(mse *s, double d);
double mse_duration(const mse *s);
int    mse_media_ended(const media *m);
double media_buffered_end(const media *m, double t);
#endif
