#ifndef LINGUA_HTTP_H
#define LINGUA_HTTP_H

#include <stddef.h>
#include <wchar.h>

typedef struct {
    int ok;
    unsigned long status;
    char *body;
    size_t length;
    wchar_t error[256];
} HttpResponse;

HttpResponse http_get_utf8(const char *url);
void http_response_free(HttpResponse *response);

#endif
