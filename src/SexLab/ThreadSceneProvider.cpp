#include "SexLab/ThreadSceneProvider.h"

namespace slps
{
    namespace
    {
        constexpr auto SexLabPlugin = "SexLab.esm"sv;

        // sslSystemConfig.psc: SexLabAnimatingFaction and SexLabGenderFaction.
        constexpr RE::FormID AnimatingFactionID = 0xE50F;
        constexpr RE::FormID GenderFactionID = 0x43A43;

        // sslThreadSlots.psc InstallSlots(), identical in SexLab 1.66b and P+ 2.19.0.
        constexpr std::array<RE::FormID, 15> ThreadQuestIDs{
            0x61EEF, 0x62452, 0x6C62C, 0x6C62D, 0x6C62E, 0x6C62F, 0x6C630, 0x6C631,
            0x6C632, 0x6C633, 0x6C634, 0x6C635, 0x6C636, 0x6C637, 0x6C638
        };

        // The thread quests name their actor slots ActorAlias000 and up. They also hold CenterAlias,
        // which can be an actor who isn't taking part.
        constexpr auto ActorAliasPrefix = "ActorAlias"sv;

        // P+ only: sent as a thread enters its Ending state, before any actor unlocks.
        constexpr auto ClearEventPrefix = "SSL_CLEAR_Thread"sv;

        // Sent by sslThreadModel through SendModEvent(name, thread_id) in both frameworks.
        constexpr std::array ThreadEvents{
            "AnimationStarting"sv, "AnimationStart"sv, "StageStart"sv, "AnimationChange"sv, "PositionChange"sv,
            "ActorsRelocated"sv, "ActorChangeStart"sv, "ActorChangeEnd"sv, "AnimationEnding"sv, "AnimationEnd"sv
        };

        std::string_view KindName(ParticipantKind a_kind)
        {
            switch (a_kind) {
            case ParticipantKind::Male:
                return "M"sv;
            case ParticipantKind::Female:
                return "F"sv;
            case ParticipantKind::Futa:
                return "Futa"sv;
            default:
                return "Creature"sv;
            }
        }

        std::string Describe(const std::vector<Participant>& a_participants)
        {
            std::string text;
            for (const auto& participant : a_participants) {
                const auto actor = participant.handle.get();
                if (!text.empty()) {
                    text += ", ";
                }
                text += std::format("{}({})", actor ? actor->GetDisplayFullName() : "<unloaded>", KindName(participant.kind));
            }
            return text;
        }
    }

    bool ThreadSceneProvider::Init()
    {
        auto* data = RE::TESDataHandler::GetSingleton();
        if (!data) {
            return false;
        }

        _animatingFaction = data->LookupForm<RE::TESFaction>(AnimatingFactionID, SexLabPlugin);
        _genderFaction = data->LookupForm<RE::TESFaction>(GenderFactionID, SexLabPlugin);
        _threads.clear();
        for (const auto id : ThreadQuestIDs) {
            if (auto* quest = data->LookupForm<RE::TESQuest>(id, SexLabPlugin)) {
                _threads.push_back(quest);
            }
        }
        if (!_animatingFaction || _threads.size() != ThreadQuestIDs.size()) {
            logger::error("Scene: SexLab.esm forms not found (animating faction={}, threads={}/{})", _animatingFaction != nullptr,
                _threads.size(), ThreadQuestIDs.size());
            _threads.clear();
            return false;
        }
        if (!_genderFaction) {
            logger::warn("Scene: SexLabGenderFaction not found, sex comes from the actor base only");
        }

        if (auto* source = SKSE::GetModCallbackEventSource()) {
            source->AddEventSink(this);
        } else {
            logger::warn("Scene: no mod callback source, relying on polling alone");
        }
        logger::info("Scene: watching {} SexLab threads", _threads.size());
        return true;
    }

