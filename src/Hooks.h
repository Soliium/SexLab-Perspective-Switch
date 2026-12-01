#pragma once

namespace slps::Hooks
{
    // Wraps FreeCameraState End, Update and GetRotation (vtable slots 2, 3, 4 on SE and AE). Call from a
    // task queued on the first kPostLoadGame / kNewGame, so the Update hook sits outside any other mod's
    // that wraps the same slot at load (SL Immersive Camera, SmoothCam) and has the last word on the
    // camera position. Safe to call more than once.
    void Install();

    // The GetRotation that was in the slot before this mod's hook. Used to measure look input.
    void OriginalGetRotation(RE::FreeCameraState* a_state, RE::NiQuaternion& a_rotation);
}
