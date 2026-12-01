#include "POV.h"

#include "Config.h"
#include "Hooks.h"
#include "SexLab/ISceneProvider.h"

namespace slps::POV
{
    namespace
    {
        constexpr std::string_view HeadNodeName = "NPC Head [Head]"sv;

        // Eye position relative to the NPC head bone, in head-local units (bind pose: +Y forward, +Z up).
        constexpr float EyeForward = 6.0f;
        constexpr float EyeUp = 4.0f;

        // Creature eyes: the centre of the head's skinned vertices, raised by this share of their radius.
        constexpr float CreatureEyeUp = 0.25f;

        // Local scale of the viewed head while "Close the neck" is on. Neck vertices skinned to the head bone
        // collapse onto its joint, which closes the hole the hidden head leaves. Not 0, to keep the bone's
        // matrices invertible.
        constexpr float ShrunkHeadScale = 0.001f;

        // How often the scene is re-read while a POV is active, besides right after a SexLab event.
        constexpr std::int64_t ScenePollMs = 250;

        // Equipment slots that sit on or around the head (helmets, hoods, wigs, circlets, ears).
        constexpr std::array HeadSlots{
            RE::BIPED_OBJECT::kHead,
            RE::BIPED_OBJECT::kHair,
            RE::BIPED_OBJECT::kLongHair,
            RE::BIPED_OBJECT::kCirclet,
            RE::BIPED_OBJECT::kEars,
        };

        // A head bone and how to look out of it, in its own local space.
        struct HeadFrame
        {
            RE::NiAVObject* node = nullptr;
            RE::NiPoint3 forward{ 0.0f, 1.0f, 0.0f };
            RE::NiPoint3 up{ 0.0f, 0.0f, 1.0f };
            RE::NiPoint3 eye{ 0.0f, EyeForward, EyeUp };
            bool creature = false;  // head is part of the body mesh: always shrunk, never hidden
        };

        struct State
        {
            bool active = false;
            std::uint32_t session = 0;  // bumped on each activation, guards deferred restores
            bool restorePending = false;

            RE::ActorHandle target;
            RE::NiPointer<RE::NiAVObject> targetRoot;  // 3D root the cached head node belongs to
            RE::NiPointer<RE::NiAVObject> headNode;
            HeadFrame head;  // its axes and eye position; head.node isn't owned, headNode is
            std::vector<RE::NiPointer<RE::NiAVObject>> hidden;  // objects this mod culled, shown again on restore
            RE::NiPointer<RE::NiAVObject> shrunkHead;           // head node this mod scaled down
            float savedHeadScale = 1.0f;                        // its own local scale, put back on restore
            RE::TESObjectCELL* cell = nullptr;                  // the player's cell when the POV started

            // Near clip override: the game's values before the POV, and the one this mod wrote.
            bool nearOverridden = false;
            float savedFrustumNear = 0.0f;
            float savedCustomNear = 0.0f;
            bool savedUseCustomNear = false;
            float appliedNear = 0.0f;

            bool weEnabledFreeCamera = false;  // false: it was already on (SexLab's auto TFC)
            RE::NiPoint3 savedTranslation;
            RE::BSTPoint2<float> savedRotation;

            // Free look, like first person: yaw is relative to the target's facing, pitch is absolute.
            // SexLab gives every scene actor the same position and heading (data.angle.z) and lets the
            // animation turn them, so the heading alone doesn't say where an actor faces. The look is
            // centred on the head's facing when the POV starts (referenceYaw), and later turns of the
            // actor itself (heading changes since then) are added on top.
            float referenceYaw = 0.0f;
            float referenceHeading = 0.0f;
            float yawOffset = 0.0f;
            float pitch = 0.0f;
            bool resetLook = false;  // discard look input once after (re)targeting

            bool hasRotation = false;
            RE::NiQuaternion rotation;

