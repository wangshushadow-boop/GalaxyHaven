#include "Building/GHConstructionInternal.h"
#include "Building/GHBuildingLoad.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHBuildGeometry.h"

namespace GH::Building::Construction
{
    EPlacement ConvertDeck(const TArray<FPiece>& Parts, const FPiece& Deck, int32 Turns,
        int32& LastId, FConstructionPlan& Out)
    {
        // 旧板的切削体、断边不能套到新的梯口形状。先验证，绝不以换板修复战损。
        if (Deck.Drill.Edited() || !Deck.BrokenSupports.IsEmpty())
        {
            Out.Problem = Deck.Id;
            return EPlacement::Conflict;
        }
        Out.ReplacedDeck = Deck.Id;
        auto& Remap = Out.Remounted;
        // 复制层保证宿主先于依附件。重挂时一起更换身份，旧射线和回执不再指向新件。
        for (int32 Index = 0; Index < Parts.Num(); ++Index)
        {
            const auto& P = Parts[Index];
            if (!P.Fixed() || P.FloorId != Deck.FloorId) continue;
            if (P.Id != Deck.Id && !Remap.Contains(P.HostId)) continue;
            if (Out.Added.Num() >= MaxPieces - 1) return EPlacement::Limit;
            if ((P.WallId && P.WallId != P.Id) || P.Kind == EPart::Block ||
                (P.Kind == EPart::Decor && P.HostId == Deck.Id &&
                !Geometry::FitsDecor(P.Offset, P.Rotation, EPart::StairDeck, Turns * 6)))
            {
                Out.Problem = P.Id;
                return EPlacement::Conflict;
            }
            auto& Next = Out.Added.Add_GetRef(P);
            Next.Body.Reset();
            Next.Id = ++LastId;
            Remap.Add(P.Id, Next.Id);
            if (Next.WallId) Next.WallId = Next.Id;
            if (P.Id == Deck.Id)
            {
                Next.Kind = EPart::StairDeck;
                Next.Rotation = Turns * 6;
            }
            else Next.HostId = Remap.FindChecked(P.HostId);
            Out.Retired.Add(Index);
        }
        for (auto& P : Out.Added)
            for (auto& Support : P.BrokenSupports)
                if (const auto* Id = Remap.Find(Support)) Support = *Id;
        Remap.Remove(Deck.Id);
        return Out.Added.IsEmpty() ? EPlacement::Stale : EPlacement::Ready;
    }

    EPlacement CheckStructure(const TArray<FPiece>& Parts, FConstructionPlan& Out,
        const FGHBuildTuning& Settings, FLoadRules Rules)
    {
        TSet<int32> Roots;
        for (const auto& P : Out.Added) Roots.Add(P.FloorId);
        Load::ExpandFloors(Roots, Parts, Out.Added);
        TArray<FPiece> Existing;
        for (int32 Index = 0; Index < Parts.Num(); ++Index)
        {
            const auto& P = Parts[Index];
            if (P.Fixed() && Roots.Contains(P.FloorId) && !Out.Retired.Contains(Index))
                Existing.Add(P);
        }
        // 蓝图、单格改造和拖建使用同一套接头、碰撞和最终静载规则。
        return Validation::CheckBatch(Existing, Out.Added, Settings, Rules, Out.Problem);
    }
}
