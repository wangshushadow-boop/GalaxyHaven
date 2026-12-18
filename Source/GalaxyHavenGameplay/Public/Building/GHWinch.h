#pragma once

#include "CoreMinimal.h"
#include "Building/GHHomeBuilding.h"
#include "GHWinch.generated.h"

// Local 始终相对原构件坐标系，单位厘米。墙片共用原墙坐标系，另记格号以跟踪材料归属。
USTRUCT()
struct GALAXYHAVENGAMEPLAY_API FGHWinchPoint
{
    GENERATED_BODY()

    UPROPERTY()
    int32 Id = 0;

    UPROPERTY()
    int32 GroupId = 0;

    UPROPERTY()
    int32 WallId = 0;

    UPROPERTY()
    int32 Cell = INDEX_NONE;

    UPROPERTY()
    FVector Local = FVector::ZeroVector;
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

    // 在结构提交后传入本次变更的构件下标。只允许跟随本次刚移交的其他墙片。
    // 返回 false 时保持原值，调用方应立即释放挂点。
    GALAXYHAVENGAMEPLAY_API bool RemapWinchPoint(const TArray<FPiece>& Parts, FGHWinchPoint& Point,
        TConstArrayView<int32> Changed = {});
}
