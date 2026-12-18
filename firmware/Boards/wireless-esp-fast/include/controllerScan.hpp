#pragma once
#include <cstring>

namespace network {
inline constexpr char prefix[] = "MakerTiles-F1-";

// Associate only if the scan contains exactly one eligible controller.
// The caller filters for WPA2 on the fleet channel.
class ControllerScan {
    int index = -1;
    bool ambiguous = false;
public:
    void observe(int i, const char* ssid) {
        constexpr unsigned n = sizeof(prefix)-1;
        if (std::strncmp(ssid, prefix, n) ||
            std::strlen(ssid+n) != 12 || std::strspn(ssid+n, "0123456789ABCDEF") != 12) return;
        if (index >= 0) ambiguous = true;
        index = i;
    }
    int selected() const { return ambiguous ? -1 : index; }
};
}
