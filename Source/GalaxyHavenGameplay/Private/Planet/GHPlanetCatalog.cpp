#include "Planet/GHPlanetCatalog.h"
#include "Planet/GHHomeTerrain.h"
#include "Galaxy/GalaxyMap.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Engine/World.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include <gametools/voxel/demand.hpp>

void UGHPlanetCatalog::PostInitProperties()
{
    Super::PostInitProperties();
    if (!HasAnyFlags(RF_ClassDefaultObject)) return;
    // 测试家园不能通过覆盖正式目录启用。独立开发配置只在明确请求时读取。
    Planets.RemoveAll([](const auto& P) { return P.Role == EGHPlanetRole::TestHome; });
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
    const TCHAR* Args = FCommandLine::Get();
    FString Entry;
    if (!FParse::Param(Args, TEXT("GHTestHome")) &&
        !(FParse::Value(Args, TEXT("GHPlanet="), Entry) && Entry == TEXT("H1"))) return;
    FConfigFile Profile;
    Profile.Read(FPaths::ProjectConfigDir() / TEXT("TestHome.ini"));
    FString Value;
    FGHPlanetDefinition Home;
    if (!Profile.GetString(TEXT("TestHome"), TEXT("Definition"), Value) ||
        !FGHPlanetDefinition::StaticStruct()->ImportText(*Value, &Home, this, PPF_None, GWarn, TEXT("Definition")) ||
        Home.Role != EGHPlanetRole::TestHome || !Policy(Home.Streaming))
    {
        UE_LOG(LogTemp, Error, TEXT("Config/TestHome.ini 中的测试家园定义无效"));
        return;
    }
    Planets.Add(MoveTemp(Home));
#endif
}

int32 FGHPlanetDefinition::DiameterFor(uint32 GalaxySeed) const
{
    if (DefaultDiameterM) return DefaultDiameterM;
    return GH::Galaxy::SampleDiameter(GalaxySeed, TCHAR_TO_UTF8(*Id), MinDiameterM, MaxDiameterM).value_or(0);
}

const FGHPlanetDefinition* UGHPlanetCatalog::StartSite(const FString& Requested, bool bPreset) const
{
    const auto* Site = Find(Requested.IsEmpty() ? DefaultId : Requested);
    // 私人星仅能由已核验权限的主星进程按需创建，禁止从命令行直接开服。
    if (Site && Site->Role == EGHPlanetRole::Home) return nullptr;
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
    if (!bPreset) return Site;
    if (!Requested.IsEmpty()) return nullptr;
    const auto* Home = Planets.FindByPredicate([](const auto& P){ return P.Role == EGHPlanetRole::TestHome; });
    return Home ? Find(Home->Id) : nullptr;
#else
    return !bPreset && Site && Site->Role != EGHPlanetRole::TestHome ? Site : nullptr;
#endif
}

bool UGHPlanetCatalog::CanFly(const FString& From, const FString& To, bool bTestHome) const
{
    const auto* A = Find(From);
    const auto* B = Find(To);
    if (!A || !B || A == B) return false;
    if (bTestHome && (A->Role == EGHPlanetRole::Home || B->Role == EGHPlanetRole::Home)) return false;
    if (A->Role == EGHPlanetRole::TestHome || B->Role == EGHPlanetRole::TestHome) return bTestHome;
    return A->Role == EGHPlanetRole::Hub || B->Role == EGHPlanetRole::Hub;
}

bool UGHPlanetCatalog::IsFreightStop(const FString& Id) const
{
    const auto* Site = Find(Id);
    return Site && (Site->Role == EGHPlanetRole::Hub ||
        (Site->Role == EGHPlanetRole::Resource && CanFly(DefaultId, Id)));
}

bool FGHStreamingRadii::Valid() const
{
    return CoreM > 0 && CacheM <= MaxCacheM &&
        gametools::voxel::ChunkBands::make(CoreM, ActiveM, PreloadM, CacheM).has_value();
}

const FGHStreamingRadii* UGHPlanetCatalog::Policy(const FString& Key) const
{
    return Policies.FindByPredicate([&](const auto& P) { return P.Key.Equals(Key, ESearchCase::CaseSensitive); });
}

