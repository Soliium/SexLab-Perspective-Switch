#pragma once

#include "SexLab/ThreadSceneProvider.h"

namespace slps
{
    // Original SexLab (Ashal, 1.6x). No SSL_CLEAR event and no futa rank.
    class SexLabProvider final : public ThreadSceneProvider
    {
    public:
        [[nodiscard]] std::string_view Name() const override { return "SexLab"sv; }

    protected:
        [[nodiscard]] std::optional<ParticipantKind> KindFromGenderRank(std::int32_t a_rank) const override;
    };
}
