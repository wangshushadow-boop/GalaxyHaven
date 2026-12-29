#pragma once

#include "Planet/GHPlanetSpace.h"

namespace GH::Planet
{
    enum class ECavePart : uint8 { Adit, Main, Chamber, Branch };

    // 主洞、平硐和支洞都是两端带半径的线段。两端重合时就是球形洞厅。
    struct FCaveSection
    {
        ECavePart Part;
        FPointM Axis[2];
        double RadiusA, RadiusB;
        FBox Box{ForceInit};
        // 洞顶保护按基准球投影，不能代替三维挖空范围。
        FVector RoofA = FVector::ZeroVector, RoofB = FVector::ZeroVector;
        double RoofRadius = 0., RoofHeight = 0.;

        FVector A() const { return FromPointM(Axis[0]); }
        FVector B() const { return FromPointM(Axis[1]); }
        double RadiusAt(double T) const { return FMath::Lerp(RadiusA, RadiusB, T); }
        FVector WallDirection() const { return FVector::CrossProduct(A(), B()).GetSafeNormal(); }
        FVector FloorAt(double T) const;
        double RoofDistance(FVector Ground) const;
    };

    class FHomeCaves
    {
    public:
        static constexpr double CoverM = 2.;
        bool Add(ECavePart Part, FVector A, FVector B, double RadiusA, double RadiusB, double PlanetRadius);
        TConstArrayView<FCaveSection> Sections() const { return Parts; }
        double Carve(FVector P, double Density) const;
        bool Intersects(const FBox& Block) const;
        bool IsMineWall(FVector P) const;
        bool CopperSeam(FVector P) const;

    private:
        FBox Bounds{ForceInit};
        TArray<FCaveSection> Parts;
    };
}
