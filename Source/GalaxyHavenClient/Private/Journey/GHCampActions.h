#pragma once

#include "Journey/GHJourney.h"

class AGHGalaxyGameState;

namespace GH::Camp
{
    bool CanCommand(TWeakObjectPtr<UGHJourney> Journal, EGHAction Command);
    int32 CatalogVersion(EGHAction Command, const AGHGalaxyGameState* Game);

    // 只保留展示时的编号和版本。目录刷新后，旧按钮不能用新报价成交。
    struct FEntryAction
    {
        TWeakObjectPtr<UGHJourney> Journal;
        EGHAction Command;
        int32 Id;
        int32 Version;
        int64 Quote = 0;
        int32 FacilityId = 0;

        bool Enabled() const;
        void Submit() const;
    };
}
