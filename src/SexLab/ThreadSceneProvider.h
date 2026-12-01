#pragma once

#include "Core.h"
#include "SexLab/ISceneProvider.h"

namespace slps
{
    // Shared by SexLab 1.66b and SexLab P+, which use the same SexLab.esm forms (checked in both
    // frameworks' sslThreadSlots.psc and sslSystemConfig.psc):
    //  - the player's rank on SexLabAnimatingFaction says whether they're in a scene,
    //  - the 15 thread quests' ActorAlias* aliases say who else is,
    //  - mod events (StageStart, AnimationEnd, ...) say when a thread starts and stops playing.
    // Events can arrive late or out of order, so the cast is always read from the quests.
    class ThreadSceneProvider : public ISceneProvider, public RE::BSTEventSink<SKSE::ModCallbackEvent>
    {
    public:
        // Looks up the forms and registers for mod events. False if SexLab.esm's forms are missing.
        bool Init();

        bool Poll() override;
        void Reset() override;
        [[nodiscard]] bool ConsumeDirty() override { return _dirty.exchange(false); }

        [[nodiscard]] bool InScene() const override { return _threadIndex >= 0; }
        [[nodiscard]] bool IsPlaying() const override { return InScene() && _stages.IsPlaying(_threadIndex); }
        [[nodiscard]] bool IsFinishing() const override { return InScene() && _stages.IsFinishing(_threadIndex); }
        [[nodiscard]] bool IsPaused() const override { return !InScene() && _pausedThread >= 0 && _stages.IsPlaying(_pausedThread); }

        [[nodiscard]] int ThreadIndex() const override { return _threadIndex; }
        [[nodiscard]] const std::vector<Participant>& Participants() const override { return _participants; }

        [[nodiscard]] std::vector<SceneInfo> ReadAllScenes() override;

        RE::BSEventNotifyControl ProcessEvent(const SKSE::ModCallbackEvent* a_event, RE::BSTEventSource<SKSE::ModCallbackEvent>* a_source) override;

    protected:
        // Maps a SexLabGenderFaction rank to a kind, or nothing to use the base sex.
        [[nodiscard]] virtual std::optional<ParticipantKind> KindFromGenderRank(std::int32_t a_rank) const = 0;

    private:
        struct ThreadActors
        {
            std::vector<Participant> participants;  // in slot order
            bool hasChild{ false };
        };

        [[nodiscard]] bool ReadScene(int& a_threadIndex, std::vector<Participant>& a_participants);
        // The actors of one thread that are in its scene (animating rank), in SexLab's slot order.
        [[nodiscard]] ThreadActors ReadThread(std::size_t a_index) const;
        // Logs a child scene once per thread, not on every read.
        void NoteChild(std::size_t a_index, bool a_hasChild);
        [[nodiscard]] ParticipantKind Classify(RE::Actor* a_actor) const;

        std::atomic<bool> _dirty{ true };
        core::ThreadStages _stages;
        RE::TESFaction* _animatingFaction{ nullptr };
        RE::TESFaction* _genderFaction{ nullptr };
        std::vector<RE::TESQuest*> _threads;
        int _threadIndex{ -1 };
        int _pausedThread{ -1 };
        std::vector<Participant> _participants;
        std::int32_t _lastPlayerRank{ -100 };
        std::uint32_t _childWarned{ 0 };  // one bit per thread
    };
}
