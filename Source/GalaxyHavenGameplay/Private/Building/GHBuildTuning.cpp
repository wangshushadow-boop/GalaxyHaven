#include "Building/GHHomeBuilding.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"

void FGHBuildTuning::Normalize()
{
    const FGHBuildTuning Defaults;
    const auto Bound = [](double& Value, double Fallback, double Low, double High)
    {
        Value = FMath::Clamp(FMath::IsFinite(Value) ? Value : Fallback, Low, High);
    };
    // 允许调试时关掉对齐或内嵌。脱离距离不可小于进入距离。
    LiftStepCm = FMath::Clamp(LiftStepCm, 1, 100);
    MaxLiftSteps = FMath::Clamp(MaxLiftSteps, 0, 24);
    Bound(FreeDepthCm, Defaults.FreeDepthCm, 40., 800.);
    Bound(SnapDepthCm, Defaults.SnapDepthCm, FreeDepthCm, 800.);
    Bound(MinGroundDot, Defaults.MinGroundDot, .5, 1.);
    Bound(ContactSkinCm, Defaults.ContactSkinCm, 0., 1.);
    Bound(DecorInsetCm, Defaults.DecorInsetCm, 0., 5.);
    Bound(SnapEnterCm, Defaults.SnapEnterCm, 0., 50.);
    Bound(SnapExitCm, Defaults.SnapExitCm, SnapEnterCm, 75.);
}

int32 GH::Building::PlacementVersion(const UWorld& World)
{
    const auto* Store = World.GetSubsystem<UGHDebugTuning>();
    return Store ? Store->Revision(EGHParam::SnapEnter) : 0;
}

double GH::Building::CapacityScale(const UWorld& World)
{
    return GH::Debug::Read(&World, EGHParam::CapacityScale);
}

GH::Building::FLoadRules GH::Building::LoadRules(const UWorld& World)
{
    return {CapacityScale(World), GH::Debug::Read(&World, EGHParam::DeckMargin)};
}

int32 GH::Building::TurnDegrees(const UWorld& World, EPart Kind)
{
    // 只影响下一次转动。旧朝向和蓝图仍使用原有 15° 编码。
    EGHParam Id;
    switch (Kind)
    {
    case EPart::Foundation: Id = EGHParam::FoundationTurn; break;
    case EPart::Fence: Id = EGHParam::FenceTurn; break;
    case EPart::Decor: Id = EGHParam::DecorTurn; break;
    case EPart::Wall: Id = EGHParam::WallTurn; break;
    case EPart::Post: Id = EGHParam::PostTurn; break;
    case EPart::Beam: return 180;
    default: Id = EGHParam::PlateTurn; break;
    }
    return int32(GH::Debug::Read(&World, Id));
}

FGHBuildTuning GH::Building::Tuning(const UWorld& World)
{
    const auto* State = World.GetGameState<AGHGalaxyGameState>();
    auto Settings = State ? State->GetChart().Placement : FGHBuildTuning{};
    if (const auto* Store = World.GetSubsystem<UGHDebugTuning>())
    {
        Settings.LiftStepCm = int32(Store->Get(EGHParam::LiftStep));
        Settings.MaxLiftSteps = int32(Store->Get(EGHParam::MaxLift));
        Settings.FreeDepthCm = Store->Get(EGHParam::FreeDepth);
        Settings.SnapDepthCm = Store->Get(EGHParam::SnapDepth);
        Settings.MinGroundDot = Store->Get(EGHParam::MinDot);
        Settings.ContactSkinCm = Store->Get(EGHParam::Skin);
        Settings.DecorInsetCm = Store->Get(EGHParam::Inset);
        Settings.SnapEnterCm = Store->Get(EGHParam::SnapEnter);
        Settings.SnapExitCm = Store->Get(EGHParam::SnapExit);
    }
    return Settings;
}
