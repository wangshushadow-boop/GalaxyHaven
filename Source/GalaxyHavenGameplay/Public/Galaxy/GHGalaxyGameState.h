#pragma once

#include "GameFramework/GameStateBase.h"
#include "Galaxy/GHGalaxyChart.h"
#include "Galaxy/GHWorldCatalogs.h"
#include "Building/GHBuildingState.h"
#include "Planet/GHHomeState.h"
#include "Debug/GHDebug.h"
#include "Settings/GHRuleDefaults.h"
#include "GHGalaxyGameState.generated.h"

// 会话入口只协调星图和规则的发布。场景卸载不改变本世界的目录、地形或建造历史。
UCLASS(Config=Game)
class GALAXYHAVENGAMEPLAY_API AGHGalaxyGameState : public AGameStateBase
{
    GENERATED_BODY()

public:
    AGHGalaxyGameState();
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    const FGHGalaxyChart& GetChart() const { return Chart; }
    const UGHWorldCatalogs& Catalogs() const { return *WorldCatalogs; }
    UGHHomeState& Home() const { return *HomeState; }
    UGHBuildingState& Structures() const { return *BuildingState; }

private:
    friend class UGHGalaxySubsystem;
    void PublishChart();
    void ConfigureRules(UGHDebugTuning& Store);
    void OnTuned(EGHParam Id, UGHDebugTuning* Store);
    UFUNCTION()
    void OnRep_World();

    UPROPERTY() TObjectPtr<UGHWorldCatalogs> WorldCatalogs;
    UPROPERTY() TObjectPtr<UGHHomeState> HomeState;
    UPROPERTY() TObjectPtr<UGHBuildingState> BuildingState;
    UPROPERTY(ReplicatedUsing=OnRep_World) FGHGalaxyChart Chart;
    UPROPERTY(ReplicatedUsing=OnRep_World) FGHDebugSnapshot GameplayRules;

    // 仅在专服发布世界时读取配置，后续生效值统一由调参系统管理。
    // 半径用厘米，速度用厘米/秒，冲量阈值和上限由速度乘以质量得到。
    UPROPERTY(Config)
    FGHBuildTuning BuildSettings;

    UPROPERTY(Config)
    double BlastRadiusCm = GH::Defaults::BlastRadius;
    UPROPERTY(Config)
    double BlastSpeed = GH::Defaults::BlastSpeed;
    UPROPERTY(Config)
    double ImpactSpeed = GH::Defaults::ImpactSpeed;
    UPROPERTY(Config)
    double WinchSpeed = GH::Defaults::WinchSpeed;
    UPROPERTY(Config)
    double WinchMaxForce = GH::Defaults::WinchMaxForce;
    UPROPERTY(Config)
    double RockImpactSpeed = GH::Defaults::RockImpactSpeed;
    UPROPERTY(Config)
    double FoundationImpactSpeed = GH::Defaults::FoundationImpactSpeed;
    UPROPERTY(Config)
    double MaxImpulseSpeed = GH::Defaults::MaxImpulseSpeed;
    UPROPERTY(Config)
    int32 ImpactTargetsPerStep = GH::Defaults::ImpactTargetsPerStep;
};
