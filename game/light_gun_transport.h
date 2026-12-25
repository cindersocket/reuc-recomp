#pragma once
#include "gun_calibration.h"
#include <cstdint>
#include <functional>
#include <memory>
#include <string_view>
#include <vector>
namespace uc {
// The RS3 guns as devices of this system: their USB reports in, two-letter commands out over the serial port each gun has beside its HID interface. macOS has light_gun_macos.cpp;
// tests bring their own.
struct GunEvent {
    enum class Kind:uint8_t { arrived,left,report } kind=Kind::report;
    uint64_t id=0;                          // the same for the same plugged-in gun; the two guns' serial numbers are equal and tell nothing
    uint16_t vendor=0,product=0;            // arrived
    bool readable=true;                     // arrived: false when the system refuses to open it (macOS: Input Monitoring is not allowed)
    std::vector<uint8_t> report;            // the report id first
};
struct GunTransport {
    virtual ~GunTransport()=default;
    virtual void poll(std::vector<GunEvent>& out,unsigned timeout_ms)=0;   // waits for something to happen; always the same thread
    virtual bool command(uint64_t id,std::string_view text)=0;             // another thread than poll()'s; takes about 0.1 s: the gun needs that long before the next command
    virtual bool calibrate(uint64_t,const std::vector<GunRead>&) { return false; }   // command()'s thread: these reads of the gun's name strings, each once and in this order; stops at the first that fails
};
// Called on the reader's thread (the system's device callbacks belong to the thread that asked for them). Null on a system without a transport.
std::unique_ptr<GunTransport> open_gun_transport();
}
