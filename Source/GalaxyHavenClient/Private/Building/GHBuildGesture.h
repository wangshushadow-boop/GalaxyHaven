#pragma once

#include "Building/GHBuildRequest.h"

namespace GH::Building
{
    // 未提交手势只持有按下时的请求。背包拖出永远是单次取物，世界拖动另由投影步距判定。
    struct FBuildGesture
    {
        static bool Moved(FVector2D A, FVector2D B, double Pixels, double Scale)
        {
            return (B - A).SizeSquared() > FMath::Square(Pixels * Scale);
        }

        static EGHBuildRecipe Drag(EPart Kind)
        {
            using M = EGHBuildRecipe;
            switch (Kind)
            {
            case EPart::Foundation:
            case EPart::Deck:
            case EPart::Module:
            case EPart::Roof: return M::Rectangle;
            case EPart::Wall:
            case EPart::Beam:
            case EPart::Post: return M::Line;
            default: return M::Single;
            }
        }

        static int32 Turns(const FGHBuildRequest& Start)
        {
            const EPart Part = EPart(Start.Kind);
            if (Part == EPart::Wall || Part == EPart::Post || Part == EPart::Beam) return Start.Slot;
            if (Part == EPart::Foundation || Part == EPart::Module) return Start.Turns;
            return Start.Rotation / 6;
        }

        static bool SameOrigin(const FGHBuildRequest& Start, const FGHBuildRequest& End)
        {
            if (Start.Action != EGHBuildAction::Place || End.Action != Start.Action ||
                Start.Kind != End.Kind || Start.Spec != End.Spec || Start.LocalCm != End.LocalCm ||
                Start.Level != End.Level || Start.LiftSteps != End.LiftSteps ||
                Start.Revision != End.Revision || Start.TerrainRevision != End.TerrainRevision ||
                Start.PlacementRevision != End.PlacementRevision || Start.InventoryRevision != End.InventoryRevision ||
                Start.WallCatalogVersion != End.WallCatalogVersion ||
                !Start.ExpectedFloor.Equals(End.ExpectedFloor, .01)) return false;
            if (Start.Recipe == EGHBuildRecipe::Single)
                return End.Recipe == Drag(EPart(Start.Kind)) && End.Turns == Turns(Start);
            return Start.Recipe == End.Recipe && Start.Turns == End.Turns &&
                Start.TargetId == End.TargetId && Start.HostId == End.HostId &&
                Start.PreferredLevel == End.PreferredLevel;
        }
    };
}