            std::int64_t lastPollMs = 0;
        };
        State g_state;

        core::Vec3 ToVec(const RE::NiPoint3& a_point)
        {
            return { a_point.x, a_point.y, a_point.z };
        }

        RE::NiPoint3 Forward(const RE::NiMatrix3& a_rotate)
        {
            return a_rotate * RE::NiPoint3{ 0.0f, 1.0f, 0.0f };
        }

        RE::NiQuaternion ToQuaternion(const core::Basis& a_basis)
        {
            RE::NiMatrix3 matrix;
            const core::Vec3* columns[] = { &a_basis.right, &a_basis.forward, &a_basis.up };
            for (int col = 0; col < 3; ++col) {
                matrix.entry[0][col] = columns[col]->x;
                matrix.entry[1][col] = columns[col]->y;
                matrix.entry[2][col] = columns[col]->z;
            }
            return RE::NiQuaternion{ matrix };
        }

        // The free camera turns mouse / right stick input into its own rotation, with the game's sensitivity
        // and invert settings. Measure how far that input turned the view since the last frame (through the
        // free camera's own GetRotation, so no Euler convention is assumed), then re-centre the free camera.
        core::Angles ConsumeLookInput(RE::FreeCameraState* a_freeCamera)
        {
            const auto input = a_freeCamera->rotation;
            RE::NiQuaternion rotation;

            a_freeCamera->rotation.x = 0.0f;
            a_freeCamera->rotation.y = 0.0f;
            Hooks::OriginalGetRotation(a_freeCamera, rotation);
            const auto reference = core::ToAngles(ToVec(Forward(rotation.ToRotation())));

            a_freeCamera->rotation = input;
            Hooks::OriginalGetRotation(a_freeCamera, rotation);
            const auto turned = core::ToAngles(ToVec(Forward(rotation.ToRotation())));

            a_freeCamera->rotation.x = 0.0f;
            a_freeCamera->rotation.y = 0.0f;
            return { core::WrapAngle(turned.yaw - reference.yaw), turned.pitch - reference.pitch };
        }

        // The bind pose of a_node in the mesh skinned to it that covers it most (largest bound): the body,
        // not an attachment. Nothing if no mesh is skinned to it.
        const RE::NiSkinData::BoneData* FindBind(RE::NiAVObject* a_root, RE::NiAVObject* a_node)
        {
            const RE::NiSkinData::BoneData* bind = nullptr;
            RE::BSVisit::TraverseScenegraphGeometries(a_root, [&](RE::BSGeometry* a_geometry) {
                const auto* skin = a_geometry->GetGeometryRuntimeData().skinInstance.get();
                const auto* data = skin ? skin->skinData.get() : nullptr;
                if (data && skin->bones && data->boneData) {
                    for (std::uint32_t i = 0; i < data->bones; ++i) {
                        if (skin->bones[i] == a_node && (!bind || data->boneData[i].bound.radius > bind->bound.radius)) {
                            bind = &data->boneData[i];
                        }
                    }
                }
                return RE::BSVisit::BSVisitControl::kContinue;
            });
            return bind;
        }

        // Debug help for an unsupported creature: every node in its 3D with "head" in its name.
        std::string HeadLikeNodes(RE::NiAVObject* a_root)
        {
            std::string names;
            RE::BSVisit::TraverseScenegraphObjects(a_root, [&](RE::NiAVObject* a_object) {
                std::string name = a_object->name.c_str();
                std::string lower = name;
                std::ranges::transform(lower, lower.begin(), [](unsigned char a_char) { return static_cast<char>(std::tolower(a_char)); });
                if (lower.find("head") != std::string::npos) {
                    names += names.empty() ? name : ", " + name;
                }
                return RE::BSVisit::BSVisitControl::kContinue;
            });
            return names.empty() ? "none" : names;
        }