    RE::BSEventNotifyControl ThreadSceneProvider::ProcessEvent(const SKSE::ModCallbackEvent* a_event, RE::BSTEventSource<SKSE::ModCallbackEvent>*)
    {
        // Runs on a Papyrus thread, so this only sets flags and logs.
        if (!a_event || !a_event->sender || !a_event->sender->Is(RE::FormType::Quest)) {
            return RE::BSEventNotifyControl::kContinue;
        }
        const std::string_view name(a_event->eventName.c_str());
        constexpr auto threadCount = static_cast<int>(ThreadQuestIDs.size());

        // The thread number is in this event's name, not its argument.
        if (name.starts_with(ClearEventPrefix)) {
            if (const auto thread = core::ParseThreadIndex(name.substr(ClearEventPrefix.size()), threadCount)) {
                logger::debug("Scene: event {}", name);
                _stages.OnFinishing(*thread);
                _dirty.store(true);
            }
            return RE::BSEventNotifyControl::kContinue;
        }

        if (std::ranges::find(ThreadEvents, name) != ThreadEvents.end()) {
            logger::debug("Scene: event {} thread={}", name, a_event->strArg.c_str());
            if (const auto thread = core::ParseThreadIndex(a_event->strArg.c_str(), threadCount)) {
                if (name == "AnimationStarting"sv) {
                    _stages.OnSetup(*thread);
                } else if (name == "StageStart"sv || name == "AnimationStart"sv) {
                    _stages.OnStage(*thread);
                } else if (name == "AnimationEnding"sv || name == "AnimationEnd"sv) {
                    _stages.OnEnded(*thread);
                }
            }
            _dirty.store(true);
        }
        return RE::BSEventNotifyControl::kContinue;
    }

    ParticipantKind ThreadSceneProvider::Classify(RE::Actor* a_actor) const
    {
        if (!a_actor->HasKeywordString("ActorTypeNPC"sv)) {
            return ParticipantKind::Creature;
        }
        // sslActorLibrary.psc: the gender faction overrides the base sex when present.
        if (_genderFaction) {
            if (const auto kind = KindFromGenderRank(a_actor->GetFactionRank(_genderFaction, a_actor->IsPlayerRef()))) {
                return *kind;
            }
        }
        const auto* base = a_actor->GetActorBase();
        return base && base->GetSex() == RE::SEX::kFemale ? ParticipantKind::Female : ParticipantKind::Male;
    }

