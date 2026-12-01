#pragma once

namespace slps::Input
{
    // Registers the gameplay key handler. Input is only observed, never consumed. Call on kDataLoaded.
    void Register();

    // Key capture for the menu's cycle key button: the next keyboard press becomes the bind, Esc cancels.
    void BeginCapture();
    void CancelCapture();
    [[nodiscard]] bool IsCapturing();

    // SKSE Menu Framework input callback. Returns true to swallow the press it captured.
    bool OnMenuInput(RE::InputEvent* a_event);
}