        const char* PartNode(const RE::BGSBodyPartData* a_parts, RE::BGSBodyPartDefs::LIMB_ENUM a_limb)
        {
            const auto* part = a_parts ? a_parts->parts[a_limb] : nullptr;
            return part && !part->nodeName.empty() ? part->nodeName.c_str() : "";
        }

        // Finds the head bone of an actor's 3D: the NPC head, else the head node of its race's body part
        // data, else its look-at node.
        // An actor with a separate face mesh (the playable races) is an NPC: fixed eyes, face and head
        // items hidden. Anything else is a creature, whose head is part of the body mesh, even on an NPC
        // skeleton (trolls, giants, werewolves). Its axes and eyes come from the bind pose of the body
        // mesh: mesh space is +Y forward, +Z up for every actor, whichever way its head bone points.
        std::optional<HeadFrame> FindHead(RE::Actor* a_actor, RE::NiAVObject* a_root)
        {
            if (!a_root) {
                return std::nullopt;
            }
            const auto* race = a_actor->GetRace();
            const auto* parts = race ? race->bodyPartData : nullptr;
            const char* const candidates[]{ HeadNodeName.data(), PartNode(parts, RE::BGSBodyPartDefs::LIMB_ENUM::kHead),
                PartNode(parts, RE::BGSBodyPartDefs::LIMB_ENUM::kLookAt) };

            HeadFrame frame;
            const char* nodeName = "";
            for (const auto* candidate : candidates) {
                frame.node = *candidate ? a_root->GetObjectByName(RE::BSFixedString{ candidate }) : nullptr;
                if (frame.node) {
                    nodeName = candidate;
                    break;
                }
            }
            const char* raceName = race ? race->GetFormEditorID() : "no race";
            if (!frame.node) {
                logger::debug("POV: {} ({}) has no head node. Head part: '{}', look-at part: '{}', nodes named like a head: {}",
                    a_actor->GetDisplayFullName(), raceName, candidates[1], candidates[2], HeadLikeNodes(a_root));
                return std::nullopt;
            }
            if (a_actor->GetFaceNodeSkinned() || a_actor->GetFaceNode()) {
                return frame;
            }

            const auto* bind = FindBind(a_root, frame.node);
            if (!bind) {
                logger::debug("POV: {} ({}) has no mesh skinned to {}", a_actor->GetDisplayFullName(), raceName, nodeName);
                return std::nullopt;
            }
            // skinToBone turns mesh-space directions into head-local ones.
            frame.forward = bind->skinToBone.rotate * RE::NiPoint3{ 0.0f, 1.0f, 0.0f };
            frame.up = bind->skinToBone.rotate * RE::NiPoint3{ 0.0f, 0.0f, 1.0f };
            frame.forward.Unitize();
            frame.up.Unitize();
            frame.eye = bind->bound.center + frame.up * (bind->bound.radius * CreatureEyeUp);
            frame.creature = true;
            logger::debug("POV: {} ({}) head {} forward ({:.2f}, {:.2f}, {:.2f}) up ({:.2f}, {:.2f}, {:.2f}) eye ({:.1f}, {:.1f}, {:.1f}) radius {:.1f}",
                a_actor->GetDisplayFullName(), raceName, nodeName, frame.forward.x, frame.forward.y, frame.forward.z, frame.up.x,
                frame.up.y, frame.up.z, frame.eye.x, frame.eye.y, frame.eye.z, bind->bound.radius);
            return frame;
        }

        // Starts the free look facing where the target's head faces, and centres the look range there.
        void ResetLook(RE::Actor* a_actor, const Settings& a_settings)
        {
            const auto& rotate = g_state.headNode->world.rotate;
            const auto forward = ToVec(rotate * g_state.head.forward);
            g_state.referenceYaw = core::HeadHeading(forward, ToVec(rotate * g_state.head.up));
            g_state.referenceHeading = a_actor->data.angle.z;
            g_state.yawOffset = 0.0f;
            g_state.pitch = core::ClampToRange(core::ToAngles(forward).pitch, a_settings.verticalRange);
            g_state.resetLook = true;
        }

