#pragma once

#include "SexLab/ThreadSceneProvider.h"

namespace slps
{
    // SexLab P+ (2.x). Adds the SSL_CLEAR_Thread<N> event (handled by the base) and a futa rank.
    // P+'s SexLabUtil.dll exports no native API (only the SKSE entry points), so this reads the same forms.
    class SexLabPPlusProvider final : public ThreadSceneProvider
    {
    public:
        [[nodiscard]] std::string_view Name() const override { return "SexLab P+"sv; }

    protected:
        [[nodiscard]] std::optional<ParticipantKind> KindFromGenderRank(std::int32_t a_rank) const override;
    };
}
