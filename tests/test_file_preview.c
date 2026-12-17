#include "file_preview.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    struct aether_preview_page page;
    const uint8_t text[] = "First\r\nSecond\nThird\tword";
    assert(!aether_preview_is_binary(text, sizeof(text) - 1));
    aether_preview_format(text, sizeof(text) - 1, false, &page);
    assert(page.consumed == sizeof(text) - 1);
    assert(!strcmp(page.rows[0], "First") && !strcmp(page.rows[1], "Second"));
    assert(!strcmp(page.rows[2], "Third word"));
    uint8_t bytes[512];
    memset(bytes, 'a', sizeof(bytes));
    size_t offset = 0;
    while (offset < sizeof(bytes)) {
        aether_preview_format(bytes + offset, sizeof(bytes) - offset, false, &page);
        assert(page.consumed && page.consumed <= AETHER_PREVIEW_ROWS * AETHER_PREVIEW_COLUMNS);
        offset += page.consumed;
    }
    bytes[0] = 0;
    bytes[1] = 0xff;
    assert(aether_preview_is_binary(bytes, sizeof(bytes)));
    aether_preview_format(bytes, sizeof(bytes), true, &page);
    assert(page.consumed == AETHER_PREVIEW_ROWS * (AETHER_PREVIEW_COLUMNS / 3u));
    assert(!strncmp(page.rows[0], "00 FF 61 ", 9));
    memset(bytes, '\n', sizeof(bytes));
    aether_preview_format(bytes, sizeof(bytes), false, &page);
    assert(page.consumed == AETHER_PREVIEW_ROWS && !page.rows[0][0]);
    aether_preview_format(NULL, 0, false, &page);
    assert(!page.consumed && !page.rows[0][0]);
    puts("file preview formatting tests passed");
    return 0;
}
