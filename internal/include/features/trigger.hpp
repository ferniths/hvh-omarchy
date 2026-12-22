// trigger.hpp — crosshair triggerbot.
//
// Fires when the crosshair is inside the triggerbot's radius on a live,
// visible enemy, gated by a hit-chance probability + an optional delay.
// The trigger writes the IN_ATTACK button into the usercmd (ref.buttons)
// when it fires; it does not own the silent-aim angles — those belong to
// the ragebot. When the trigger is on and the ragebot is off, the trigger
// sets the wire viewangles toward the hit point so a manual-style shot
// lands.
//
// run() is the last step of the CreateMove pipeline (after exploits), so
// the button it sets is the final attack expression for the tick.

#pragma once
#include "bridge.hpp"
#include "usercmd_ref.hpp"
#include "core/settings.hpp"

namespace hvh::features::trigger {

// Set the attack button + optional crosshair aim into ref when the
// triggerbot's fire condition passes. No-op when disabled.
void run(UserCmdRef& cmd, const BridgeSnapshot& b, Settings& s);

} // namespace hvh::features::trigger