        // Where the look range is centred: the head's facing at POV start, turned with the actor since.
        float CentreYaw(RE::Actor* a_actor)
        {
            return g_state.referenceYaw + core::WrapAngle(a_actor->data.angle.z - g_state.referenceHeading);
        }

        // The player is in a scene, or Move Scene has unlocked them from one that's still playing.
        bool PlayerInScene(const ISceneProvider& a_scene)
        {
            return a_scene.InScene() || a_scene.IsPaused();
        }

        bool Contains(const std::vector<Participant>& a_participants, RE::ActorHandle a_handle)
        {
            return std::ranges::any_of(a_participants, [&](const Participant& a_participant) { return a_participant.handle == a_handle; });
        }

        // Who the cycle key goes through, in order. Within a scene the player comes first, then the others
        // in SexLab's slot order. Actors without 3D or without a findable head are skipped.
        // Player only: just the player's scene. Otherwise: every scene, closest to the player first, so the
        // player's own scene (distance 0) leads.
        std::vector<RE::ActorHandle> BuildCycle(ISceneProvider& a_scene, const Settings& a_settings)
        {
            auto* player = RE::PlayerCharacter::GetSingleton();
            const auto playerHandle = player->GetHandle();
            std::vector<RE::ActorHandle> result;
            const auto viewable = [](RE::Actor* a_actor) {
                if (FindHead(a_actor, a_actor->Get3D(false))) {
                    return true;
                }
                logger::debug("POV: skipping {}, no head found", a_actor->GetDisplayFullName());
                return false;
            };
            const auto add = [&](const std::vector<Participant>& a_participants) {
                if (Contains(a_participants, playerHandle) && viewable(player)) {
                    result.push_back(playerHandle);
                }
                for (const auto& participant : a_participants) {
                    const auto actor = participant.handle.get();
                    if (participant.handle != playerHandle && actor && actor->Is3DLoaded() && viewable(actor.get())) {
                        result.push_back(participant.handle);
                    }
                }
            };

            if (a_settings.playerOnly) {
                if (a_scene.InScene()) {
                    add(a_scene.Participants());
                }
                return result;
            }

            const auto scenes = a_scene.ReadAllScenes();
            const auto playerPosition = player->GetPosition();
            std::vector<float> distances;
            distances.reserve(scenes.size());
            for (const auto& info : scenes) {
                float closest = std::numeric_limits<float>::max();
                for (const auto& participant : info.participants) {
                    if (const auto actor = participant.handle.get()) {
                        closest = std::min(closest, actor->GetPosition().GetSquaredDistance(playerPosition));
                    }
                }
                distances.push_back(closest);
            }
            for (const auto index : core::OrderByDistance(distances)) {
                add(scenes[index].participants);
            }
            return result;
        }

        // Why the current target can't be viewed any more, or nothing if it still can.
        std::optional<std::string_view> CheckTarget(ISceneProvider& a_scene, const Settings& a_settings)
        {
            const bool targetIsPlayer = g_state.target == RE::PlayerCharacter::GetSingleton()->GetHandle();
            if (a_settings.playerOnly) {
                if (!PlayerInScene(a_scene)) {
                    return "player left the scene"sv;
                }
                if (a_scene.InScene() && !targetIsPlayer && !Contains(a_scene.Participants(), g_state.target)) {
                    return "POV target isn't in your scene"sv;
                }
                return std::nullopt;
            }
            // Any scene will do. The player also stays viewable while Move Scene has them unlocked.
            if (targetIsPlayer && PlayerInScene(a_scene)) {
                return std::nullopt;
            }
            const auto scenes = a_scene.ReadAllScenes();
            if (std::ranges::any_of(scenes, [](const SceneInfo& a_info) { return Contains(a_info.participants, g_state.target); })) {
                return std::nullopt;
            }
            return targetIsPlayer ? "player left the scene"sv : "POV target left its scene"sv;
        }

