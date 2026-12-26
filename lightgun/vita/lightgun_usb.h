#pragma once
// The interface of the Vita's gun driver (driver.c, a kernel plugin) to a program. Every call returns a negative error if it fails.
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum { LIGHTGUN_ARRIVED = 1, LIGHTGUN_LEFT = 2, LIGHTGUN_REPORT = 3 };
typedef struct LightgunEvent {
    uint32_t gun;              // a new number each time a gun is plugged in
    uint8_t kind, size;        // size: of the report
    uint16_t product;          // arrived
    uint8_t data[16];          // report: the report id first. arrived: where the gun is plugged in, as the system tells it
} LightgunEvent;
int lightgunUsbOpen(void);     // from now on the events are this program's; the guns that are there arrive (again)
int lightgunUsbRead(LightgunEvent* out, int most, unsigned timeout_us);   // how many; 0 after the time
int lightgunUsbCommand(uint32_t gun, const char* text);                   // two letters; refuses the ones that are not known to be safe
int lightgunUsbString(uint32_t gun, int product, int language);           // reads the maker's (0) or the product's (1) name string once: how the gun is calibrated
#ifdef __cplusplus
}
#endif
