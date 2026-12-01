#include "Config.h"

#include <SimpleIni.h>

#include <fstream>

namespace slps::Config
{
    namespace
    {
        constexpr auto IniPath = "Data/SKSE/Plugins/" MOD_NAME ".ini";

        std::atomic<std::shared_ptr<const Settings>> g_settings{ std::make_shared<const Settings>(Defaults()) };
        std::mutex g_writeLock;

        bool ReadBool(const CSimpleIniA& a_ini, const BoolDef& a_def)
        {
            return a_ini.GetBoolValue(a_def.section, a_def.key, a_def.def);
        }

        // SimpleIni reads decimal, and hex with a 0x prefix.
        std::uint32_t ReadKey(const CSimpleIniA& a_ini, const KeyDef& a_def)
        {
            const auto value = a_ini.GetLongValue(a_def.section, a_def.key, static_cast<long>(a_def.def));
            if (value < 0 || value > static_cast<long>(core::MaxKeyboardKey)) {
                logger::warn("Config: {} = {} isn't a keyboard scan code (0-255), using {}", a_def.key, value, a_def.def);
                return a_def.def;
            }
            return static_cast<std::uint32_t>(value);
        }

        int ReadInt(const CSimpleIniA& a_ini, const IntDef& a_def)
        {
            const auto value = a_ini.GetLongValue(a_def.section, a_def.key, a_def.def);
            const auto clamped = static_cast<int>(std::clamp(value, static_cast<long>(a_def.min), static_cast<long>(a_def.max)));
            if (clamped != value) {
                logger::warn("Config: {} = {} is outside {} to {}, using {}", a_def.key, value, a_def.min, a_def.max, clamped);
            }
            return clamped;
        }

        float ReadFloat(const CSimpleIniA& a_ini, const FloatDef& a_def)
        {
            const auto value = static_cast<float>(a_ini.GetDoubleValue(a_def.section, a_def.key, a_def.def));
            if (!std::isfinite(value)) {
                logger::warn("Config: {} isn't a number, using {}", a_def.key, a_def.def);
                return a_def.def;
            }
            const auto clamped = std::clamp(value, a_def.min, a_def.max);
            if (clamped != value) {
                logger::warn("Config: {} = {} is outside {} to {}, using {}", a_def.key, value, a_def.min, a_def.max, clamped);
            }
            return clamped;
        }

        // Re-adds the key so it gets the current comment and the canonical order. Keys this mod
        // doesn't know stay where they are.
        void Write(CSimpleIniA& a_ini, const char* a_section, const char* a_key, const std::string& a_value, const char* a_comment)
        {
            a_ini.Delete(a_section, a_key);
            a_ini.SetValue(a_section, a_key, a_value.c_str(), a_comment);
        }

        // SimpleIni puts a blank line before every comment. Keep one only before each section.
        std::string Compact(const std::string& a_text)
        {
            std::string result;
            std::size_t start = 0;
            while (start < a_text.size()) {
                auto end = a_text.find('\n', start);
                if (end == std::string::npos) {
                    end = a_text.size();
                }
                const auto line = core::Trim(std::string_view(a_text).substr(start, end - start));
                start = end + 1;
                if (line.empty()) {
                    continue;
                }
                if (line.front() == '[' && !result.empty()) {
                    result += '\n';
                }
                result += line;
                result += '\n';
            }
            return result;
        }

        bool WriteFile(const CSimpleIniA& a_ini, const std::filesystem::path& a_path)
        {
            std::string text;
            if (a_ini.Save(text) < 0) {
                return false;
            }
            std::ofstream file(a_path, std::ios::trunc);
            file << Compact(text);
            return static_cast<bool>(file);
        }

        // Missing keys read as their defaults, so an empty INI gives Defaults().
        Settings Read(const CSimpleIniA& a_ini)
        {
            Settings settings;
            settings.enabled = ReadBool(a_ini, Enabled);
            settings.playerOnly = ReadBool(a_ini, PlayerOnly);
            settings.debugLogging = ReadBool(a_ini, DebugLogging);
            settings.cycleKey = ReadKey(a_ini, CycleKey);
            settings.horizontalRange = ReadInt(a_ini, HorizontalRange);
            settings.verticalRange = ReadInt(a_ini, VerticalRange);
            settings.lookSpeed = ReadFloat(a_ini, LookSpeed);
            settings.nearClip = ReadFloat(a_ini, NearClip);
            settings.closeNeck = ReadBool(a_ini, CloseNeck);
            settings.lookDownPush = ReadFloat(a_ini, LookDownPush);
            return settings;
        }