        void Hide(RE::NiAVObject* a_object)
        {
            if (a_object && !a_object->GetAppCulled()) {
                a_object->SetAppCulled(true);
                g_state.hidden.emplace_back(a_object);
            }
        }

        void HideHead(RE::Actor* a_actor)
        {
            Hide(a_actor->GetFaceNodeSkinned());  // face, hair and other head parts
            Hide(a_actor->GetFaceNode());
            if (const auto& biped = a_actor->GetBiped(false)) {
                for (const auto slot : HeadSlots) {
                    Hide(biped->objects[slot].partClone.get());
                }
            }
        }

        // Scales the head bone down. Re-applied every frame, so a scale another mod writes meanwhile
        // (RaceMenu, NiOverride) becomes the one restored.
        void ShrinkHead(RE::NiAVObject* a_head)
        {
            if (g_state.shrunkHead.get() != a_head) {
                if (g_state.shrunkHead) {
                    g_state.shrunkHead->local.scale = g_state.savedHeadScale;
                }
                g_state.shrunkHead.reset(a_head);
                g_state.savedHeadScale = a_head->local.scale;
            } else if (a_head->local.scale != ShrunkHeadScale) {
                g_state.savedHeadScale = a_head->local.scale;
            }
            a_head->local.scale = ShrunkHeadScale;
        }

        void UnshrinkHead()
        {
            if (g_state.shrunkHead) {
                if (g_state.shrunkHead->local.scale == ShrunkHeadScale) {
                    g_state.shrunkHead->local.scale = g_state.savedHeadScale;
                }
                g_state.shrunkHead.reset();
            }
        }

        // The head's scale without the shrink, for placing the eyes.
        float HeadScale(const RE::NiAVObject* a_head)
        {
            const float parentScale = a_head->parent ? a_head->parent->world.scale : 1.0f;
            const float localScale = g_state.shrunkHead.get() == a_head ? g_state.savedHeadScale : a_head->local.scale;
            return parentScale * localScale;
        }

        void ShowHead()
        {
            for (const auto& object : g_state.hidden) {
                if (object) {
                    object->SetAppCulled(false);
                }
            }
            g_state.hidden.clear();
            UnshrinkHead();
        }

        // Resolves the head node of the current target and (re)hides its head when its 3D changed.
        bool RefreshTarget(RE::Actor* a_actor)
        {
            auto* root = a_actor->Get3D(false);
            if (!root) {
                return false;
            }
            if (root != g_state.targetRoot.get()) {
                ShowHead();
                g_state.targetRoot.reset(root);
                const auto head = FindHead(a_actor, root);
                g_state.head = head.value_or(HeadFrame{});
                g_state.headNode.reset(g_state.head.node);
                // A creature's body is an item that often sits in a head slot, so hiding those slots
                // hides the whole creature. Its head is shrunk instead.
                if (!g_state.head.creature) {
                    HideHead(a_actor);
                }
            }
            return g_state.headNode != nullptr;
        }

        RE::FreeCameraState* GetFreeCameraState()
        {
            auto* camera = RE::PlayerCamera::GetSingleton();
            if (!camera || !camera->IsInFreeCameraMode()) {
                return nullptr;
            }
            return static_cast<RE::FreeCameraState*>(camera->currentState.get());
        }

        bool EnterFreeCamera()
        {
            auto* camera = RE::PlayerCamera::GetSingleton();
            if (!camera) {
                return false;
            }
            if (auto* freeCamera = GetFreeCameraState()) {
                // Free camera already on (SexLab's auto TFC): keep it and restore its position later.
                g_state.weEnabledFreeCamera = false;
                g_state.savedTranslation = freeCamera->translation;
                g_state.savedRotation = freeCamera->rotation;
                return true;
            }
            camera->ToggleFreeCameraMode(false);
            g_state.weEnabledFreeCamera = true;
            return camera->IsInFreeCameraMode();
        }

