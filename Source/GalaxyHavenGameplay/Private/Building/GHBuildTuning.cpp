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
    Bound(FreeDepthCm, Defaults.FreeDepthCm, 40., 800.);
    Bound(SnapDepthCm, Defaults.SnapDepthCm, FreeDepthCm, 800.);
    Bound(ContactSkinCm, Defaults.ContactSkinCm, 0., 1.);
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
    FLoadRules Rules(CapacityScale(World));
    if (IsInGameThread()) Rules.State = World.GetGameState<AGHGalaxyGameState>();
    return Rules;
}

FGHBuildTuning GH::Building::Tuning(const UWorld& World)
{
    const auto* State = World.GetGameState<AGHGalaxyGameState>();
    auto Settings = State ? State->GetChart().Placement : FGHBuildTuning{};
    if (const auto* Store = World.GetSubsystem<UGHDebugTuning>())
    {
        Settings.FreeDepthCm = Store->Get(EGHParam::FreeDepth);
        Settings.SnapDepthCm = Store->Get(EGHParam::SnapDepth);
        Settings.ContactSkinCm = Store->Get(EGHParam::Skin);
        Settings.SnapEnterCm = Store->Get(EGHParam::SnapEnter);
        Settings.SnapExitCm = Store->Get(EGHParam::SnapExit);
    }
    return Settings;
}
