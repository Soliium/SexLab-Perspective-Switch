#pragma once

// First-person POV cycling during SexLab scenes. Everything here runs on the main thread.
namespace slps::POV
{
    // Listens for the player's death. Call on kDataLoaded.
    void Register();

    // Cycle key: default camera -> your eyes -> partner 1 -> ... -> default camera. With bPlayerOnly off,
    // the other scenes nearby follow, closest first.
    void Cycle();

    // Back to the default camera, with every hidden head shown again. Safe to call when no POV is active.
    void Restore(std::string_view a_reason);

    // Off ends any POV.
    void SetEnabled(bool a_enabled);

    // kPreLoadGame: ends any POV and forgets the target.
    void OnGameLoad();

    // Free camera hooks (Hooks.cpp).
    void OnFreeCameraUpdate(RE::FreeCameraState* a_freeCamera);
    void OnFreeCameraEnded();
    // Fills in the POV's look direction and returns true while a POV is active.
    bool OverrideRotation(RE::NiQuaternion& a_rotation);
}
