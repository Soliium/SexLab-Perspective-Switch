#include "SexLab/SexLabProvider.h"

namespace slps
{
    // sslActorLibrary.psc (1.66b): SetFactionRank(GenderFaction, AsFemale as int).
    std::optional<ParticipantKind> SexLabProvider::KindFromGenderRank(std::int32_t a_rank) const
    {
        switch (a_rank) {
        case 0:
            return ParticipantKind::Male;
        case 1:
            return ParticipantKind::Female;
        default:
            return std::nullopt;
        }
    }
}
