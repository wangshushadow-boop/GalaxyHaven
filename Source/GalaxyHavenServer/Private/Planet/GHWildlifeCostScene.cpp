#include "Planet/GHWildlife.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerState.h"
#include "Misc/Crc.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHWildBeast.h"

namespace GH::WildCost
{
    constexpr int32 RouteSteps = 32;
    constexpr int32 NearCapacity = 63; // 最大种群留一只远景个体
    // 同一领域共享版本号。用发现距离定位整个野兽参数域，避免维护另一张参数表。
    constexpr EGHParam WildlifeParam = EGHParam::WildDetection;

    static bool WriteAIConfig(const UWorld& World, const FGHMonsterCatalog& Catalog)
    {
        if (Catalog.Version <= 0 || Catalog.WildMonsterIds.IsEmpty()) return false;
        FString Params, Species;
        const auto& Domain = Debug::Def(WildlifeParam);
        for (const auto& Field : Debug::Definitions())
        {
            if (!Domain.SameDomain(Field)) continue;
            const double Value = Debug::Read(&World, Field.Id);
            if (!Field.Accepts(Value)) return false;
            if (!Params.IsEmpty()) Params += TEXT(",");
            Params.Appendf(TEXT("%s:%.17g"), Field.Key, Value);
        }
        for (const int32 Id : Catalog.WildMonsterIds)
        {
            const auto* Monster = Catalog.Find(Id);
            if (!Monster || Monster->Site != EGHMonsterSite::Field || Monster->Brain == EGHMonsterBrain::None)
                return false;
            if (!Species.IsEmpty()) Species += TEXT(",");
            Species.Appendf(TEXT("%d:%d"), Id, int32(Monster->Brain));
        }
        UE_LOG(LogTemp, Display, TEXT("WildCostAI catalog=%d params=%s species=%s"),
            Catalog.Version, *Params, *Species);
        return true;
    }

    static uint32 AddPoint(uint32 CRC, FVector Point)
    {
        const FIntVector Cm(FMath::RoundToInt(Point.X), FMath::RoundToInt(Point.Y), FMath::RoundToInt(Point.Z));
        return FCrc::MemCrc32(&Cm, sizeof(Cm), CRC);
    }

    // 选址不依赖负载类型与实际种群数量。三种负载都要求能容纳最大近场种群。
    static bool FindCourse(UWorld& World, double Radius, int32 Seed, FVector Landing,
        TArray<FTransform>& Route, TArray<FVector>& Starts, FTransform& Frame)
    {
        const auto Coordinates = Planet::FrameFor(&World);
        FRandomStream Sites(Seed);
        const double Capsule = GetDefault<AGHPlanetCharacter>()->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
        for (int32 Attempt = 0; Attempt < 128; ++Attempt)
        {
            const FVector Up = Sites.VRand();
            FVector Center;
            if (!AI::Ground(World, Coordinates, Up, Radius + 2000., Radius - 1800., Center) ||
                FVector::DistSquared(Center, Landing) < FMath::Square(1800.)) continue;
            Frame = FTransform(FRotationMatrix::MakeFromZ(Up).ToQuat(), Center);
            const FVector Axis = Frame.GetUnitAxis(EAxis::X);
            const auto Probe = [&](FVector Offset, FVector& Point)
            {
                return AI::Ground(World, Coordinates, Coordinates.UpAt(Center + Offset),
                    Radius + 2000., Radius - 1800., Point);
            };

            Route.Reset();
            for (int32 I = 0; I < RouteSteps; ++I)
            {
                const FVector Out = Axis.RotateAngleAxis(360. * I / RouteSteps, Up);
                FVector Point;
                if (!Probe(Out * 420., Point)) break;
                const FVector Normal = Coordinates.UpAt(Point);
                const auto Rotation = FRotationMatrix::MakeFromZX(Normal, FVector::CrossProduct(Up, Out)).ToQuat();
                Route.Emplace(Rotation, Point + Normal * (Capsule + 12. - AGHWildBeast::BodyHeight));
            }
            if (Route.Num() != RouteSteps) continue;

            Starts.Reset();
            for (int32 Ring = 0; Ring < 3; ++Ring)
            {
                // 交错取点，使小种群同样覆盖路线四周。每只都遵守实走时的间距。
                const int32 Slots = 24 + Ring * 6;
                for (int32 I = 0; I < Slots; ++I)
                {
                    const double Angle = 360. * ((I * 13) % Slots) / Slots;
                    FVector Point;
                    if (!Probe(Axis.RotateAngleAxis(Angle, Up) * (870. + Ring * 225.), Point)) continue;
                    if (Starts.ContainsByPredicate([Point](FVector Other)
                        { return FVector::DistSquared(Point, Other) < FMath::Square(210.); })) continue;
                    Starts.Add(Point);
                    if (Starts.Num() == NearCapacity) return true;
                }
            }
        }
        return false;
    }
}

