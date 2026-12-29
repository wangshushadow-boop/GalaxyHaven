#pragma once

#include "Building/GHBlueprintTypes.h"

class AGHGalaxyGameState;

namespace GH::Building
{
    // 编辑时只调整勾选项和基准。现场版本变化后仍能从冻结的选区另存设计。
    struct FBlueprintSelection
    {
        FBlueprintDesign Source;
        TArray<int32> Ids;
        int32 Base = 0;

        bool FromSite() const { return Revision != INDEX_NONE; }
        bool Matches(const AGHGalaxyGameState& Scene) const;
        void Load(const FBlueprintDesign& Design);
        void SelectBox(TArray<FPiece>&& Parts, const AGHGalaxyGameState& Scene);
        bool TogglePart(const FPiece& Part, const AGHGalaxyGameState& Scene);
        void ToggleMember(int32 Id, bool bMakeBase);
        void KeepSelected();
        EPlacement Read(FBlueprintDesign& Design, const AGHGalaxyGameState* Scene) const;
        static EPlacement Sample(const FPiece& Part, const AGHGalaxyGameState& Scene, FBlueprintDesign& Design);

    private:
        int32 Revision = INDEX_NONE;
        int32 TerrainRevision = INDEX_NONE;
        void RecordSite(const AGHGalaxyGameState& Scene);
        void SelectAll();
        bool Remove(int32 Id);
    };

    enum class EGroupEdit { Group, Ungroup, Move, Remove, Replace, Insert };

    // 草稿只修改设计副本。现场选区始终保留原始编号和版本，留给改造登记复核。
    struct FAssemblyDraft
    {
        FBlueprintDesign Design;
        TArray<int32> Marked;
        int32 Group = 0;

        void TogglePart(int32 Id);
        void PickGroup(int32 Id, bool bAdd);
        bool PickWhole();
        EPlacement Apply(EGroupEdit Edit, FIntVector Delta, int32 TurnsBy, const FBlueprintDesign* Child);
    };
}
