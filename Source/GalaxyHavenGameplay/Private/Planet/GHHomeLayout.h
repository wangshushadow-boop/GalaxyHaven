#pragma once

#include "Data/GHPlanetRows.h"
#include "Planet/GHHomeCaves.h"
#include "Planet/GHHomeTerrain.h"

namespace GH::Planet
{
    class FLandform;

    // 地表通路用地面点，挖空区域用三维轴线。坐标均为相对星心的米数。
    struct FHomeLayout
    {
        FHomeLandmarks Sites;
        TArray<FVector> Trail;
        TArray<FVector> MineFloor;
        FVector AditFloor[2];
        FHomeCaves Caves;
        bool Build(uint32 Seed, const FLandform& Land, const FGHPlanetTemplateRow& Config);
        double Shape(FVector Unit, double Natural, const FGHPlanetTemplateRow& Config) const;
        double ProtectionDistance(FVector Unit, double PlateauRadius) const;
        bool Reserved(FVector P, double PlateauRadius) const;
        uint32 Fingerprint(TConstArrayView<FResourceRoute> Routes) const;
        uint32 SampleMaterials(const FHomeTerrain& Field) const;

    private:
        FVector Up, Forward, Side;
        FPointM Ridge[4];
        FBox RidgeBox{ForceInit};
        double R = 0, Base = 0, Crown = 0, EndX = 0;
        bool Place(uint32 Seed, const FLandform& Land, const FGHPlanetTemplateRow& Config);
        bool BuildMine(uint32 Seed, const FGHPlanetTemplateRow& Config);
        bool ClearsRoute(FVector A, FVector B, double Radius, double PlateauRadius) const;
        FVector At(double X, double Y, double Height) const;
        double PadHeight(FVector Unit, double Height, double Radius) const;
        double TrailDistance(FVector P) const;
    };

    // 在专服临时安装候选区块碰撞，结束时一并撤下。空字符串表示可发布。
    FString CheckHomeCandidate(const UWorld& World, const FHomeTerrain& Field, const FHomeLayout& Layout,
        const FGHPlanetTemplateRow& Config);
}
