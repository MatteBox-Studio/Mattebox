#pragma once
#include <cstdint>
// OLE MK_* and Qt mouse-button bits are mapped explicitly so this decision
// can be exercised without a desktop or synthetic input.
struct DragButtonState {
    bool decided = false;
    bool useOle = false;
    unsigned choose(bool touch, bool swapped, unsigned async, std::uint32_t keys, bool asyncBlocked = false) {
        if (touch) return async;
        unsigned ole = 0;
        if (keys & 0x0001) ole |= swapped ? 2u : 1u;
        if (keys & 0x0002) ole |= swapped ? 1u : 2u;
        if (keys & 0x0010) ole |= 4u;
        if (keys & 0x0020) ole |= 8u;
        if (keys & 0x0040) ole |= 16u;
        if (!decided && (async || ole)) { decided = true; useOle = !async && ole; }
        if (decided && !async && ole && asyncBlocked) useOle = true;
        if (useOle && async && !asyncBlocked) useOle = false;
        return useOle ? ole : async;
    }
};
