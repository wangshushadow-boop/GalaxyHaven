#pragma once

#include "CoreMinimal.h"
#include "Engine/DataTable.h"
#include "Planet/GHPlanetCatalog.h"
#include "GHPlanetRows.generated.h"

USTRUCT()
struct FGHPlanetTemplateRow : public FTableRowBase
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere) FString TemplateId;
    UPROPERTY(EditAnywhere) int32 ReliefM = 0;
    UPROPERTY(EditAnywhere) int32 RegionScaleM = 0;
    UPROPERTY(EditAnywhere) int32 RidgeHeightM = 0;
    UPROPERTY(EditAnywhere) int32 RidgeHalfWidthM = 0;
    UPROPERTY(EditAnywhere) int32 CaveRadiusM = 0;
    UPROPERTY(EditAnywhere) int32 CaveDepthM = 0;
    UPROPERTY(EditAnywhere) int32 SoilDepthM = 0;
    UPROPERTY(EditAnywhere) int32 PlateauRadiusM = 0;
    UPROPERTY(EditAnywhere) int32 PassOffsetM = 0;
    UPROPERTY(EditAnywhere) int32 WallThicknessM = 0;
    UPROPERTY(EditAnywhere) int32 MinCopper = 0;
    UPROPERTY(EditAnywhere) int32 MinStone = 0;
    UPROPERTY(EditAnywhere) int32 CopperMaxGrade = MIN_int32;
    static constexpr int32 MaxCandidates = 16;
    UPROPERTY(EditAnywhere) int32 CandidateLimit = 0;
    UPROPERTY(EditAnywhere) int32 BaseTemperatureC = 0;
    UPROPERTY(EditAnywhere) int32 RainfallMm = 0;
    UPROPERTY(EditAnywhere) int32 RunoffPercent = 0;
    UPROPERTY(EditAnywhere) int32 RiverThresholdM3 = 0;
    UPROPERTY(EditAnywhere) int32 TreeCoverPercent = 0;
    UPROPERTY(EditAnywhere) int32 TreeSpacingM = 0;
    UPROPERTY(EditAnywhere) int32 TreeWood = 0;
    UPROPERTY(VisibleAnywhere) FString Comment;
    // 从登陆目录解析后冻结，生成线程不读取配置对象。
    EGHPlanetRole Role = EGHPlanetRole::Resource;
    bool bResourceForest = false;
};

namespace GH::Data
{
    FString ReadPlanetTemplates(TArray<FGHPlanetTemplateRow>& Rows);
    // 仅在整行校验通过后更新输出。生成线程使用冻结的数值，不再访问资产。
    FString ReadPlanetTemplate(const FString& TemplateId, FGHPlanetTemplateRow& Out);
}
