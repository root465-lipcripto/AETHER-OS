#include "service_config.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    struct aether_service_spec out[AETHER_SERVICE_MAX]; size_t count = 0;
    const char good[] = "\r\nworker|always|read+net|hello world|\r\nfail|on-failure|none\n";
    assert(aether_service_config_parse(good, sizeof(good) - 1, out, 4, &count));
    assert(count == 2 && !strcmp(out[0].name, "worker") && out[0].policy == SERVICE_ALWAYS);
    assert(out[0].rights == 9 && out[0].args.count == 2);
    assert(!strcmp(out[0].args.values[0], "hello world") && !out[0].args.values[1][0]);
    assert(out[1].policy == SERVICE_ON_FAILURE && out[1].rights == 0);
    const char *bad[] = {"a|never|none\na|always|net", "../a|never|none", "a|bad|none",
        "a|never|write", "a|never", "a|never|none|\x01", "a|never|none|"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]) - 1; ++i)
        assert(!aether_service_config_parse(bad[i], strlen(bad[i]), out, 4, &count));
    assert(aether_service_config_parse(bad[6], strlen(bad[6]), out, 4, &count));
    assert(count == 1 && out[0].args.count == 1);
    assert(!aether_service_config_parse(good, sizeof(good) - 1, out, 1, &count));
    char long_arg[100] = "a|never|none|";
    memset(long_arg + strlen(long_arg), 'x', 64); long_arg[77] = 0;
    assert(!aether_service_config_parse(long_arg, strlen(long_arg), out, 4, &count));
    const char aliases[] = "one=worker|never|none\ntwo=worker|always|net\n";
    assert(aether_service_config_parse(aliases, sizeof(aliases) - 1, out, 4, &count));
    assert(count == 2 && !strcmp(out[0].name, "one") && !strcmp(out[1].image, "worker"));
    const char *bad_aliases[] = {"=x|never|none", "x=|never|none", "x=y=z|never|none",
                                "x=a|never|none\nx=b|never|none"};
    for (size_t i = 0; i < sizeof(bad_aliases) / sizeof(bad_aliases[0]); ++i)
        assert(!aether_service_config_parse(bad_aliases[i], strlen(bad_aliases[i]), out, 4, &count));
    assert(aether_service_config_parse(aliases, sizeof(aliases) - 1, out, 4, &count));
    uint8_t allowed[AETHER_SERVICE_MAX][AETHER_SERVICE_MAX];
    const char acl[] = "one|two\r\n";
    assert(aether_service_acl_parse(acl, sizeof(acl) - 1, out, count, allowed));
    assert(allowed[0][1] && !allowed[1][0]);
    const char *bad_acl[] = {"one|one", "one|missing", "one|two\none|two", "one||two", "|two"};
    for (size_t i = 0; i < sizeof(bad_acl) / sizeof(bad_acl[0]); ++i)
        assert(!aether_service_acl_parse(bad_acl[i], strlen(bad_acl[i]), out, count, allowed));
    puts("Service configuration validation passed");
    return 0;
}
