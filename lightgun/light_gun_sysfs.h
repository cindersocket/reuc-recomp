#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>
namespace lightgun {
// The RS3 guns as Linux's /sys shows them, readable by everyone and without opening a device. Only files are read here: a test gives it a tree of its own.
struct GunNode {
    std::filesystem::path device;            // its directory in /sys/bus/usb/devices: the interfaces hang below it
    std::string identity;                    // the socket and the number the system gave it: another one after every plugging in. The two guns' serial numbers are equal and tell nothing
    uint16_t vendor=0,product=0;
    unsigned bus=0,address=0;                // /dev/bus/usb/BBB/DDD
    uint8_t maker_string=0,product_string=0; // where its descriptor says the two name strings are; 0 for none
    std::string hidraw;                      // "hidraw3"; empty while the system is still setting it up
};
std::vector<GunNode> scan_gun_nodes(const std::filesystem::path& usb_devices="/sys/bus/usb/devices");
std::string gun_serial_port(const std::filesystem::path& device);   // "ttyACM0" (the system's driver) or "ttyUSB0" (the maker's); empty while there is none: it comes later than the rest
bool gun_readable(uint16_t vendor,uint16_t product);                // one of these guns is there and this user may read it as a controller
}
