#ifndef AETHER_BROWSER_URL_H
#define AETHER_BROWSER_URL_H
#include <stdbool.h>
#include <stdint.h>
#define AETHER_BROWSER_URL_MAX 256u
struct aether_browser_url {
    char host[128], authority[144], target[192], fragment[64];
    uint8_t address[16];
    uint16_t port;
    bool literal, secure;
};
bool aether_browser_http_url(const char *text, struct aether_browser_url *out);
bool aether_browser_http_resolve(const char *base, const char *reference,
                                 char out[AETHER_BROWSER_URL_MAX]);
#endif
