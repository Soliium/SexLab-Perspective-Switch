#include "Input.h"

#include "Config.h"
#include "Menu.h"
#include "POV.h"

namespace slps::Input
{
    namespace
    {
        std::atomic<bool> g_capturing{ false };

        // A keyboard key going down, or nothing.
        std::optional<std::uint32_t> KeyDown(const RE::InputEvent* a_event)
        {
            if (a_event->GetEventType() != RE::INPUT_EVENT_TYPE::kButton || a_event->GetDevice() != RE::INPUT_DEVICE::kKeyboard) {
                return std::nullopt;
            }
            const auto* button = a_event->AsButtonEvent();
            if (!button || !button->IsDown()) {
                return std::nullopt;
            }
            const auto key = button->GetIDCode();
            return key != core::UnboundKey && key <= core::MaxKeyboardKey ? std::optional{ key } : std::nullopt;
        }

        // A game menu, the console, text entry or a framework window has the keyboard.
        bool IsInputBlocked()
        {
            if (const auto* controlMap = RE::ControlMap::GetSingleton(); controlMap && controlMap->GetRuntimeData().textEntryCount > 0) {
                return true;
            }
            auto* ui = RE::UI::GetSingleton();
            if (!ui || ui->GameIsPaused() || ui->IsModalMenuOpen() || ui->IsApplicationMenuOpen()) {
                return true;
            }
            return Menu::IsBlockingWindowOpen();
        }

        // Runs on the main thread (BSInputDeviceManager dispatch).
        class KeySink final : public RE::BSTEventSink<RE::InputEvent*>
        {
        public:
            static KeySink* Get()
            {
                static KeySink sink;
                return &sink;
            }

            RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* a_event, RE::BSTEventSource<RE::InputEvent*>*) override
            {
                if (!a_event || g_capturing.load()) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                const auto settings = Config::Get();
                if (!settings->enabled || settings->cycleKey == core::UnboundKey) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                for (const auto* event = *a_event; event; event = event->next) {
                    const auto key = KeyDown(event);
                    if (!key || *key != settings->cycleKey) {
                        continue;
                    }
                    if (IsInputBlocked()) {
                        logger::debug("Input: cycle key ignored, a menu or text input is open");
                        continue;
                    }
                    POV::Cycle();
                }
                return RE::BSEventNotifyControl::kContinue;
            }
        };
    }

    void Register()
    {
        if (auto* input = RE::BSInputDeviceManager::GetSingleton()) {
            input->AddEventSink(KeySink::Get());
            logger::info("Input: listening for the cycle key");
        } else {
            logger::error("Input: no input device manager, the cycle key won't work");
        }
    }

    void BeginCapture()
    {
        g_capturing = true;
        logger::debug("Input: waiting for a key for {}", Config::CycleKey.label);
    }

    void CancelCapture()
    {
        g_capturing = false;
    }

    bool IsCapturing()
    {
        return g_capturing.load();
    }

    bool OnMenuInput(RE::InputEvent* a_event)
    {
        if (!g_capturing.load() || !a_event) {
            return false;
        }
        if (!Menu::IsPageVisible()) {
            CancelCapture();
            return false;
        }
        // Only the captured key press is swallowed. Releases and other devices pass through.
        const auto key = KeyDown(a_event);
        if (!key) {
            return false;
        }
        CancelCapture();
        if (*key == core::EscapeKey) {
            logger::debug("Input: capture cancelled");
            return true;
        }
        Config::Modify([&](Settings& a_change) { a_change.cycleKey = *key; });
        logger::info("Menu: {} set to {} ({})", Config::CycleKey.label, core::KeyName(*key), *key);
        return true;
    }
}