    bool ThreadSceneProvider::ReadScene(int& a_threadIndex, std::vector<Participant>& a_participants)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !_animatingFaction) {
            return false;
        }
        const auto playerRank = player->GetFactionRank(_animatingFaction, true);
        if (playerRank != _lastPlayerRank) {
            _lastPlayerRank = playerRank;
            logger::debug("Scene: player animating rank is now {}", playerRank);
        }
        if (!core::IsAnimatingRank(playerRank)) {
            return false;
        }

        const auto playerHandle = player->GetHandle();
        for (std::size_t i = 0; i < _threads.size(); ++i) {
            auto thread = ReadThread(i);
            if (std::ranges::none_of(thread.participants, [&](const Participant& a_p) { return a_p.handle == playerHandle; })) {
                continue;
            }
            NoteChild(i, thread.hasChild);
            if (thread.hasChild) {
                return false;
            }
            a_participants = std::move(thread.participants);
            a_threadIndex = static_cast<int>(i);
            return true;
        }
        logger::debug("Scene: player has animating rank {} but is in no thread's actor aliases", playerRank);
        return false;
    }

    ThreadSceneProvider::ThreadActors ThreadSceneProvider::ReadThread(std::size_t a_index) const
    {
        ThreadActors result;
        if (!_animatingFaction || a_index >= _threads.size()) {
            return result;
        }
        auto* quest = _threads[a_index];
        std::vector<std::pair<std::uint32_t, RE::ActorHandle>> slots;
        for (const auto* alias : quest->aliases) {
            if (!alias || !std::string_view(alias->aliasName.c_str()).starts_with(ActorAliasPrefix)) {
                continue;
            }
            const auto ref = quest->GetAliasedRef(alias->aliasID).get();
            auto* actor = ref ? ref->As<RE::Actor>() : nullptr;
            if (!actor || !core::IsAnimatingRank(actor->GetFactionRank(_animatingFaction, actor->IsPlayerRef()))) {
                continue;
            }
            slots.emplace_back(alias->aliasID, actor->GetHandle());
        }

        // Alias IDs give a stable order: the order SexLab filled its slots.
        std::ranges::sort(slots, {}, &decltype(slots)::value_type::first);
        for (const auto& [id, handle] : slots) {
            const auto actor = handle.get();
            if (!actor) {
                continue;
            }
            result.hasChild = result.hasChild || actor->IsChild();
            result.participants.push_back({ handle, Classify(actor.get()) });
        }
        return result;
    }

    void ThreadSceneProvider::NoteChild(std::size_t a_index, bool a_hasChild)
    {
        const auto bit = std::uint32_t{ 1 } << a_index;
        if (!a_hasChild) {
            _childWarned &= ~bit;
        } else if ((_childWarned & bit) == 0) {
            _childWarned |= bit;
            logger::warn("Scene: thread {} includes a child actor, ignoring this scene", a_index);
        }
    }

    std::vector<SceneInfo> ThreadSceneProvider::ReadAllScenes()
    {
        std::vector<SceneInfo> scenes;
        for (std::size_t i = 0; i < _threads.size(); ++i) {
            auto thread = ReadThread(i);
            if (thread.participants.empty()) {
                continue;
            }
            NoteChild(i, thread.hasChild);
            if (!thread.hasChild) {
                scenes.push_back({ static_cast<int>(i), std::move(thread.participants) });
            }
        }
        return scenes;
    }

    bool ThreadSceneProvider::Poll()
    {
        int threadIndex = -1;
        std::vector<Participant> participants;
        if (!ReadScene(threadIndex, participants)) {
            threadIndex = -1;
            participants.clear();
        }

        // Backup for the clear event, which SexLab 1.66b doesn't send. Only the end of a scene takes an
        // NPC's rank away: Move Scene unlocks just the player, and changing actors sets up afresh.
        if (threadIndex >= 0 && threadIndex == _threadIndex && _stages.IsPlaying(threadIndex)) {
            const bool actorLeft = std::ranges::any_of(_participants, [&](const Participant& a_old) {
                return std::ranges::none_of(participants, [&](const Participant& a_new) { return a_new.handle == a_old.handle; });
            });
            if (actorLeft) {
                logger::debug("Scene: an actor left thread={}, treating it as finishing", threadIndex);
                _stages.OnFinishing(threadIndex);
            }
        }

        if (threadIndex == _threadIndex && participants == _participants) {
            return false;
        }

        if (threadIndex < 0) {
            // A real ending is announced before the unlocks, so a thread still playing is only paused.
            const bool paused = _stages.IsPlaying(_threadIndex);
            _pausedThread = paused ? _threadIndex : -1;
            if (paused) {
                logger::info("Scene paused: thread={}, the player is unlocked", _threadIndex);
            } else {
                logger::info("Scene ended: thread={}", _threadIndex);
            }
        } else if (_threadIndex >= 0) {
            logger::info("Scene changed: thread={} actors=[{}]", threadIndex, Describe(participants));
        } else if (threadIndex == _pausedThread && _stages.IsPlaying(threadIndex)) {
            logger::info("Scene resumed: thread={} actors=[{}]", threadIndex, Describe(participants));
        } else {
            logger::info("Scene started: thread={} actors=[{}]", threadIndex, Describe(participants));
        }
        _threadIndex = threadIndex;
        _participants = std::move(participants);
        return true;
    }

    void ThreadSceneProvider::Reset()
    {
        _threadIndex = -1;
        _pausedThread = -1;
        _participants.clear();
        _stages.Reset();
        _childWarned = 0;
        _dirty.store(true);
    }
}
