#pragma once
#include <Arduino.h>

namespace Portal {
    // Returns when the user submits via the portal, or when `cancel()` returns true.
    // mode: "wifi" or "keys".
    bool run(const String& mode, bool (*cancel)());
}