        // The NiCamera under the player camera's root node.
        RE::NiCamera* GetNiCamera()
        {
            auto* camera = RE::PlayerCamera::GetSingleton();
            auto* root = camera ? camera->cameraRoot.get() : nullptr;
            if (!root) {
                return nullptr;
            }
            for (const auto& child : root->GetChildren()) {
                if (auto* niCamera = child ? netimmerse_cast<RE::NiCamera*>(child.get()) : nullptr) {
                    return niCamera;
                }
            }
            return nullptr;
        }

        // Pulls the near clip plane in, so the target's own chest and shoulders aren't cut open when looking
        // down. Written to the camera's frustum for this frame, and to the world scene graph's near distance
        // override (SceneGraph::GetNearDistance), which the game builds the frustum from.
        void ApplyNearClip(RE::NiCamera* a_niCamera, float a_setting)
        {
            auto& frustum = a_niCamera->GetRuntimeData2().viewFrustum;
            auto* sceneGraph = RE::Main::WorldRootNode();
            if (!g_state.nearOverridden) {
                g_state.nearOverridden = true;
                g_state.savedFrustumNear = frustum.fNear;
                if (sceneGraph) {
                    g_state.savedCustomNear = sceneGraph->GetRuntimeData().customNearDistance;
                    g_state.savedUseCustomNear = sceneGraph->GetRuntimeData().useCustomNear;
                }
                logger::debug("POV: near clip was {:.1f}", g_state.savedFrustumNear);
            }
            g_state.appliedNear = core::EffectiveNearClip(a_setting, g_state.savedFrustumNear);
            frustum.fNear = g_state.appliedNear;
            if (sceneGraph) {
                sceneGraph->GetRuntimeData().customNearDistance = g_state.appliedNear;
                sceneGraph->GetRuntimeData().useCustomNear = true;
            }
        }

        // Puts back the game's near clip, unless something else (the map) changed it since.
        void RestoreNearClip()
        {
            if (!g_state.nearOverridden) {
                return;
            }
            g_state.nearOverridden = false;
            if (auto* sceneGraph = RE::Main::WorldRootNode()) {
                auto& data = sceneGraph->GetRuntimeData();
                if (data.useCustomNear && data.customNearDistance == g_state.appliedNear) {
                    data.customNearDistance = g_state.savedCustomNear;
                    data.useCustomNear = g_state.savedUseCustomNear;
                }
            }
            if (auto* niCamera = GetNiCamera()) {
                auto& frustum = niCamera->GetRuntimeData2().viewFrustum;
                if (frustum.fNear == g_state.appliedNear) {
                    frustum.fNear = g_state.savedFrustumNear;
                }
            }
        }

        // Puts the camera node where the free camera now is, in this frame. Without it the position set
        // after the free camera's update would only show next frame, and another mod moving the free
        // camera inside the same update (SL Immersive Camera's tracking) would nudge the view.
        // Same write as SL Immersive Camera, which takes it from SmoothCam.
        void WriteCameraPosition(const RE::NiPoint3& a_position, float a_nearClip)
        {
            auto* camera = RE::PlayerCamera::GetSingleton();
            auto* root = camera ? camera->cameraRoot.get() : nullptr;
            auto* niCamera = GetNiCamera();
            if (!root || !niCamera) {
                return;
            }
            root->local.translate = a_position;
            root->world.translate = a_position;
            niCamera->world.translate = a_position;
            ApplyNearClip(niCamera, a_nearClip);
            // NiCamera world-to-screen matrix update. SmoothCam's offset_ids.h: ComputeToScreenMatrix,
            // SE 69271 / AE 70641, called as void(RE::NiCamera*). Not in CommonLibSSE-NG.
            using ComputeToScreenMatrix_t = void(RE::NiCamera*);
            static REL::Relocation<ComputeToScreenMatrix_t> computeToScreenMatrix{ RELOCATION_ID(69271, 70641) };
            computeToScreenMatrix(niCamera);
        }

