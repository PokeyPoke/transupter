#pragma once
#include <Arduino.h>

namespace History {
    struct Entry {
        char     lang;        // pair key
        uint32_t epoch;       // unix seconds (0 if unknown)
        String   src;
        String   dst;
    };

    void begin();
    void append(char lang, const String& src, const String& dst);
    int  count();             // up to 50
    bool get(int idx, Entry& out);   // idx 0 = newest
    void clear();
}
