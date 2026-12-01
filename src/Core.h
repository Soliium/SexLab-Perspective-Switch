#pragma once

// Game-independent logic, kept free of CommonLib so tests/core_tests.cpp can run it outside Skyrim.

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <numbers>
#include <numeric>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace slps::core
{
    // ---------------------------------------------------------------------------------------------
    // Settings helpers
    // ---------------------------------------------------------------------------------------------

    // Rounds to the nearest multiple of a_step (if positive), then clamps.
    [[nodiscard]] inline float SnapClamp(float a_value, float a_min, float a_max, float a_step)
    {
        if (a_step > 0.0f) {
            a_value = std::round(a_value / a_step) * a_step;
        }
        return std::clamp(a_value, a_min, a_max);
    }

    [[nodiscard]] inline int SnapClamp(int a_value, int a_min, int a_max, int a_step)
    {
        if (a_step > 1) {
            a_value = static_cast<int>(std::lround(static_cast<double>(a_value) / a_step)) * a_step;
        }
        return std::clamp(a_value, a_min, a_max);
    }

    [[nodiscard]] inline std::string_view Trim(std::string_view a_text)
    {
        constexpr std::string_view whitespace = " \t\r\n";
        const auto first = a_text.find_first_not_of(whitespace);
        if (first == std::string_view::npos) {
            return {};
        }
        return a_text.substr(first, a_text.find_last_not_of(whitespace) - first + 1);
    }

    [[nodiscard]] inline std::int64_t NowMs()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    // ---------------------------------------------------------------------------------------------
    // Look math. Skyrim convention: yaw 0 = +Y, positive = clockwise; positive pitch = looking down.
    // ---------------------------------------------------------------------------------------------

    constexpr float Pi = std::numbers::pi_v<float>;

    // A look range of this many degrees (or more) means no limit.
    constexpr int NoLimitRange = 360;

    struct Vec3
    {
        float x{};
        float y{};
        float z{};

        [[nodiscard]] Vec3 Cross(const Vec3& a_other) const
        {
            return { y * a_other.z - z * a_other.y, z * a_other.x - x * a_other.z, x * a_other.y - y * a_other.x };
        }
    };

    struct Angles
    {
        float yaw{};
        float pitch{};
    };

    // Camera axes without roll. Same column layout as a head bone: right, forward, up.
    struct Basis
    {
        Vec3 right;
        Vec3 forward;
        Vec3 up;
    };

    // Wraps to -pi..pi.
    [[nodiscard]] inline float WrapAngle(float a_angle)
    {
        return std::remainder(a_angle, 2.0f * Pi);
    }

    [[nodiscard]] inline float DegToRad(float a_degrees)
    {
        return a_degrees * Pi / 180.0f;
    }

    [[nodiscard]] inline Angles ToAngles(const Vec3& a_forward)
    {
        return { std::atan2(a_forward.x, a_forward.y), std::asin(std::clamp(-a_forward.z, -1.0f, 1.0f)) };
    }

    // Keeps an angle within a total range in degrees, centred on 0. NoLimitRange just wraps.
    [[nodiscard]] inline float ClampToRange(float a_angle, int a_rangeDegrees)
    {
        const float angle = WrapAngle(a_angle);
        if (a_rangeDegrees >= NoLimitRange) {
            return angle;
        }
        const float half = DegToRad(static_cast<float>(a_rangeDegrees) * 0.5f);
        return std::clamp(angle, -half, half);
    }

    // Heading of a head from its forward and up axes. For a roll-free view forward_h = cos(p) * dir and
    // up_h = sin(p) * dir, so this works even when the head points almost straight up or down (lying poses).
    [[nodiscard]] inline float HeadHeading(const Vec3& a_forward, const Vec3& a_up)
    {
        const float pitch = ToAngles(a_forward).pitch;
        const float cp = std::cos(pitch);
        const float sp = std::sin(pitch);
        return std::atan2(a_forward.x * cp + a_up.x * sp, a_forward.y * cp + a_up.y * sp);
    }

    [[nodiscard]] inline Basis FromYawPitch(float a_yaw, float a_pitch)
    {
        const float sy = std::sin(a_yaw), cy = std::cos(a_yaw);
        const float sp = std::sin(a_pitch), cp = std::cos(a_pitch);
        Basis basis;
        basis.right = { cy, -sy, 0.0f };
        basis.forward = { sy * cp, cy * cp, -sp };
        basis.up = basis.right.Cross(basis.forward);
        return basis;
    }

    // How far to move the camera along the look direction (flattened) for a given pitch: nothing when level
    // or looking up, a_distance when looking straight down.
    [[nodiscard]] inline float LookDownPushDistance(float a_pitch, float a_distance)
    {
        return std::max(0.0f, std::sin(a_pitch)) * a_distance;
    }

    // Near clip distance during a POV: the setting, but never further out than the game's own.
    [[nodiscard]] inline float EffectiveNearClip(float a_setting, float a_gameNear)
    {
        return a_gameNear > 0.0f ? std::min(a_setting, a_gameNear) : a_setting;
    }

    // Next POV in the cycle: default camera -> 0 -> 1 -> ... -> default camera.
    // a_current is the index being viewed (or a_count if it's no longer in the list), nothing for the
    // default camera. Returns nothing when the cycle goes back to the default camera.
    [[nodiscard]] inline std::optional<std::size_t> NextPovIndex(std::optional<std::size_t> a_current, std::size_t a_count)
    {
        const std::size_t next = a_current ? *a_current + 1 : 0;
        if (next >= a_count) {
            return std::nullopt;
        }
        return next;
    }

    // The order to visit scenes in: closest first. Scenes at the same distance keep their order.
    [[nodiscard]] inline std::vector<std::size_t> OrderByDistance(const std::vector<float>& a_distances)
    {
        std::vector<std::size_t> order(a_distances.size());
        std::iota(order.begin(), order.end(), std::size_t{ 0 });
        std::ranges::stable_sort(order, {}, [&](std::size_t a_index) { return a_distances[a_index]; });
        return order;
    }

    // ---------------------------------------------------------------------------------------------
    // SexLab threads
    // ---------------------------------------------------------------------------------------------

    // Thread index from a SexLab event's string argument, if it's a whole number below a_count.
    [[nodiscard]] inline std::optional<int> ParseThreadIndex(std::string_view a_text, int a_count)
    {
        int value = -1;
        const auto end = a_text.data() + a_text.size();
        const auto [last, error] = std::from_chars(a_text.data(), end, value);
        if (a_text.empty() || error != std::errc{} || last != end || value < 0 || value >= a_count) {
            return std::nullopt;
        }
        return value;
    }

    // Which SexLab threads are playing, from their events. Safe from any thread, because
    // events arrive on Papyrus threads and are read on the main thread.
    //
    // Playing runs from a thread's first stage until it starts finishing. Once finishing, stage
    // events are ignored until the thread sets up a new scene, since events can arrive out of order.
    class ThreadStages
    {
    public:
        void OnSetup(int a_thread)  // AnimationStarting
        {
            _finishing.fetch_and(~Bit(a_thread));
            _playing.fetch_and(~Bit(a_thread));
        }

        void OnStage(int a_thread)  // StageStart, AnimationStart
        {
            if ((_finishing.load() & Bit(a_thread)) == 0) {
                _playing.fetch_or(Bit(a_thread));
            }
        }

        void OnFinishing(int a_thread)  // SSL_CLEAR_Thread, or an actor leaving a playing scene
        {
            _finishing.fetch_or(Bit(a_thread));
            _playing.fetch_and(~Bit(a_thread));
        }

        void OnEnded(int a_thread)  // AnimationEnding, AnimationEnd
        {
            _playing.fetch_and(~Bit(a_thread));
        }

        void Reset()
        {
            _playing.store(0);
            _finishing.store(0);
        }

        [[nodiscard]] bool IsPlaying(int a_thread) const { return a_thread >= 0 && (_playing.load() & Bit(a_thread)) != 0; }
        [[nodiscard]] bool IsFinishing(int a_thread) const { return a_thread >= 0 && (_finishing.load() & Bit(a_thread)) != 0; }

    private:
        [[nodiscard]] static constexpr std::uint32_t Bit(int a_thread) { return std::uint32_t{ 1 } << a_thread; }

        std::atomic<std::uint32_t> _playing{ 0 };
        std::atomic<std::uint32_t> _finishing{ 0 };
    };

    // Rank on SexLab's animating faction: 1 or 2 while in a scene, 0 after unlock, -1 once cleared
    // (sslActorAlias.psc in both SexLab 1.66b and P+).
    [[nodiscard]] constexpr bool IsAnimatingRank(int a_rank)
    {
        return a_rank >= 1;
    }

    // ---------------------------------------------------------------------------------------------
    // Keys
    // ---------------------------------------------------------------------------------------------

    constexpr std::uint32_t UnboundKey = 0;
    constexpr std::uint32_t EscapeKey = 1;
    constexpr std::uint32_t MaxKeyboardKey = 255;

    // A DirectInput scan code as a readable label.
    [[nodiscard]] inline std::string KeyName(std::uint32_t a_key)
    {
        struct Entry
        {
            std::uint32_t key;
            std::string_view name;
        };
        static constexpr Entry names[]{
            { 0x01, "Esc" }, { 0x02, "1" }, { 0x03, "2" }, { 0x04, "3" }, { 0x05, "4" }, { 0x06, "5" }, { 0x07, "6" }, { 0x08, "7" },
            { 0x09, "8" }, { 0x0A, "9" }, { 0x0B, "0" }, { 0x0C, "-" }, { 0x0D, "=" }, { 0x0E, "Backspace" }, { 0x0F, "Tab" },
            { 0x10, "Q" }, { 0x11, "W" }, { 0x12, "E" }, { 0x13, "R" }, { 0x14, "T" }, { 0x15, "Y" }, { 0x16, "U" }, { 0x17, "I" },
            { 0x18, "O" }, { 0x19, "P" }, { 0x1A, "[" }, { 0x1B, "]" }, { 0x1C, "Enter" }, { 0x1D, "Left Ctrl" },
            { 0x1E, "A" }, { 0x1F, "S" }, { 0x20, "D" }, { 0x21, "F" }, { 0x22, "G" }, { 0x23, "H" }, { 0x24, "J" }, { 0x25, "K" },
            { 0x26, "L" }, { 0x27, ";" }, { 0x28, "'" }, { 0x29, "`" }, { 0x2A, "Left Shift" }, { 0x2B, "\\" },
            { 0x2C, "Z" }, { 0x2D, "X" }, { 0x2E, "C" }, { 0x2F, "V" }, { 0x30, "B" }, { 0x31, "N" }, { 0x32, "M" }, { 0x33, "," },
            { 0x34, "." }, { 0x35, "/" }, { 0x36, "Right Shift" }, { 0x37, "Num *" }, { 0x38, "Left Alt" }, { 0x39, "Space" },
            { 0x3A, "Caps Lock" }, { 0x3B, "F1" }, { 0x3C, "F2" }, { 0x3D, "F3" }, { 0x3E, "F4" }, { 0x3F, "F5" }, { 0x40, "F6" },
            { 0x41, "F7" }, { 0x42, "F8" }, { 0x43, "F9" }, { 0x44, "F10" }, { 0x45, "Num Lock" }, { 0x46, "Scroll Lock" },
            { 0x47, "Num 7" }, { 0x48, "Num 8" }, { 0x49, "Num 9" }, { 0x4A, "Num -" }, { 0x4B, "Num 4" }, { 0x4C, "Num 5" },
            { 0x4D, "Num 6" }, { 0x4E, "Num +" }, { 0x4F, "Num 1" }, { 0x50, "Num 2" }, { 0x51, "Num 3" }, { 0x52, "Num 0" },
            { 0x53, "Num ." }, { 0x56, "<>" }, { 0x57, "F11" }, { 0x58, "F12" }, { 0x9C, "Num Enter" }, { 0x9D, "Right Ctrl" },
            { 0xB5, "Num /" }, { 0xB7, "Print Screen" }, { 0xB8, "Right Alt" }, { 0xC5, "Pause" }, { 0xC7, "Home" }, { 0xC8, "Up" },
            { 0xC9, "Page Up" }, { 0xCB, "Left" }, { 0xCD, "Right" }, { 0xCF, "End" }, { 0xD0, "Down" }, { 0xD1, "Page Down" },
            { 0xD2, "Insert" }, { 0xD3, "Delete" },
        };
        if (a_key == UnboundKey) {
            return "None";
        }
        const auto it = std::ranges::find(names, a_key, &Entry::key);
        return it != std::ranges::end(names) ? std::string(it->name) : std::format("Key {}", a_key);
    }
}