        // a_merge keeps whatever else is already in the file (unknown keys); otherwise it starts empty.
        bool WriteSettings(const Settings& a_settings, const std::filesystem::path& a_path, bool a_merge)
        {
            CSimpleIniA ini;
            ini.SetUnicode();
            if (a_merge && std::filesystem::exists(a_path)) {
                ini.LoadFile(a_path.c_str());
            }

            const auto writeBool = [&](const BoolDef& a_def) {
                Write(ini, a_def.section, a_def.key, a_settings.*a_def.member ? "1" : "0", a_def.comment);
            };
            const auto writeKey = [&](const KeyDef& a_def) {
                Write(ini, a_def.section, a_def.key, std::to_string(a_settings.*a_def.member), a_def.comment);
            };
            const auto writeInt = [&](const IntDef& a_def) {
                Write(ini, a_def.section, a_def.key, std::to_string(a_settings.*a_def.member), a_def.comment);
            };
            const auto writeFloat = [&](const FloatDef& a_def) {
                Write(ini, a_def.section, a_def.key, std::format("{:.{}f}", a_settings.*a_def.member, a_def.decimals), a_def.comment);
            };

            writeBool(Enabled);
            writeBool(PlayerOnly);
            writeBool(DebugLogging);
            writeKey(CycleKey);
            writeInt(HorizontalRange);
            writeInt(VerticalRange);
            writeFloat(LookSpeed);
            writeFloat(NearClip);
            writeBool(CloseNeck);
            writeFloat(LookDownPush);

            if (!WriteFile(ini, a_path)) {
                logger::error("Config: could not save {}", a_path.string());
                return false;
            }
            logger::debug("Config: saved");
            return true;
        }

        void SaveLocked(const Settings& a_settings)
        {
            WriteSettings(a_settings, IniPath, true);
        }
    }

    std::shared_ptr<const Settings> Get()
    {
        return g_settings.load();
    }

    Settings Defaults()
    {
        return Read(CSimpleIniA{});
    }

    bool WriteDefaultIni(const std::filesystem::path& a_path)
    {
        return WriteSettings(Defaults(), a_path, false);
    }

    void Load()
    {
        const std::scoped_lock lock(g_writeLock);

        CSimpleIniA ini;
        ini.SetUnicode();
        const bool exists = std::filesystem::exists(IniPath);
        if (exists && ini.LoadFile(IniPath) < 0) {
            logger::warn("Config: could not read {}, using defaults", IniPath);
        }

        const auto settings = std::make_shared<Settings>(Read(ini));
        logger::info("Config: enabled={} playerOnly={} cycleKey={} ({}) horizontalRange={} verticalRange={} lookSpeed={:.2f} nearClip={:.1f} closeNeck={} "
                     "lookDownPush={:.1f} debug={}",
            settings->enabled, settings->playerOnly, core::KeyName(settings->cycleKey), settings->cycleKey, settings->horizontalRange,
            settings->verticalRange, settings->lookSpeed, settings->nearClip, settings->closeNeck, settings->lookDownPush, settings->debugLogging);
        g_settings.store(settings);

        if (!exists) {
            logger::info("Config: {} not found, creating it with defaults", IniPath);
            WriteDefaultIni(IniPath);
        }
    }

    void Modify(const std::function<void(Settings&)>& a_change, bool a_save)
    {
        const std::scoped_lock lock(g_writeLock);
        auto settings = std::make_shared<Settings>(*g_settings.load());
        a_change(*settings);
        g_settings.store(settings);
        if (a_save) {
            SaveLocked(*settings);
        }
    }

    void Save()
    {
        const std::scoped_lock lock(g_writeLock);
        SaveLocked(*g_settings.load());
    }

    void ApplyLogLevel()
    {
        const auto level = Get()->debugLogging ? spdlog::level::debug : spdlog::level::info;
        spdlog::set_level(level);
        spdlog::flush_on(level);
    }
}
