#include "Building/GHWinch.h"
#include "Algo/BinarySearch.h"
#include "Building/GHConstruction.h"
#include "Building/GHPartShape.h"
#include <gametools/math/spring.hpp>

namespace
{
    FVector StockOffset(const FGHPartSpec& Spec)
    {
        using namespace GH::Building::Module;
        return FVector(0.,0.,(Spec.StartCm + EndCm(Spec) - StockCm(Spec.Shape)) * .5);
    }
}

FVector FGHWinchPoint::LocalPoint(const FGHPartSpec& Spec) const
{
    return Local - StockOffset(Spec);
}

namespace GH::Building
{
    static bool CanAnchor(const FPiece& Part)
    {
        return Part.Id > 0 && Part.GroupId >= 0 && Part.GroupId <= Part.Id &&
            !Part.bRemoved && (Part.Fixed() || Part.GroupId > 0) && Part.Kind == EPart::Module &&
            Part.Rotation < Construction::TurnCount && Module::ValidSpec(Part.Spec);
    }

    double WinchTension(double Stretch, double Rate, double InvMass, double MaxForce)
    {
        if (InvMass < 0 || !FMath::IsFinite(InvMass) || !FMath::IsFinite(MaxForce)) return 0.;
        // 固定端按卷筒等效质量加载，轻小残片限制相对加速度。力的单位为千克·厘米/秒²。
        const double Mass = InvMass > 0 ? 1. / InvMass : 260.;
        const double Limit = InvMass > 0 ? FMath::Min(MaxForce, Mass * 2800.) : MaxForce;
        return gametools::math::critical_tension(Stretch, Rate, Mass, 7., Limit);
    }

    bool HasWinchMaterial(const FPiece& Part, const FGHWinchPoint& Point)
    {
        return Part.Id == Point.Id && Part.GroupId == Point.GroupId && CanAnchor(Part) &&
            !Point.Local.ContainsNaN() && Part.ContainsLocal(Point.LocalPoint(Part.Spec));
    }

    bool MakeWinchPoint(const FPiece& Part, FVector Local, FVector LocalNormal, FGHWinchPoint& Out)
    {
        if (!CanAnchor(Part) || Local.ContainsNaN() || LocalNormal.ContainsNaN() ||
            !FMath::IsFinite(LocalNormal.SizeSquared()) || !LocalNormal.Normalize()) return false;
        // 保存原命中点。另取沿法线向内一毫米的样本，避免反向命中或落在钻孔内。
        if (!Part.ContainsLocal(Local) || !Part.ContainsLocal(Local - LocalNormal * .1)) return false;
        Out.Id = Part.Id;
        Out.GroupId = Part.GroupId;
        Out.Local = Local + StockOffset(Part.Spec);
        return true;
    }

    bool RemapWinchPoint(const TArray<FPiece>& Parts, FGHWinchPoint& Point, TConstArrayView<int32> Changed,
        const TMap<int32,int32>* FragmentSources)
    {
        if (Point.Id <= 0) return false;
        const auto Follow = [&](const FPiece& Part)
        {
            auto Next = Point;
            Next.Id = Part.Id;
            Next.GroupId = Part.GroupId;
            if (!HasWinchMaterial(Part,Next)) return false;
            Point = Next;
            return true;
        };

        // 先查原编号。普通提交只允许固定件转入动态组，切割还会重组已有残件。
        const int32 Index = Algo::BinarySearchBy(Parts,Point.Id,&FPiece::Id);
        if (Index != INDEX_NONE)
        {
            const auto& Part = Parts[Index];
            const bool bCanRegroup = (!Point.GroupId || FragmentSources) && Changed.Contains(Index);
            if ((Part.GroupId == Point.GroupId || bCanRegroup) && Follow(Part)) return true;
        }
        if (!FragmentSources || FragmentSources->IsEmpty()) return false;
        for (int32 I : Changed)
        {
            if (!Parts.IsValidIndex(I)) continue;
            const auto& Part = Parts[I];
            if (FragmentSources->FindRef(Part.Id) == Point.Id && Follow(Part)) return true;
        }
        return false;
    }
}
