// SPDX-License-Identifier: MIT
#include <stdlib.h>
#include <string.h>

// The launcher passes a canonical list of enabled title IDs for this session.
// Hooks use exact IDs, so one switch can never match a longer ID by prefix.
int gcnllr_title_mod_enabled(const char* id) {
    const char* list = getenv("GCNLLR_TITLE_MODS");
    if (!list || !id || !*id) return 0;
    const size_t length = strlen(id);
    while (*list) {
        const size_t size = strcspn(list, ",");
        if (size == length && memcmp(list, id, size) == 0) return 1;
        list += size;
        if (*list) ++list;
    }
    return 0;
}