const FGHPlanetDefinition* UGHPlanetCatalog::Find(const FString& Id) const
{
    const auto* D = Planets.FindByPredicate([&](const auto& P) { return P.Id.Equals(Id, ESearchCase::CaseSensitive); });
    if (!D || D->Templates.IsEmpty() || D->MinDiameterM <= 0 || D->MaxDiameterM < D->MinDiameterM ||
        (D->DefaultDiameterM && !FMath::IsWithinInclusive(D->DefaultDiameterM, D->MinDiameterM, D->MaxDiameterM)))
        return nullptr;
    if (D->HomeSlot < 0 || (D->HomeSlot
        ? !D->Id.Equals(TEXT("H") + LexToString(D->HomeSlot), ESearchCase::CaseSensitive)
        : !GH::Galaxy::IsPublicSite(TCHAR_TO_UTF8(*D->Id)))) return nullptr;
    const bool bCenter = D->Id.Equals(UTF8_TO_TCHAR(GH::Galaxy::CentralId), ESearchCase::CaseSensitive);
    if ((D->Role == EGHPlanetRole::Hub) != bCenter || GH::Planet::IsHome(D->Role) != (D->HomeSlot > 0) ||
        (D->Role == EGHPlanetRole::TestHome) != (D->HomeSlot == 1) ||
        (bCenter && !D->WildMonsterIds.IsEmpty())) return nullptr;
    const auto* Radii = Policy(D->Streaming);
    return Radii && Radii->Valid() ? D : nullptr;
}

FString UGHPlanetCatalog::Validate(const TSet<FString>& TemplateIds) const
{
    TSet<FString> Keys;
    for (const auto& P : Policies)
    {
        if (P.Key.IsEmpty() || Keys.Contains(P.Key) || !P.Valid()) return TEXT("加载策略无效或重复 ") + P.Key;
        Keys.Add(P.Key);
    }
    // FString 的集合查找忽略大小写。配置引用须和生成时的模板选择一样精确匹配。
    const auto HasTemplate = [&](const FString& Name)
    {
        const auto* Id = TemplateIds.Find(Name);
        return Id && Id->Equals(Name, ESearchCase::CaseSensitive);
    };
    Keys.Reset();
    for (const auto& Name : ResourceForests)
    {
        if (!HasTemplate(Name) || Keys.Contains(Name)) return TEXT("资源林模板缺失或重复 ") + Name;
        Keys.Add(Name);
    }
    const auto* Hub = Find(DefaultId);
    if (!Hub || Hub->Role != EGHPlanetRole::Hub) return TEXT("默认入口须为中央主星 ") + DefaultId;
    bool bResource = false, bHome = false;
    Keys.Reset();
    for (const auto& D : Planets)
    {
        if (Keys.Contains(D.Id) || !Find(D.Id))
            return TEXT("登陆定义无效或重复 ") + D.Id;
        if (bHome && D.Role == EGHPlanetRole::TestHome) return TEXT("测试家园重复 ") + D.Id;
        bHome |= D.Role == EGHPlanetRole::TestHome;
        bResource |= D.Role == EGHPlanetRole::Resource;
        Keys.Add(D.Id);
        TSet<FString> Used;
        for (const auto& Name : D.Templates)
        {
            if (!HasTemplate(Name) || Used.Contains(Name)) return D.Id + TEXT(" 模板缺失或重复 ") + Name;
            Used.Add(Name);
        }
    }
    if (!bResource) return TEXT("至少开放一颗往返主星的资源星");
    return {};
}

namespace GH::Planet
{
    EGHPlanetRole Role(const UWorld& World)
    {
        const auto* State = World.GetGameState<AGHGalaxyGameState>();
        return State ? State->Planet().Role() : EGHPlanetRole::Hub;
    }

    bool CrossesProtected(const UWorld& World, FVector FromCm, FVector ToCm, double MarginCm, bool bTerrain)
    {
        const auto Kind = Role(World);
        if (Kind == EGHPlanetRole::Hub || Kind == EGHPlanetRole::TestHome) return Kind == EGHPlanetRole::Hub;
        const auto& Planet = World.GetGameState<AGHGalaxyGameState>()->Planet();
        const auto Terrain = Planet.Terrain();
        if (!Terrain || FromCm.ContainsNaN() || ToCm.ContainsNaN() || !FMath::IsFinite(MarginCm)) return true;
        return Terrain->Landmarks().Protects(Kind, Planet.Frame().ToLocal(FromCm), Planet.Frame().ToLocal(ToCm),
            FMath::Max(0., MarginCm) * .01, bTerrain);
    }

    bool FHomeLandmarks::Protects(EGHPlanetRole Role, FVector FromM, FVector ToM, double MarginM, bool bTerrain) const
    {
        if (Role == EGHPlanetRole::Hub || Role == EGHPlanetRole::TestHome) return Role == EGHPlanetRole::Hub;
        const double Margin = FMath::Max(0., MarginM);
        const auto Near = [&](FVector Center, double RadiusM)
        {
            const FVector Point = FromM == ToM ? FromM : FMath::ClosestPointOnSegment(Center, FromM, ToM);
            return FVector::DistSquared(Center, Point) <= FMath::Square(RadiusM + Margin);
        };
        // 台地包含落点、站点和登船区。靶场五米内只保留地面与净空，不计入战斗安全区。
        return Near(Plateau, SafeRadiusCm * .01) || (bTerrain && Role == EGHPlanetRole::Resource && Near(Training, 5.));
    }
}
