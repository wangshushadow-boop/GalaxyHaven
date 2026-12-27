#pragma once

#include "Data/GHPlanetRows.h"
#include "Planet/GHHomeTerrain.h"
#include "Planet/GHPlanetSpace.h"
#include <span>

namespace GH::Planet
{
    // 地表通路用地面点，挖空区域用三维轴线。坐标均为相对星心的米数。
    struct FHomeLayout
    {
        struct FOpening
        {
            TArray<FPointM> Axis;
            std::span<const FPointM> Path() const { return {Axis.GetData(), size_t(Axis.Num())}; }
            double Radius = 0;
            FBox Box{ForceInit};
            bool Finish(double Width);
            double Carve(FVector P, double Density) const;
        };

        FHomeLandmarks Sites;
        TArray<FVector> Trail;
        TArray<FVector> MineFloor;
        FOpening Cave, Adit[2];
        FVector Side;
        bool Build(uint32 Seed, double Radius, const FGHPlanetTemplateRow& Config);
        double Shape(FVector Unit, double Natural, const FGHPlanetTemplateRow& Config) const;
        bool CopperSeam(FVector P) const;
        bool Reserved(FVector P, double PlateauRadius) const;
        uint32 Fingerprint(TConstArrayView<FResourceRoute> Routes) const;
        uint32 SampleMaterials(const FHomeTerrain& Field) const;

    private:
        FVector Up, Forward;
        FPointM Ridge[2];
        FBox RidgeBox{ForceInit};
        double R = 0, Base = 0, PassY = 0, Crown = 0, EndX = 0;
        FVector At(double X, double Y, double Height) const;
    };

    // 在专服临时安装候选区块碰撞，结束时一并撤下。空字符串表示可发布。
    FString CheckHomeCandidate(const UWorld& World, const FHomeTerrain& Field, const FHomeLayout& Layout,
        const FGHPlanetTemplateRow& Config);
}