        void ResetState()
        {
            ShowHead();
            RestoreNearClip();
            g_state.active = false;
            g_state.restorePending = false;
            g_state.target = {};
            g_state.targetRoot.reset();
            g_state.headNode.reset();
            g_state.head = {};
            g_state.cell = nullptr;
            g_state.hasRotation = false;
        }

        // Restore from inside a camera update: the camera state can't be switched there, so defer it.
        void RequestRestore(std::string_view a_reason)
        {
            g_state.restorePending = true;
            SKSE::GetTaskInterface()->AddTask([session = g_state.session, reason = std::string(a_reason)] {
                if (g_state.active && g_state.session == session) {
                    Restore(reason);
                }
            });
        }

        // Runs on whichever thread sends the event, so it only queues work for the main thread.
        class DeathSink final : public RE::BSTEventSink<RE::TESDeathEvent>
        {
        public:
            static DeathSink* Get()
            {
                static DeathSink sink;
                return &sink;
            }

            RE::BSEventNotifyControl ProcessEvent(const RE::TESDeathEvent* a_event, RE::BSTEventSource<RE::TESDeathEvent>*) override
            {
                if (a_event && a_event->actorDying && a_event->actorDying->IsPlayerRef()) {
                    SKSE::GetTaskInterface()->AddTask([] { Restore("player died"); });
                }
                return RE::BSEventNotifyControl::kContinue;
            }
        };
    }

    void Register()
    {
        if (auto* events = RE::ScriptEventSourceHolder::GetSingleton()) {
            events->AddEventSink<RE::TESDeathEvent>(DeathSink::Get());
        }
    }

    void Cycle()
    {
        auto& scene = Scene::Get();
        if (scene.Name() == "none"sv) {
            static bool logged = false;
            if (!logged) {
                logged = true;
                logger::info("POV: cycle key ignored, no SexLab provider");
            }
            return;
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || g_state.restorePending) {
            return;
        }
        if (!g_state.active) {
            // Picks up INI edits made while the game is running.
            Config::Load();
            Config::ApplyLogLevel();
        }
        const auto settings = Config::Get();
        if (!settings->enabled) {
            return;
        }
        scene.Poll();
        if (settings->playerOnly && !scene.InScene()) {
            logger::debug("POV: cycle key ignored, the player isn't in a SexLab scene");
            return;
        }

        const auto participants = BuildCycle(scene, *settings);
        if (participants.empty() && !g_state.active) {
            logger::debug("POV: cycle key ignored, no SexLab scene nearby");
            return;
        }
        std::optional<std::size_t> current;
        if (g_state.active) {
            const auto it = std::ranges::find(participants, g_state.target);
            current = static_cast<std::size_t>(std::distance(participants.begin(), it));
        }
        const auto next = core::NextPovIndex(current, participants.size());
        if (!next) {
            Restore("cycled back to the default camera");
            return;
        }
        const auto actor = participants[*next].get();
        if (!actor) {
            Restore("POV target is no longer available");
            return;
        }

        if (!g_state.active) {
            if (!EnterFreeCamera()) {
                logger::warn("POV: could not switch to the free camera, POV not started");
                return;
            }
            g_state.active = true;
            ++g_state.session;
            g_state.cell = player->GetParentCell();
            g_state.lastPollMs = core::NowMs();
        }

        ShowHead();
        g_state.target = participants[*next];
        g_state.targetRoot.reset();
        g_state.headNode.reset();
        g_state.hasRotation = false;
        if (!RefreshTarget(actor.get())) {
            Restore("POV target has no head node");
            return;
        }
        ResetLook(actor.get(), *settings);

        logger::info("POV {}/{}: {}", *next + 1, participants.size(), actor->GetDisplayFullName());
    }

