#include "light_gun_transport.h"
// Windows and Linux: no transport for the guns' controller mode yet. There a gun is the mouse it reports itself as (docs/lightguns.md).
namespace uc { std::unique_ptr<GunTransport> open_gun_transport() { return nullptr; } }
