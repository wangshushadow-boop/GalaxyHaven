#include "AI/GHWildHabitat.h"
#include "Journey/GHQuestCatalog.h"
#include "Planet/GHHomeTerrain.h"

namespace GH::AI
{
    namespace
    {
        constexpr double GroveRadiusM = 8.;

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
            if (Env.River > 0. || Env.Lake > 0.)
            {
                ++Rejected.Water;
                continue;
            }

            EHabitat Habitat = EHabitat::Open;
            if (Env.Bank > 0.) Habitat = EHabitat::Bank;
            else if (FootM.Size() - RadiusM >= 5.) Habitat = EHabitat::Highland;
            else if (NearTree(Roots, FootM)) Habitat = EHabitat::Grove;
            Sites.Add({Sample, Habitat});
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
