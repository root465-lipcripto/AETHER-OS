#ifndef AETHER_SERVICE_CONFIG_H
#define AETHER_SERVICE_CONFIG_H

#include "include/aether.h"

#define AETHER_SERVICE_MAX 4u
#define AETHER_SERVICE_CONFIG_MAX 1024u
#define AETHER_SERVICE_NAME_MAX 56u
#define AETHER_SERVICE_FILE_CAPS_MAX AETHER_TASK_FILE_CAPS_MAX

enum aether_service_policy { SERVICE_NEVER, SERVICE_ON_FAILURE, SERVICE_ALWAYS };
struct aether_service_spec {
    char name[AETHER_SERVICE_NAME_MAX + 1u];
    char image[AETHER_SERVICE_NAME_MAX + 1u];
    uint32_t name_length, image_length, rights;
    enum aether_service_policy policy;
    struct aether_task_file_cap file_caps[AETHER_SERVICE_FILE_CAPS_MAX];
    uint32_t file_cap_count;
    struct aether_task_args args;
};

/* [name=]image|policy|global-rights|cap:file:rights|argument... */
bool aether_service_config_parse(const char *text, size_t length,
    struct aether_service_spec *out, size_t capacity, size_t *count);

/* allowed[initiator][target] is set only for explicitly listed pairs. */
bool aether_service_acl_parse(const char *text, size_t length,
    const struct aether_service_spec *specs, size_t count,
    uint8_t allowed[AETHER_SERVICE_MAX][AETHER_SERVICE_MAX]);

#endif
