#include "Menu.h"

#include "Config.h"
#include "Input.h"
#include "POV.h"

// Header-only API: every function is resolved from SKSEMenuFramework.dll by name at call time.
#include <SKSEMenuFramework.h>

namespace slps::Menu
{
    namespace
    {
        constexpr auto SectionName = "SL Perspective Switch";
        constexpr std::int64_t PageVisibleMs = 500;

        // Every export this page calls. The header's ImGui wrappers don't null-check, so all of them must
        // exist before the page is registered; an older framework is then ignored instead of crashing.
        constexpr std::array RequiredExports{
            "AddSectionItem", "RegisterInpoutEvent", "IsAnyBlockingWindowOpened",
            "igCheckbox", "igSliderInt", "igSliderFloat", "igButton", "igSameLine", "igSpacing",
            "igTextUnformatted", "igTextColoredV", "igTextDisabledV", "igAlignTextToFramePadding", "igPushID_Str", "igPopID",
            "igIsItemHovered", "igBeginTooltip", "igEndTooltip", "igPushTextWrapPos", "igPopTextWrapPos", "igGetFontSize",
            "igIsItemDeactivatedAfterEdit"
        };

        namespace Color
        {
            constexpr ImGuiMCP::ImVec4 Section{ 180.0f / 255.0f, 160.0f / 255.0f, 240.0f / 255.0f, 1.0f };
            constexpr ImGuiMCP::ImVec4 Debug{ 220.0f / 255.0f, 90.0f / 255.0f, 90.0f / 255.0f, 1.0f };
        }

        // Tooltip width, in multiples of the font size.
        constexpr float TooltipWidth = 35.0f;

        bool g_registered = false;
        std::atomic<std::int64_t> g_lastDrawMs{ 0 };
        int g_headersDrawn = 0;  // reset every frame; only the render thread touches it

        // "- Name -" in colour, with a little space above every header but the first.
        void SectionHeader(const char* a_name, const ImGuiMCP::ImVec4& a_color = Color::Section)
        {
            if (g_headersDrawn++ > 0) {
                ImGuiMCP::Spacing();
            }
            ImGuiMCP::TextColored(a_color, "- %s -", a_name);
        }

        // Dim "(?)" after the widget drawn just before; the tooltip shows only while the marker is hovered.
        void HelpMarker(const char* a_text)
        {
            ImGuiMCP::SameLine();
            ImGuiMCP::TextDisabled("(?)");
            if (ImGuiMCP::IsItemHovered() && ImGuiMCP::BeginTooltip()) {
                ImGuiMCP::PushTextWrapPos(ImGuiMCP::GetFontSize() * TooltipWidth);
                ImGuiMCP::TextUnformatted(a_text);
                ImGuiMCP::PopTextWrapPos();
                ImGuiMCP::EndTooltip();
            }
        }

        void Checkbox(const Config::BoolDef& a_def, const Settings& a_settings, void (*a_onChange)(bool) = nullptr)
        {
            bool value = a_settings.*a_def.member;
            if (ImGuiMCP::Checkbox(a_def.label, &value)) {
                Config::Modify([&](Settings& a_change) { a_change.*a_def.member = value; });
                logger::info("Menu: {} {}", a_def.label, value ? "on" : "off");
                if (a_onChange) {
                    a_onChange(value);
                }
            }
            HelpMarker(a_def.tooltip);
        }

        // Sliders update Config while dragging and write the INI once, when the drag ends.
        void Slider(const Config::IntDef& a_def, const Settings& a_settings)
        {
            int value = a_settings.*a_def.member;
            if (ImGuiMCP::SliderInt(a_def.label, &value, a_def.min, a_def.max, a_def.format)) {
                const auto snapped = core::SnapClamp(value, a_def.min, a_def.max, a_def.step);
                Config::Modify([&](Settings& a_change) { a_change.*a_def.member = snapped; }, false);
            }
            // Checked before HelpMarker, which draws another item.
            if (ImGuiMCP::IsItemDeactivatedAfterEdit()) {
                Config::Save();
                logger::info("Menu: {} set to {}", a_def.label, Config::Get().get()->*a_def.member);
            }
            HelpMarker(a_def.tooltip);
        }

