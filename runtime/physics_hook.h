#pragma once
#include "ppc_rt.h"
// Lets a platform run the rigid bodies' step (game/game_pacing.cpp) beside the game's logic: runtime/hle/physics_split.h. Not set: the step runs where it is called.
namespace uc {
inline bool (*physics_beside)(ppc::Ctx&, void (*step)(ppc::Ctx&)) = nullptr;   // true: the step runs or will run somewhere else
inline void (*physics_ready)(ppc::Ctx&) = nullptr;                             // before anything else touches the bodies: waits for that step
}
