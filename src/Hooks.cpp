#include "Hooks.h"

#include "POV.h"

namespace slps::Hooks
{
    namespace
    {
        // TESCameraState virtuals on SE and AE (TESCameraState.h, FreeCameraState.h).
        constexpr std::size_t EndSlot = 2;
        constexpr std::size_t UpdateSlot = 3;
        constexpr std::size_t GetRotationSlot = 4;

        // All three run on the main thread, inside the player camera's update. They return at once unless
        // a POV is active.
        struct FreeCameraHooks
        {
            static void End(RE::FreeCameraState* a_this)
            {
                _End(a_this);
                POV::OnFreeCameraEnded();
            }

            static void Update(RE::FreeCameraState* a_this, RE::BSTSmartPointer<RE::TESCameraState>& a_nextState)
            {
                _Update(a_this, a_nextState);
                POV::OnFreeCameraUpdate(a_this);
            }

            static void GetRotation(RE::FreeCameraState* a_this, RE::NiQuaternion& a_rotation)
            {
                if (!POV::OverrideRotation(a_rotation)) {
                    _GetRotation(a_this, a_rotation);
                }
            }

            static void Install()
            {
                REL::Relocation<std::uintptr_t> vtable{ RE::FreeCameraState::VTABLE[0] };
                _End = vtable.write_vfunc(EndSlot, End);
                _Update = vtable.write_vfunc(UpdateSlot, Update);
                _GetRotation = vtable.write_vfunc(GetRotationSlot, GetRotation);
            }

            static inline REL::Relocation<decltype(End)> _End;
            static inline REL::Relocation<decltype(Update)> _Update;
            static inline REL::Relocation<decltype(GetRotation)> _GetRotation;
        };

        bool g_installed = false;
    }

    void Install()
    {
        if (g_installed) {
            return;
        }
        g_installed = true;
        FreeCameraHooks::Install();
        logger::info("Hooks: installed on FreeCameraState End, Update and GetRotation");
    }

    void OriginalGetRotation(RE::FreeCameraState* a_state, RE::NiQuaternion& a_rotation)
    {
        FreeCameraHooks::_GetRotation(a_state, a_rotation);
    }
}
