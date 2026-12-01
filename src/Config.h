#pragma once

#include "Core.h"

namespace slps
{
    // Every setting. Read with Config::Get(), change with Config::Modify().
    // Defaults live only in the definitions below; Config::Defaults() fills this struct from them.
    struct Settings
    {
        bool enabled{};
        bool playerOnly{};
        bool debugLogging{};

        std::uint32_t cycleKey{};

        int horizontalRange{};
        int verticalRange{};
        float lookSpeed{};

        float nearClip{};
        bool closeNeck{};
        float lookDownPush{};
    };

    namespace Config
    {
        // One definition per setting: INI location, menu label, default, range and tooltip.
        // Every setting on the menu has a tooltip, shown on its (?) marker.
        struct BoolDef
        {
            const char* section;
            const char* key;
            const char* label;
            const char* comment;
            const char* tooltip;
            bool Settings::*member;
            bool def;
        };

        struct KeyDef
        {
            const char* section;
            const char* key;
            const char* label;
            const char* comment;
            const char* tooltip;
            std::uint32_t Settings::*member;
            std::uint32_t def;
        };

        struct IntDef
        {
            const char* section;
            const char* key;
            const char* label;
            const char* comment;
            const char* tooltip;
            int Settings::*member;
            int def;
            int min;
            int max;
            int step;
            const char* format;  // menu slider
        };

        struct FloatDef
        {
            const char* section;
            const char* key;
            const char* label;
            const char* comment;
            const char* tooltip;
            float Settings::*member;
            float def;
            float min;
            float max;
            float step;
            const char* format;  // menu slider
            int decimals;        // INI
        };

        inline constexpr BoolDef Enabled{ "General", "bEnabled", "Enabled",
            "; Master switch. 0 = off.",
            "Turns the mod on or off.",
            &Settings::enabled, true };
        inline constexpr BoolDef PlayerOnly{ "General", "bPlayerOnly", "Player only scenes",
            "; Only cycle through the scene you're in. 0 = also other scenes nearby, closest first.",
            "On: the cycle key only works in a scene you're in. Off: it also goes through other SexLab scenes nearby, closest first, even when you're not in one. Default on.",
            &Settings::playerOnly, true };
        inline constexpr BoolDef DebugLogging{ "General", "bDebugLogging", "Debug logging",
            "; Extra detail in the log. 0 = off.",
            "Writes extra detail to " MOD_NAME ".log. Leave it off unless you're reporting a problem.",
            &Settings::debugLogging, false };
        inline constexpr KeyDef CycleKey{ "Keys", "iCycleHotkey", "Cycle key",
            "; Next POV in the scene. 0 = unbound. https://ck.uesp.net/wiki/Input_Script#DXScanCodes",
            "Switches the view: default camera, your eyes, each partner's eyes, then back to the default camera.",
            &Settings::cycleKey, 59 };
        inline constexpr IntDef HorizontalRange{ "Look", "iHorizontalRange", "Horizontal look range",
            "; Total left/right look range in degrees (10-360). 360 = no limit.",
            "How far you can look left and right, in total, centred on where the head faces. 190 = 95 degrees each way. 360 = no limit. Default 190.",
            &Settings::horizontalRange, 190, 10, core::NoLimitRange, 1, "%d degrees" };
        inline constexpr IntDef VerticalRange{ "Look", "iVerticalRange", "Vertical look range",
            "; Total up/down look range in degrees (10-360). 360 = no limit.",
            "How far you can look up and down, in total, measured from the horizon. Past 90 degrees each way the view tips over backwards. Default 190.",
            &Settings::verticalRange, 190, 10, core::NoLimitRange, 1, "%d degrees" };
        inline constexpr FloatDef LookSpeed{ "Look", "fLookSpeed", "Look speed",
            "; Look speed multiplier (0.1-10). 1 = free camera (tfc) speed.",
            "Turn speed while looking through someone's eyes. 1 = same as the free camera (tfc). Default 1.",
            &Settings::lookSpeed, 1.0f, 0.1f, 10.0f, 0.05f, "%.2fx", 2 };
        inline constexpr FloatDef NearClip{ "Clipping", "fNearClip", "Near clip distance",
            "; Closest distance drawn during a POV, in units (1-15). 15 = game default.",
            "Lower values stop your chest and shoulders being cut open when you look down. Very low values can make far-away surfaces flicker. Only used during a POV. Default 5.",
            &Settings::nearClip, 5.0f, 1.0f, 15.0f, 0.5f, "%.1f", 1 };
        inline constexpr BoolDef CloseNeck{ "Clipping", "bCloseNeck", "Close the neck",
            "; Shrinks the hidden head so the neck has no open hole. 0 = off.",
            "Shrinks the hidden head of the actor you look through, so the top of the neck closes instead of showing a hole. Turn off if it clashes with head physics or another camera mod. Default off.",
            &Settings::closeNeck, false };
        inline constexpr FloatDef LookDownPush{ "Clipping", "fLookDownPush", "Look down push",
            "; Moves the camera forward as you look down, in units (0-20). 0 = off.",
            "Moves the camera forward the further you look down, so it clears your chest. 0 = off. Default 6.",
            &Settings::lookDownPush, 6.0f, 0.0f, 20.0f, 0.5f, "%.1f", 1 };

        // Current settings. Cheap, safe from any thread, and never changes under the caller.
        [[nodiscard]] std::shared_ptr<const Settings> Get();

        // Every setting at its default, taken from the definitions above.
        [[nodiscard]] Settings Defaults();

        // Writes a fresh INI with every default and comment. The build uses it to make the packaged INI,
        // and Load() uses it when the INI is missing, so the two are always identical.
        bool WriteDefaultIni(const std::filesystem::path& a_path);

        // Reads the INI, creating it with defaults if it's missing. Called at startup, on every game load
        // and when a POV starts.
        void Load();

        // Applies a change. a_save = false skips writing the INI (a slider mid-drag).
        void Modify(const std::function<void(Settings&)>& a_change, bool a_save = true);

        // Writes every setting to the INI. Comments and unknown keys already in the file are kept.
        void Save();

        // Sets the spdlog level from bDebugLogging.
        void ApplyLogLevel();
    }
}
