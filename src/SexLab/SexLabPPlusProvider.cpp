#include "SexLab/SexLabPPlusProvider.h"

namespace slps
{
    // sslActorLibrary.psc (P+): 0 male, 1 female, 2 futa.
    std::optional<ParticipantKind> SexLabPPlusProvider::KindFromGenderRank(std::int32_t a_rank) const
    {
        switch (a_rank) {
        case 0:
            return ParticipantKind::Male;
        case 1:
            return ParticipantKind::Female;
        case 2:
            return ParticipantKind::Futa;
        default:
            return std::nullopt;
        }
    }
}