    void Restore(std::string_view a_reason)
    {
        if (!g_state.active) {
            g_state.restorePending = false;
            return;
        }
        const bool weEnabled = g_state.weEnabledFreeCamera;
        ResetState();  // clears active first, so the End hook ignores the camera switch below

        if (auto* freeCamera = GetFreeCameraState()) {
            if (weEnabled) {
                RE::PlayerCamera::GetSingleton()->ToggleFreeCameraMode(false);
            } else {
                freeCamera->translation = g_state.savedTranslation;
                freeCamera->rotation = g_state.savedRotation;
            }
        }
        logger::info("POV: default camera restored ({})", a_reason);
    }

    void SetEnabled(bool a_enabled)
    {
        logger::info("POV switching turned {}", a_enabled ? "on" : "off");
        if (!a_enabled) {
            Restore("mod turned off");
        }
    }

    void OnGameLoad()
    {
        Restore("loading a save");
        ResetState();
    }

    void OnFreeCameraUpdate(RE::FreeCameraState* a_freeCamera)
    {
        if (!g_state.active || g_state.restorePending) {
            return;
        }

        auto& scene = Scene::Get();
        const auto settings = Config::Get();
        const auto now = core::NowMs();
        if (scene.ConsumeDirty() || now - g_state.lastPollMs >= ScenePollMs) {
            g_state.lastPollMs = now;
            scene.Poll();
            if (const auto reason = CheckTarget(scene, *settings)) {
                RequestRestore(*reason);
                return;
            }
        }
        if (RE::PlayerCharacter::GetSingleton()->GetParentCell() != g_state.cell) {
            RequestRestore("player changed cell");
            return;
        }
        const auto actor = g_state.target.get();
        if (!actor || !RefreshTarget(actor.get())) {
            RequestRestore("POV target is no longer available");
            return;
        }

        // Look direction: free look from mouse / right stick.
        const auto look = ConsumeLookInput(a_freeCamera);
        if (g_state.resetLook) {
            g_state.resetLook = false;
        } else {
            g_state.yawOffset = core::ClampToRange(g_state.yawOffset + look.yaw * settings->lookSpeed, settings->horizontalRange);
            g_state.pitch = core::ClampToRange(g_state.pitch + look.pitch * settings->lookSpeed, settings->verticalRange);
        }
        const float yaw = CentreYaw(actor.get()) + g_state.yawOffset;
        g_state.rotation = ToQuaternion(core::FromYawPitch(yaw, g_state.pitch));
        g_state.hasRotation = true;

        auto* headNode = g_state.headNode.get();
        if (settings->closeNeck || g_state.head.creature) {
            ShrinkHead(headNode);
        } else {
            UnshrinkHead();
        }

        // Position: locked to the target's eyes, pushed forward as the view tips down to clear the chest.
        const auto& head = headNode->world;
        const float scale = HeadScale(headNode);
        const float push = core::LookDownPushDistance(g_state.pitch, settings->lookDownPush) * scale;
        const RE::NiPoint3 lookFlat{ std::sin(yaw), std::cos(yaw), 0.0f };
        a_freeCamera->translation = head.translate + head.rotate * (g_state.head.eye * scale) + lookFlat * push;
        WriteCameraPosition(a_freeCamera->translation, settings->nearClip);
    }

    void OnFreeCameraEnded()
    {
        if (g_state.active) {
            ResetState();
            logger::info("POV: free camera was turned off by something else, POV ended");
        }
    }

    bool OverrideRotation(RE::NiQuaternion& a_rotation)
    {
        if (!g_state.active || !g_state.hasRotation || g_state.restorePending) {
            return false;
        }
        a_rotation = g_state.rotation;
        return true;
    }
}
