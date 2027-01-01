#pragma once

#include "Action/GHActorIntent.h"
#include "Journey/GHJourney.h"

class AGHGalaxyGameState;

namespace GH::Camp
{
    struct FVisit;

    // 仅由当前营地面板持有。每帧复核工位，背包、工单或报价变化时才重新试算。
    struct FWorkPreview
    {
        const FGHWorkplace* Place(const AGHPlanetCharacter& Actor, const FGHJournal& Journal);
        bool CanCycle(const FGHJournal& Journal) const;
        int32 Confirm(const FVisit& Visit);
        void Cycle(const FGHJournal& Journal);
        EGHResult Check(const FVisit& Visit, EGHAction Command, int32 RecipeId = 0);

    private:
        uint64 Frame = MAX_uint64;
        int32 AccessRevision = 0;
        int32 Selected = INDEX_NONE;
        int32 Displayed = INDEX_NONE;
        Interaction::FOption Access{Interaction::EVerb::StartWork};
        struct FInputs
        {
            int32 Journal, Inventory, Layout, PlaceId, Catalog;
            int64 Quote;
            bool operator==(const FInputs&) const = default;
        } Inputs{};
        TMap<int32, EGHResult> Results;
    };

    // 打开时绑定，翻页、换工位和目录刷新都沿用原角色。点击时仍需复核。
    struct FVisit
    {
        TWeakObjectPtr<UGHJourney> Journal;
        FGHActorIntent Actor;

        AGHPlanetCharacter* Resolve() const;
        bool CanCommand(EGHAction Command, FWorkPreview* Preview = nullptr, int32 Id = 0) const;
    };

    int32 CatalogVersion(EGHAction Command, const AGHGalaxyGameState* Game);

    // 提交时复核展示时的角色和报价。
    struct FEntryAction
    {
        FVisit Visit;
        EGHAction Command;
        int32 Id;
        int32 Version;
        int64 Quote = 0;

        EGHResult CheckAcceptance() const;
        bool Enabled(FWorkPreview* Preview = nullptr) const;
        void Submit(FWorkPreview* Preview = nullptr) const;
    };
}
