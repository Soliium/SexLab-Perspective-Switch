#pragma once

namespace slps::Menu
{
    // Adds the "SL Perspective Switch" page to SKSE Menu Framework if it's installed and has every
    // function the page uses. Without it the mod runs from the INI. Call on kPostLoad.
    void Register();

    // Any SKSE Menu Framework window that blocks game input is open.
    [[nodiscard]] bool IsBlockingWindowOpen();

    // The settings page drew within the last half second, so the menu is open on it.
    [[nodiscard]] bool IsPageVisible();
}
