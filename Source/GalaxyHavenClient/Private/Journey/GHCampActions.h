#pragma once

#include "Journey/GHJourney.h"

class AGHGalaxyGameState;

namespace GH::Camp
{
    // 仅由当前营地面板持有。每帧复核工位，背包、工单或报价变化时才重新试算。
    struct FWorkPreview
    {
        const FGHWorkplace& Place(const FGHJournal& Journal) const;
        void Cycle(const FGHJournal& Journal);
        EGHResult Check(const UGHJourney& Journal, EGHAction Command, int32 RecipeId = 0);

    private:
        uint64 Frame = MAX_uint64;
        int32 AccessRevision = 0;
        int32 Selected = INDEX_NONE;
        Interaction::FOption Access{Interaction::EVerb::StartWork};
        struct FInputs
        {
            int32 Journal, Inventory, Layout, PlaceId, Catalog;
            int64 Quote;
            bool operator==(const FInputs&) const = default;
        } Inputs{};
        TMap<int32, EGHResult> Results;
    };

    bool CanCommand(TWeakObjectPtr<UGHJourney> Journal, EGHAction Command,
        FWorkPreview* Preview = nullptr, int32 RecipeId = 0);
    int32 CatalogVersion(EGHAction Command, const AGHGalaxyGameState* Game);

    // 只保留展示时的编号和版本。目录刷新后，旧按钮不能用新报价成交。
    struct FEntryAction
    {
        TWeakObjectPtr<UGHJourney> Journal;
        EGHAction Command;
        int32 Id;
        int32 Version;
        int64 Quote = 0;

        EGHResult CheckAcceptance() const;
        bool Enabled(FWorkPreview* Preview = nullptr) const;
        void Submit(FWorkPreview* Preview = nullptr) const;
    };
}
