#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>

#include "http.h"

#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define HTTP_MAX_RESPONSE_BYTES (4u * 1024u * 1024u)

static wchar_t *utf8_to_wide_alloc(const char *text)
{
    int length;
    wchar_t *wide;

    if (text == NULL) {
        return NULL;
    }

    length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1,
                                 NULL, 0);
    if (length <= 0) {
        return NULL;
    }

    wide = (wchar_t *)calloc((size_t)length, sizeof(*wide));
    if (wide == NULL) {
        return NULL;
    }
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1,
                            wide, length) <= 0) {
        free(wide);
        return NULL;
    }
    return wide;
}

static void set_error(HttpResponse *response, const wchar_t *message)
{
    if (message != NULL) {
        wcsncpy(response->error, message, 255);
        response->error[255] = L'\0';
    }
}

static void set_winhttp_error(HttpResponse *response, DWORD code)
{
    swprintf(response->error, 256, L"WinHTTP 错误码 %lu", (unsigned long)code);
}

static int append_response(char **buffer, size_t *length, size_t *capacity,
                           const char *chunk, DWORD chunk_length)
{
    size_t needed = *length + (size_t)chunk_length + 1;
    size_t next_capacity;
    char *next;

    if (needed > HTTP_MAX_RESPONSE_BYTES + 1) {
        return 0;
    }

    if (needed > *capacity) {
        next_capacity = *capacity == 0 ? 8192 : *capacity;
        while (next_capacity < needed) {
            next_capacity *= 2;
        }
        next = (char *)realloc(*buffer, next_capacity);
        if (next == NULL) {
            return 0;
        }
        *buffer = next;
        *capacity = next_capacity;
    }

    memcpy(*buffer + *length, chunk, chunk_length);
    *length += chunk_length;
    (*buffer)[*length] = '\0';
    return 1;
}

HttpResponse http_get_utf8(const char *url)
{
    HttpResponse response;
    wchar_t *wide_url = NULL;
    wchar_t *host = NULL;
    wchar_t *path = NULL;
    URL_COMPONENTS components;
    HINTERNET session = NULL;
    HINTERNET connection = NULL;
    HINTERNET request = NULL;
    DWORD status = 0;
    DWORD status_size = sizeof(status);
    DWORD redirect_policy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    char *buffer = NULL;
    size_t length = 0;
    size_t capacity = 0;
    int success = 0;

    memset(&response, 0, sizeof(response));
    memset(&components, 0, sizeof(components));

    if (url == NULL || url[0] == '\0') {
        set_error(&response, L"请求地址为空");
        return response;
    }

    wide_url = utf8_to_wide_alloc(url);
    if (wide_url == NULL) {
        set_error(&response, L"请求地址编码无效");
        return response;
    }

    components.dwStructSize = sizeof(components);
    components.dwHostNameLength = (DWORD)-1;
    components.dwUrlPathLength = (DWORD)-1;
    components.dwExtraInfoLength = (DWORD)-1;
    if (!WinHttpCrackUrl(wide_url, 0, 0, &components) ||
        components.lpszHostName == NULL) {
        set_error(&response, L"无法解析请求地址");
        goto cleanup;
    }

    host = (wchar_t *)calloc((size_t)components.dwHostNameLength + 1,
                             sizeof(*host));
    if (host == NULL) {
        set_error(&response, L"内存不足");
        goto cleanup;
    }
    wcsncpy(host, components.lpszHostName, components.dwHostNameLength);

    {
        size_t path_length = components.dwUrlPathLength;
        size_t extra_length = components.dwExtraInfoLength;
        size_t total = path_length + extra_length;
        size_t offset = 0;

        if (total == 0) {
            path = (wchar_t *)calloc(2, sizeof(*path));
            if (path != NULL) {
                path[0] = L'/';
            }
        } else {
            path = (wchar_t *)calloc(total + 1, sizeof(*path));
            if (path != NULL) {
                if (path_length > 0) {
                    wcsncpy(path, components.lpszUrlPath, path_length);
                    offset = path_length;
                }
                if (extra_length > 0) {
                    wcsncpy(path + offset, components.lpszExtraInfo,
                            extra_length);
                }
            }
        }
        if (path == NULL) {
            set_error(&response, L"内存不足");
            goto cleanup;
        }
    }

    session = WinHttpOpen(L"LinguaTerminal/1.0",
                          WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                          WINHTTP_NO_PROXY_NAME,
                          WINHTTP_NO_PROXY_BYPASS, 0);
    if (session == NULL) {
        set_winhttp_error(&response, GetLastError());
        goto cleanup;
    }

    WinHttpSetTimeouts(session, 5000, 6000, 12000, 18000);

    connection = WinHttpConnect(session, host, components.nPort, 0);
    if (connection == NULL) {
        set_winhttp_error(&response, GetLastError());
        goto cleanup;
    }

    request = WinHttpOpenRequest(
        connection, L"GET", path, NULL, WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        components.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
    if (request == NULL) {
        set_winhttp_error(&response, GetLastError());
        goto cleanup;
    }

    WinHttpSetOption(request, WINHTTP_OPTION_REDIRECT_POLICY,
                     &redirect_policy, sizeof(redirect_policy));

    if (!WinHttpSendRequest(
            request,
            L"Accept: application/json\r\n"
            L"Accept-Language: zh-CN,zh;q=0.9,en;q=0.7\r\n"
            L"User-Agent: Mozilla/5.0 (Windows NT 10.0; Win64; x64) "
            L"LinguaTerminal/1.0\r\n",
            (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) {
        set_winhttp_error(&response, GetLastError());
        goto cleanup;
    }

    if (!WinHttpReceiveResponse(request, NULL)) {
        set_winhttp_error(&response, GetLastError());
        goto cleanup;
    }

    if (!WinHttpQueryHeaders(
            request,
            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size,
            WINHTTP_NO_HEADER_INDEX)) {
        set_winhttp_error(&response, GetLastError());
        goto cleanup;
    }
    response.status = (unsigned long)status;

    for (;;) {
        DWORD available = 0;
        DWORD read = 0;
        char chunk[8192];

        if (!WinHttpQueryDataAvailable(request, &available)) {
            set_winhttp_error(&response, GetLastError());
            goto cleanup;
        }
        if (available == 0) {
            break;
        }

        if (available > sizeof(chunk)) {
            available = sizeof(chunk);
        }
        if (!WinHttpReadData(request, chunk, available, &read)) {
            set_winhttp_error(&response, GetLastError());
            goto cleanup;
        }
        if (read == 0) {
            break;
        }
        if (!append_response(&buffer, &length, &capacity, chunk, read)) {
            set_error(&response, L"网页返回内容过大或内存不足");
            goto cleanup;
        }
    }

    if (buffer == NULL) {
        buffer = (char *)calloc(1, 1);
        if (buffer == NULL) {
            set_error(&response, L"内存不足");
            goto cleanup;
        }
    }

    response.body = buffer;
    response.length = length;
    response.status = (unsigned long)status;
    response.ok = status >= 200 && status < 300;
    buffer = NULL;
    success = 1;

cleanup:
    if (request != NULL) {
        WinHttpCloseHandle(request);
    }
    if (connection != NULL) {
        WinHttpCloseHandle(connection);
    }
    if (session != NULL) {
        WinHttpCloseHandle(session);
    }
    free(path);
    free(host);
    free(wide_url);
    free(buffer);

    if (!success && response.body == NULL) {
        response.ok = 0;
    }
    return response;
}

void http_response_free(HttpResponse *response)
{
    if (response == NULL) {
        return;
    }
    free(response->body);
    response->body = NULL;
    response->length = 0;
}
