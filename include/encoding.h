#ifndef ENCODING_H
#define ENCODING_H

#include <stddef.h>

void encoding_detect(const char *buf, size_t len, char *out_enc, size_t out_sz);
int encoding_is_valid(const char *enc);
size_t encoding_count_lossy(const char *to_enc, const char *utf8_in, size_t in_len);
int encoding_convert(const char *from_enc, const char *to_enc, const char *in, size_t in_len, char **out, size_t *out_len);
int encoding_ui_select(const char *current_enc, char *out_enc, size_t out_sz);

#endif