        void Slider(const Config::FloatDef& a_def, const Settings& a_settings)
        {
            float value = a_settings.*a_def.member;
            if (ImGuiMCP::SliderFloat(a_def.label, &value, a_def.min, a_def.max, a_def.format)) {
                const auto snapped = core::SnapClamp(value, a_def.min, a_def.max, a_def.step);
                Config::Modify([&](Settings& a_change) { a_change.*a_def.member = snapped; }, false);
            }
            if (ImGuiMCP::IsItemDeactivatedAfterEdit()) {
                Config::Save();
                logger::info("Menu: {} set to {:.2f}", a_def.label, Config::Get().get()->*a_def.member);
            }
            HelpMarker(a_def.tooltip);
        }

        // "Cycle key: Num 4 [Clear] (?)". Clicking the key name captures the next key press; Esc or a
        // second click cancels.
        void KeyRow(const Config::KeyDef& a_def, const Settings& a_settings)
        {
            const bool capturing = Input::IsCapturing();
            ImGuiMCP::PushID(a_def.key);

            ImGuiMCP::AlignTextToFramePadding();
            ImGuiMCP::TextUnformatted(std::format("{}:", a_def.label).c_str());
            ImGuiMCP::SameLine();
            const auto name = capturing ? "Press a key..."s : core::KeyName(a_settings.*a_def.member);
            if (ImGuiMCP::Button(std::format("{}##key", name).c_str())) {
                if (capturing) {
                    Input::CancelCapture();
                } else {
                    Input::BeginCapture();
                }
            }

            ImGuiMCP::SameLine();
            if (ImGuiMCP::Button("Clear")) {
                Input::CancelCapture();
                Config::Modify([&](Settings& a_change) { a_change.*a_def.member = core::UnboundKey; });
                logger::info("Menu: {} cleared", a_def.label);
            }
            HelpMarker(a_def.tooltip);
            ImGuiMCP::PopID();
        }

        void OnEnabledChanged(bool a_enabled)
        {
            // The menu draws on its own thread; the camera is only touched on the main thread.
            if (auto* tasks = SKSE::GetTaskInterface()) {
                tasks->AddTask([a_enabled] { POV::SetEnabled(a_enabled); });
            }
        }

        void OnDebugChanged(bool)
        {
            Config::ApplyLogLevel();
        }

        void __stdcall Render()
        {
            g_lastDrawMs = core::NowMs();
            g_headersDrawn = 0;
            const auto settings = Config::Get();

            SectionHeader("General");
            Checkbox(Config::Enabled, *settings, OnEnabledChanged);
            Checkbox(Config::PlayerOnly, *settings);

            SectionHeader("Keybinds");
            KeyRow(Config::CycleKey, *settings);

            SectionHeader("Look");
            Slider(Config::HorizontalRange, *settings);
            Slider(Config::VerticalRange, *settings);
            Slider(Config::LookSpeed, *settings);

            SectionHeader("Clipping");
            Slider(Config::NearClip, *settings);
            Checkbox(Config::CloseNeck, *settings);
            Slider(Config::LookDownPush, *settings);

            SectionHeader("Debug", Color::Debug);
            Checkbox(Config::DebugLogging, *settings, OnDebugChanged);
        }

        bool __stdcall OnInput(RE::InputEvent* a_event)
        {
            return Input::OnMenuInput(a_event);
        }
    }

    void Register()
    {
        const HMODULE module = ::GetModuleHandleW(L"SKSEMenuFramework");
        if (!module) {
            logger::info("Menu: SKSE Menu Framework isn't loaded, settings come from the INI only");
            return;
        }
        for (const auto* name : RequiredExports) {
            if (!::GetProcAddress(module, name)) {
                logger::warn("Menu: SKSE Menu Framework is missing '{}' (too old?), settings come from the INI only", name);
                return;
            }
        }

        SKSEMenuFramework::SetSection(SectionName);
        SKSEMenuFramework::AddSectionItem("Settings", Render);
        SKSEMenuFramework::AddInputEvent(OnInput);  // owned by the framework for the rest of the session
        g_registered = true;
        logger::info("Menu: settings page registered (framework {:.2f})", SKSEMenuFramework::GetMenuFrameworkVersion());
    }

    bool IsBlockingWindowOpen()
    {
        return g_registered && SKSEMenuFramework::IsAnyBlockingWindowOpened();
    }

    bool IsPageVisible()
    {
        return g_registered && SKSEMenuFramework::IsAnyBlockingWindowOpened() && core::NowMs() - g_lastDrawMs.load() < PageVisibleMs;
    }
}
