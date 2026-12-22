#pragma once
#include <cstdint>
#include "guest_base.h"
namespace uc {
void guest_mem_init();          // idempotent; reserves 1 GB, commits MEM1 (24 MB) and MEM2 (64 MB)
GuestBase guest_mem_base();
}