bool UGHWildlife::PrepareCostScene(TArray<AGHPlanetCharacter*, TInlineAllocator<8>>& Players)
{
    using namespace GH::WildCost;
    if (Players.Num() > 2)
    {
        FailCost(TEXT("采样场景只允许两名玩家加入"));
        return false;
    }
    if (Players.IsEmpty()) return false;
    for (const auto* Player : Players)
        if (!Player->GetPlayerState() ||
            (!CostRun.Step && !CostRun.Net.IsMeasuring() && !Player->GetCharacterMovement()->IsMovingOnGround())) return false;
    if (Players.Num() == 2 && Players[0]->GetPlayerState()->GetPlayerId() > Players[1]->GetPlayerState()->GetPlayerId())
        Players.Swap(0, 1);

    const auto* Game = GetWorld()->GetGameState<AGHGalaxyGameState>();
    const auto* Tuning = GetWorld()->GetSubsystem<UGHDebugTuning>();
    if (!Game || !Tuning)
    {
        FailCost(TEXT("采样场景无法读取专服目录或野兽参数"));
        return false;
    }
    const auto& Catalog = Game->Catalogs().Monsters();
    const int32 Revision = Tuning->Revision(WildlifeParam);
    // 首端建场时只记录一次，等待第二端和零预热网络刷新时复用同一份配置。
    if (!CostRun.CatalogVersion)
    {
        if (!WriteAIConfig(*GetWorld(), Catalog))
        {
            FailCost(TEXT("野兽参数或物种策略无效"));
            return false;
        }
        CostRun.CatalogVersion = Catalog.Version;
        CostRun.TuningRevision = Revision;
        TArray<FVector> Starts;
        FTransform Frame;
        const FVector Landing = Players[0]->LandingPose.GetLocation();
        if (!FindCourse(*GetWorld(), Radius, CostRun.Seed, Landing, CostRun.Route, Starts, Frame))
        {
            FailCost(TEXT("找不到完整地表路线和足够的种群落点"));
            return false;
        }
        const FVector Center = Frame.GetLocation();
        const auto* Active = Scene.Get();
        const int32 Count = CostRun.Count;
        const int32 NearCount = CostRun.Mode == TEXT("Patrol") ? 0 : Count - 1;
        // 创建、销毁和移动都能触发切场。回调之后重新确认槽位，不跨调用保留 Walker 引用。
        const auto Current = [&] { return IsCurrent(Active) && CostRun.Count == Count && Herd.Num() == Count; };
        Random.Initialize(CostRun.Seed);
        FirstSpecies = 0;
        Herd.SetNum(Count);
        uint32 HerdCRC = 0;
        for (int32 I = 0; I < Count; ++I)
        {
            AGHWildBeast* Beast = nullptr;
            // 复用正常创建、绑定和生命初始化。巡游与远景个体的领地远离两人整条路线。
            for (int32 Attempt = 0; Attempt < 8; ++Attempt)
            {
                const bool bPlaced = PlaceFixture(I, nullptr);
                if (!Current()) return false;
                if (!bPlaced) continue;
                Beast = Herd[I].Beast.Get();
                if (!Beast || I < NearCount) break;
                const FVector Home = Herd[I].Home;
                if (FVector::DistSquared(Home, Center) >= FMath::Square(6000.) &&
                    FVector::DistSquared(Home, Landing) >= FMath::Square(6000.)) break;
                const bool bRemoved = Beast->Destroy();
                if (!Current()) return false;
                Beast = nullptr;
                if (!bRemoved || Herd[I].Beast.IsValid()) break;
            }
            if (!Beast)
            {
                FailCost(TEXT("无法按指定数量创建固定种群"));
                return false;
            }
            if (I < NearCount)
            {
                const FVector Start = Starts[I];
                const FVector Up = Game->Planet().Frame().UpAt(Start);
                const bool bMoved = Beast->SetActorLocationAndRotation(Start,
                    FRotationMatrix::MakeFromZX(Up, Center - Start).ToQuat());
                if (!Current()) return false;
                if (!bMoved || Herd[I].Beast.Get() != Beast || !Beast->GetActorLocation().Equals(Start, .1))
                {
                    FailCost(TEXT("野兽未到达近场指定站位"));
                    return false;
                }
                Herd[I].Home = Start;
            }
            const int32 Identity[] = {Beast->GetNumber(), Beast->MonsterId()};
            HerdCRC = FCrc::MemCrc32(Identity, sizeof(Identity), HerdCRC);
            HerdCRC = AddPoint(HerdCRC, Beast->GetActorLocation());
        }

        if (CostRun.Mode == TEXT("Blocked"))
        {
            // 透明围栏只挡移动和寻路扫掠，保留目标视线。实际碰撞反复触发原有停滞检测和搜索预算。
            const FVector Up = Frame.GetUnitAxis(EAxis::Z);
            for (int32 I = 0; I < 12; ++I)
            {
                const FVector Out = Frame.GetUnitAxis(EAxis::X).RotateAngleAxis(I * 30., Up);
                auto* Wall = NewObject<UBoxComponent>(Scene.Get());
                Wall->SetMobility(EComponentMobility::Static);
                Wall->InitBoxExtent(FVector(12., 190., 1000.));
                Wall->SetWorldLocationAndRotation(Center + Out * 680., FRotationMatrix::MakeFromZX(Up, Out).ToQuat());
                Wall->SetCollisionObjectType(ECC_WorldDynamic);
                Wall->SetCollisionResponseToAllChannels(ECR_Ignore);
                Wall->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
                Wall->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
                Wall->RegisterComponent();
                CostRun.Walls.Add(Wall);
                if (!Wall->IsRegistered())
                {
                    FailCost(TEXT("围栏碰撞注册失败"));
                    return false;
                }
            }
        }
        uint32 RouteCRC = 0;
        for (const auto& Pose : CostRun.Route) RouteCRC = AddPoint(RouteCRC, Pose.GetLocation());
        UE_LOG(LogTemp, Display, TEXT("WildCostScene route=ring32-v1 crc=%u count=%d near=%d walls=%d herd=%u"),
            RouteCRC, Herd.Num(), NearCount, CostRun.Walls.Num(), HerdCRC);
    }
    else if (Catalog.Version != CostRun.CatalogVersion || Revision != CostRun.TuningRevision)
    {
        FailCost(TEXT("采样期间怪物目录或野兽参数发生变化"));
        return false;
    }

    // 首端先收全静止种群，第二端晚加入。按模拟步给两名玩家回放相隔半圈的同一条路线。
    if (Players.Num() != 2) return false;
    // 零预热也先让初始场景完成一次网络刷新，避免重复回放第一个路点。
    if (!CostRun.Warmup && !CostRun.Net.IsMeasuring()) return true;
    for (int32 I = 0; I < Players.Num(); ++I)
    {
        const auto& Pose = CostRun.Route[(CostRun.Step + I * RouteSteps / 2) % RouteSteps];
        Players[I]->GetCharacterMovement()->SetGravityDirection(-Pose.GetUnitAxis(EAxis::Z));
        if (!Players[I]->SetActorTransform(Pose, false, nullptr, ETeleportType::TeleportPhysics) ||
            !Players[I]->GetActorLocation().Equals(Pose.GetLocation(), .1))
        {
            FailCost(TEXT("玩家未到达本步指定路点"));
            return false;
        }
    }
    return true;
}
#endif
