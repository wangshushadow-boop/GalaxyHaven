#pragma once

#include "CoreMinimal.h"
#include "Building/GHHomeBuilding.h"
#include "GHWinch.generated.h"

// Local 以原毛坯中心为原点，单位厘米。已安装件截短后由 LocalPoint 转为当前构件局部坐标。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHWinchPoint
{
    GENERATED_BODY()

    UPROPERTY()
    int32 Id = 0;

    UPROPERTY()
    int32 GroupId = 0;

    UPROPERTY()
    FVector Local = FVector::ZeroVector;

    FVector LocalPoint(const FGHPartSpec& Spec) const;
};

USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHWinchState
{
    GENERATED_BODY()

    UPROPERTY()
    FGHWinchPoint A;

    UPROPERTY()
    FGHWinchPoint B;

    UPROPERTY()
    bool bReeling = false;

    UPROPERTY()
    int32 Serial = 0;
};

namespace GH::Building
{
    // 伸长量为厘米，分离速度为厘米/秒，两个刚体的质量倒数之和为 1/千克，固定端贡献零。
    double WinchTension(double Stretch, double Rate, double InvMass, double MaxForce);
    bool HasWinchMaterial(const FPiece& Part, const FGHWinchPoint& Point);

    GALAXYHAVENGAMEPLAY_API bool MakeWinchPoint(const FPiece& Part, FVector Local, FVector LocalNormal,
        FGHWinchPoint& Out);

    // Changed 为本次变更下标。切割时传入新片到原件的映射，允许挂点随原材料转移和改组。
    // 返回 false 时保持原值，调用方应立即释放挂点。
    GALAXYHAVENGAMEPLAY_API bool RemapWinchPoint(const TArray<FPiece>& Parts, FGHWinchPoint& Point,
        TConstArrayView<int32> Changed = {}, const TMap<int32,int32>* FragmentSources = nullptr);
}
