#include "Building/GHWinch.h"
#include "Building/GHStockSolid.h"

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
            Part.Rotation < 24 && Module::ValidSpec(Part.Spec);
    }

    double WinchTension(double Stretch, double Rate, double InvMass, double MaxForce)
    {
        if (Stretch <= 0 || MaxForce <= 0 || InvMass < 0 || !FMath::IsFinite(Stretch) ||
            !FMath::IsFinite(Rate) || !FMath::IsFinite(InvMass) || !FMath::IsFinite(MaxForce)) return 0;
        // 角频率 7/s，临界阻尼。两端固定时按卷筒等效质量加载，轻小残片额外限制相对加速度。
        const double Mass = InvMass > 0 ? 1. / InvMass : 260.;
        const double Limit = InvMass > 0 ? FMath::Min(MaxForce, Mass * 2800.) : MaxForce;
        return FMath::Clamp(Mass * (49. * Stretch + 14. * Rate), 0., Limit);
    }

    bool HasWinchMaterial(const FPiece& Part, const FGHWinchPoint& Point)
    {
        return Part.Id == Point.Id && Part.GroupId == Point.GroupId && CanAnchor(Part) &&
            !Point.Local.ContainsNaN() && Module::Solid::Contains(Part,Point.LocalPoint(Part.Spec));
    }

    bool MakeWinchPoint(const FPiece& Part, FVector Local, FVector LocalNormal, FGHWinchPoint& Out)
    {
        if (!CanAnchor(Part) || Local.ContainsNaN() || LocalNormal.ContainsNaN() ||
            !FMath::IsFinite(LocalNormal.SizeSquared()) || !LocalNormal.Normalize()) return false;
        // 保存原命中点。另取沿法线向内一毫米的样本，避免反向命中或落在钻孔内。
        if (!Module::Solid::Contains(Part,Local) || !Module::Solid::Contains(Part,Local - LocalNormal * .1)) return false;
        Out.Id = Part.Id;
        Out.GroupId = Part.GroupId;
        Out.Local = Local + StockOffset(Part.Spec);
        return true;
    }

    bool RemapWinchPoint(const TArray<FPiece>& Parts, FGHWinchPoint& Point, TConstArrayView<int32> Changed)
    {
        const int32 Index = Parts.IndexOfByPredicate([&](const FPiece& Part) { return Part.Id == Point.Id; });
        if (Index == INDEX_NONE) return false;
        auto Next = Point;
        if (!Next.GroupId && Changed.Contains(Index)) Next.GroupId = Parts[Index].GroupId;
        if (!HasWinchMaterial(Parts[Index],Next)) return false;
        Point = Next;
        return true;
    }
}
