#include "AI/GHWildHabitat.h"
#include "Combat/GHMonsterDefinition.h"
#include "Planet/GHHomeTerrain.h"

namespace GH::AI
{
    namespace
    {
        constexpr double GroveRadiusM = 8.;

        // 温和、湿润、土厚的缓坡更适合筑巢。局部落脚已单独筛选，区域条件只调节偏好。
        double DenSuitability(const Planet::FEnvironment& Env)
        {
            const double Mild = 1. - FMath::SmoothStep(12., 30., FMath::Abs(Env.TemperatureC - 15.));
            const double Moist = FMath::SmoothStep(0., .7, Env.Moisture);
            const double Soil = FMath::SmoothStep(0., 2., Env.SoilDepthM);
            const double Gentle = 1. - FMath::SmoothStep(.1, .55, Env.RegionalGrade);
            return FMath::Lerp(.5, 1., Mild * Moist * Soil * Gentle);
        }

        FIntVector GroveCell(FVector PointM)
        {
            const FVector P = PointM / GroveRadiusM;
            return {FMath::FloorToInt32(P.X), FMath::FloorToInt32(P.Y), FMath::FloorToInt32(P.Z)};
        }

        bool NearTree(const TMultiMap<FIntVector, FVector>& Roots, FVector FootM)
        {
            if (Roots.IsEmpty()) return false;
            const FIntVector Cell = GroveCell(FootM);
            for (int32 Z = -1; Z <= 1; ++Z)
            for (int32 Y = -1; Y <= 1; ++Y)
            for (int32 X = -1; X <= 1; ++X)
            {
                const FIntVector Neighbor = Cell + FIntVector(X, Y, Z);
                for (auto It = Roots.CreateConstKeyIterator(Neighbor); It; ++It)
                    if (FVector::DistSquared(FootM, It.Value()) <= GroveRadiusM * GroveRadiusM) return true;
            }
            return false;
        }
    }

    double FieldSupport(const Planet::FHomeTerrain& Field, FVector FootM)
    {
        const FVector Up = FootM.GetSafeNormal();
        if (!Up.IsNormalized() || FootM.ContainsNaN()) return 0.;
        FVector X, Y;
        Up.FindBestAxisVectors(X, Y);
        double Support = 1.;
        for (int32 Sample = 0; Sample < 4; ++Sample)
        {
            const FVector Side = (Sample < 2 ? X : Y) * (Sample % 2 ? 1. : -1.);
            const FVector NextUp = (FootM + Side).GetSafeNormal();
            const FVector NextM = NextUp * (Field.Radius() + Field.SurfaceHeight(NextUp));
            const FVector Normal = FVector::CrossProduct(Sample < 2 ? Y : X, NextM - FootM).GetSafeNormal();
            Support = FMath::Min(Support, FMath::Abs(Up.Dot(Normal)));
        }
        return Support;
    }

    TArray<FWildSite> BuildHabitats(const Planet::FHomeTerrain& Field,
        TConstArrayView<Planet::FSurfaceSite> Samples, FHabitatStats* Stats)
    {
        // 砍树只改变碰撞，初始林地偏好保持不变。
        const auto Trees = Field.Trees();
        TMultiMap<FIntVector, FVector> Roots;
        Roots.Reserve(Trees.Num());
        for (const auto& Tree : Trees) Roots.Add(GroveCell(Tree.RootM), Tree.RootM);

        const double RadiusM = Field.Radius();
        FHabitatStats Rejected;
        TArray<FWildSite> Sites;
        Sites.Reserve(Samples.Num());
        for (const auto& Sample : Samples)
        {
            const FVector FootM = Sample.FootM;
            if (Field.IsReserved(FootM))
            {
                ++Rejected.Reserved;
                continue;
            }
            const auto Env = Field.Environment(FootM);
            if (Env.WaterBed())
            {
                ++Rejected.Water;
                continue;
            }
            if (FieldSupport(Field, FootM) < .88)
            {
                ++Rejected.Steep;
                continue;
            }

            EHabitat Habitat = EHabitat::Open;
            if (Env.Bank > 0.) Habitat = EHabitat::Bank;
            else if (FootM.Size() - RadiusM >= 5.) Habitat = EHabitat::Highland;
            else if (NearTree(Roots, FootM)) Habitat = EHabitat::Grove;
            Sites.Add({Sample, Habitat, DenSuitability(Env)});
        }
        if (Stats) *Stats = Rejected;
        return Sites;
    }

    double WeightFor(EHabitat Habitat, const FGHMonsterDefinition& Monster)
    {
        switch (Habitat)
        {
        case EHabitat::Open: return Monster.OpenWeight;
        case EHabitat::Grove: return Monster.GroveWeight;
        case EHabitat::Bank: return Monster.BankWeight;
        case EHabitat::Highland: return Monster.HighlandWeight;
        }
        return 0.;
    }
}
