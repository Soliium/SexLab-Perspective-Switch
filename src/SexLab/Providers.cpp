#include "SexLab/SexLabPPlusProvider.h"
#include "SexLab/SexLabProvider.h"

namespace slps::Scene
{
    namespace
    {
        // No SexLab: every scene feature is a no-op.
        class NullProvider final : public ISceneProvider
        {
        public:
            [[nodiscard]] std::string_view Name() const override { return "none"sv; }
            bool Poll() override { return false; }
            void Reset() override {}
            [[nodiscard]] bool ConsumeDirty() override { return false; }
            [[nodiscard]] bool InScene() const override { return false; }
            [[nodiscard]] bool IsPlaying() const override { return false; }
            [[nodiscard]] bool IsFinishing() const override { return false; }
            [[nodiscard]] bool IsPaused() const override { return false; }
            [[nodiscard]] int ThreadIndex() const override { return -1; }
            [[nodiscard]] const std::vector<Participant>& Participants() const override { return _empty; }
            [[nodiscard]] std::vector<SceneInfo> ReadAllScenes() override { return {}; }

        private:
            std::vector<Participant> _empty;
        };

        NullProvider g_none;
        std::unique_ptr<ThreadSceneProvider> g_provider;
        ISceneProvider* g_active{ &g_none };

        // SexLabUtil.dll's SKSE plugin version: P+ reports 2.x, the original SexLab 1.x or less.
        std::optional<REL::Version> SexLabUtilVersion()
        {
            if (const auto* info = SKSE::GetPluginInfo("SexLabUtil"sv)) {
                return REL::Version::unpack(info->version);
            }
            return std::nullopt;
        }
    }

    void Initialize()
    {
        auto* data = RE::TESDataHandler::GetSingleton();
        if (!data || !data->LookupModByName("SexLab.esm"sv)) {
            logger::info("Scene: SexLab provider: none (SexLab.esm isn't loaded), POV switching is off");
            return;
        }

        const auto version = SexLabUtilVersion();
        if (version) {
            logger::info("Scene: SexLabUtil {} found", version->string("."));
        } else {
            logger::warn("Scene: SexLabUtil.dll isn't loaded, assuming original SexLab");
        }

        if (version && (*version)[0] >= 2) {
            g_provider = std::make_unique<SexLabPPlusProvider>();
        } else {
            g_provider = std::make_unique<SexLabProvider>();
        }

        if (!g_provider->Init()) {
            logger::error("Scene: SexLab provider: none ({} failed to initialise), POV switching is off", g_provider->Name());
            g_provider.reset();
            return;
        }
        g_active = g_provider.get();
        logger::info("Scene: SexLab provider: {}", g_active->Name());
    }

    ISceneProvider& Get()
    {
        return *g_active;
    }
}
