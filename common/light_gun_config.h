#pragma once
#include "input_config.h"
#include "gun_settings.h"
namespace uc {
// The "lightgun" object of config.json: {"reload":"magazine|button","offscreen":["off|shoot|aim", the second player's],"edge":"any|bottom","edge_size":1..20,"bindings":{action:[...]}}. No object gives the
// defaults; a malformed one throws std::invalid_argument("config: lightgun: ..."). Unknown keys are refused.
std::optional<std::string> validate_light_gun(const GunSettings&);
GunSettings light_gun_from_config(const ConfigDocument&);
const Bindings& first_gun_bindings();   // the default of the first versions: rear button to pick up, with a sweep the knife, with the trigger a grenade; front button to pause
void store_light_gun(ConfigDocument&,const GunSettings&);
}
