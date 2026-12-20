#include "Galaxy/GHGalaxyGameState.h"
#include "Debug/GHDebug.h"
#include "Settings/GHRuleDefaults.h"
#include "Galaxy/GHGalaxySubsystem.h"
#include "Inventory/GHItemCatalog.h"
#include "Building/GHBuildingDebris.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"
#include "Planet/GHHomeTerrain.h"
#include "Planet/GHHomeScene.h"

void AGHGalaxyGameState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AGHGalaxyGameState, GameplayRules);
    DOREPLIFETIME(AGHGalaxyGameState, Chart);
    DOREPLIFETIME(AGHGalaxyGameState, JourneyCatalog);
    DOREPLIFETIME(AGHGalaxyGameState, SkillCatalog);
    DOREPLIFETIME(AGHGalaxyGameState, WallCatalog);
    DOREPLIFETIME(AGHGalaxyGameState, QuestCatalog);
    DOREPLIFETIME(AGHGalaxyGameState, ItemCatalogVersion);
}

double AGHGalaxyGameState::GetBlastRadius() const
{
    if (GetWorld())
        if (const auto* Store = GetWorld()->GetSubsystem<UGHDebugTuning>(); Store && Store->HasOverride(EGHParam::BlastRadius))
            return Store->Get(EGHParam::BlastRadius);
    return Chart.BlastRadius;
}

void AGHGalaxyGameState::PublishChart()
{
    // 版本和编号以当前世界的 GameState 为会话边界。重开家园不能重发星图或清空历史。
    if (!HasAuthority() || HomeTerrain.IsValid())
    {
        return;
    }

    ItemCatalogVersion = GH::Pack::ItemCatalogVersion();
    UE_LOG(LogTemp, Display, TEXT("Item catalog version=%d"), ItemCatalogVersion);
    // 新世界启动时装载一次。目录不可用时保留星球、移动与战斗。
    const FString QuestError = GH::Quests::LoadCatalog(QuestCatalog, GetWorld());
    if (!QuestError.IsEmpty())
    {
        UE_LOG(LogTemp, Error, TEXT("委托目录加载失败 %s"), *QuestError);
    }
    else
    {
        UE_LOG(LogTemp, Display, TEXT("Quest catalog version=%d quests=%d monsters=%d tables=%d"),
            QuestCatalog.Version, QuestCatalog.Entries.Num(), QuestCatalog.Monsters.Num(), QuestCatalog.Tables.Num());
    }
    const FString SkillError = GH::Skills::LoadCatalog(SkillCatalog, GetWorld());
    if (!SkillError.IsEmpty())
    {
        UE_LOG(LogTemp, Error, TEXT("技能目录加载失败 %s"), *SkillError);
    }
    else
    {
        UE_LOG(LogTemp, Display, TEXT("Skill catalog version=%d entries=%d"), SkillCatalog.Version, SkillCatalog.Entries.Num());
    }
    const FString WallError = GH::Building::LoadWallCatalog(WallCatalog, GetWorld());
    if (!WallError.IsEmpty())
    {
        UE_LOG(LogTemp, Error, TEXT("墙体目录加载失败 %s"), *WallError);
    }
    else
    {
        UE_LOG(LogTemp, Display, TEXT("Wall catalog version=%d entries=%d"), WallCatalog.Version, WallCatalog.Entries.Num());
    }
    const FString CatalogError = GH::Journey::LoadCatalog(JourneyCatalog);
    if (!CatalogError.IsEmpty())
    {
        UE_LOG(LogTemp, Error, TEXT("营地目录加载失败 %s"), *CatalogError);
    }
    else
    {
        JourneyCatalog.CaptureValues(GetWorld());
        UE_LOG(LogTemp, Display, TEXT("Journey catalog version=%d entries=%d"), JourneyCatalog.Version, JourneyCatalog.Entries.Num());
    }
    const auto* Galaxy = GetWorld()->GetSubsystem<UGHGalaxySubsystem>();
    const auto* Map = Galaxy ? Galaxy->GetPublicMap() : nullptr;
    CloseHome();
    HomePieces.Reset();
    BlockDamage.Reset();
    Buildings.Reset();
    for (auto& Delta : BuildHistory) Delta.Reset();
    BuildRevision = TerrainRevision = 0;
    Chart = {};
    Chart.Placement = BuildSettings;
    if (FMath::IsFinite(BlastRadiusCm) && BlastRadiusCm > 0) Chart.BlastRadius = BlastRadiusCm;
    const auto* Tuning = GetWorld()->GetSubsystem<UGHDebugTuning>();
    if (Tuning)
    {
        Chart.Placement.LiftStepCm = Tuning->Configured(EGHParam::LiftStep, Chart.Placement.LiftStepCm);
        Chart.Placement.MaxLiftSteps = Tuning->Configured(EGHParam::MaxLift, Chart.Placement.MaxLiftSteps);
        Chart.Placement.FreeDepthCm = Tuning->Configured(EGHParam::FreeDepth, Chart.Placement.FreeDepthCm);
        Chart.Placement.SnapDepthCm = Tuning->Configured(EGHParam::SnapDepth, Chart.Placement.SnapDepthCm);
        Chart.Placement.MinGroundDot = Tuning->Configured(EGHParam::MinDot, Chart.Placement.MinGroundDot);
        Chart.Placement.ContactSkinCm = Tuning->Configured(EGHParam::Skin, Chart.Placement.ContactSkinCm);
        Chart.Placement.DecorInsetCm = Tuning->Configured(EGHParam::Inset, Chart.Placement.DecorInsetCm);
        Chart.Placement.SnapEnterCm = Tuning->Configured(EGHParam::SnapEnter, Chart.Placement.SnapEnterCm);
        Chart.Placement.SnapExitCm = Tuning->Configured(EGHParam::SnapExit, Chart.Placement.SnapExitCm);
        Chart.BlastRadius = Tuning->Configured(EGHParam::BlastRadius, Chart.BlastRadius);
    }
    Chart.Placement.Normalize();
    HomeError = FText::GetEmpty();
    LocalHome.Reset();
    HomeTerrain.Reset();
    if (!Map || !WallError.IsEmpty())
    {
        Chart.bFailed = true;
        return;
    }

    Chart.Seed = Map->Seed;
    const auto ToString = [](std::string_view Value)
    {
        if (Value.empty()) return FString();
        const FUTF8ToTCHAR Converted(Value.data(), static_cast<int32>(Value.size()));
        return FString(Converted.Length(), Converted.Get());
    };
    TMap<FString, int32> Indices;
    for (const auto& Source : Map->Planets)
    {
        if (Source.Kind == GH::Galaxy::EKind::Home)
        {
            continue;
        }
        FGHChartPlanet& Planet = Chart.Planets.AddDefaulted_GetRef();
        Planet.Id = UTF8_TO_TCHAR(Source.Id.c_str());
        Planet.Name = ToString(Source.Name);
        Planet.Arm = ToString(Source.Arm);
        Planet.Resources = ToString(Source.Resources);
        Planet.DiameterM = Source.DiameterM;
        Planet.Position = FVector2f(Source.X, Source.Y) / float(GH::Galaxy::DiskRadius);
        Indices.Add(Planet.Id, Chart.Planets.Num() - 1);
    }
    for (const auto& Link : Map->Routes)
    {
        if (Link.Access == GH::Galaxy::EAccess::Authorized)
        {
            continue;
        }
        auto& Destination = Chart.Planets[Indices.FindChecked(UTF8_TO_TCHAR(Link.To.c_str()))];
        Destination.Previous = Indices.FindChecked(UTF8_TO_TCHAR(Link.From.c_str()));
        Destination.bFree = Link.Access == GH::Galaxy::EAccess::Free;
    }
    auto LocalMap = *Map;
    if (!GH::Galaxy::TryAddHome(LocalMap, 1))
    {
        Chart.bFailed = true;
        return;
    }
    const auto& Home = LocalMap.Planets.back();
    Chart.Home.Id = UTF8_TO_TCHAR(Home.Id.c_str());
    Chart.Home.Name = TEXT("共享星球");
    Chart.Home.Position = FVector2f(Home.X, Home.Y) / float(GH::Galaxy::DiskRadius);
    Chart.Home.DiameterM = GH::Defaults::NewDiameter;
    Chart.Home.Previous = Indices.FindChecked(TEXT("C"));
    Chart.TerrainSeed = Home.TerrainSeed;
    if (Tuning)
    {
        Chart.TerrainSeed = Tuning->Configured(EGHParam::NewSeed, Chart.TerrainSeed);
        Chart.Home.DiameterM = Tuning->Configured(EGHParam::NewDiameter, Chart.Home.DiameterM);
    }
    // 显式指定的测试世界优先。热改候选值不能触碰当前世界。
    if (GH::Debug::Enabled())
    {
        uint32 Seed;
        int32 Diameter;
        if (FParse::Value(FCommandLine::Get(), TEXT("GHDebugTerrainSeed="), Seed))
            Chart.TerrainSeed = Seed;
        if (FParse::Value(FCommandLine::Get(), TEXT("GHDebugDiameter="), Diameter) && Diameter >= 180 && Diameter <= 240)
            Chart.Home.DiameterM = Diameter;
    }
    Chart.WallMaterialHash = WallCatalog.MaterialHash;
    Chart.GeneratorVersion = GH::Planet::FHomeTerrain::GeneratorVersion;
    OnRep_Chart();
    ForceNetUpdate();
}

void AGHGalaxyGameState::OnRep_GameplayRules()
{
    // 初始星图和参数可按任意顺序到达。后续变更只刷新参数，不能重建地形。
    if (!HomeTerrain.IsValid())
    {
        OnRep_Chart();
        return;
    }
    if (!GetWorld()->GetSubsystem<UGHDebugTuning>()->Receive(GameplayRules))
    {
        HomeError = NSLOCTEXT("GHPlanet", "RulesMismatch", "玩法参数版本不兼容，请更新客户端。");
        UE_LOG(LogTemp, Error, TEXT("%s"), *HomeError.ToString());
    }
}

void AGHGalaxyGameState::OnRep_Chart()
{
    if (HomeTerrain.IsValid() || Chart.bFailed || Chart.Planets.IsEmpty()) return;
    if (!HasAuthority())
    {
        if (GameplayRules.Values.IsEmpty()) return;
        auto* Store = GetWorld()->GetSubsystem<UGHDebugTuning>();
        if (!Store || !Store->Receive(GameplayRules))
        {
            HomeError = NSLOCTEXT("GHPlanet", "RulesMismatch", "玩法参数版本不兼容，请更新客户端。");
            UE_LOG(LogTemp, Error, TEXT("%s"), *HomeError.ToString());
            return;
        }
    }
    if (Chart.GeneratorVersion != GH::Planet::FHomeTerrain::GeneratorVersion ||
        Chart.Home.DiameterM <= 0 || Chart.Home.Id.IsEmpty())
    {
        HomeError = NSLOCTEXT("GHPlanet", "Version", "星球生成参数不兼容，请更新客户端。");
        return;
    }
    // 开场先比对物理规则，防止客户端用另一套耐久上限反复拒绝建筑快照。
    if (!GH::Building::WallMaterialsMatch(Chart.WallMaterialHash))
    {
        HomeError = NSLOCTEXT("GHBuilding", "WallMaterialsMismatch", "墙材配置与服务器不一致，请同步 WallMaterials 数据表并重启。");
        UE_LOG(LogTemp, Error, TEXT("%s"), *HomeError.ToString());
        return;
    }
#if WITH_DEV_AUTOMATION_TESTS
    if (FParse::Param(FCommandLine::Get(), TEXT("GHTraceBuildSync")))
    {
        const auto& T = Chart.Placement;
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven placement tuning lift=%d max=%d depth=%.2f,%.2f slope=%.3f skin=%.2f inset=%.2f snap=%.2f,%.2f"),
            T.LiftStepCm, T.MaxLiftSteps, T.FreeDepthCm, T.SnapDepthCm, T.MinGroundDot, T.ContactSkinCm,
            T.DecorInsetCm, T.SnapEnterCm, T.SnapExitCm);
    }
#endif
    // 正常开局与 F10 均使用本世界实际发布的星球和施工参数。
    if (auto* Store = GetWorld()->GetSubsystem<UGHDebugTuning>())
    {
        Store->SetBaseline(EGHParam::LiftStep, Chart.Placement.LiftStepCm);
        Store->SetBaseline(EGHParam::MaxLift, Chart.Placement.MaxLiftSteps);
        Store->SetBaseline(EGHParam::FreeDepth, Chart.Placement.FreeDepthCm);
        Store->SetBaseline(EGHParam::SnapDepth, Chart.Placement.SnapDepthCm);
        Store->SetBaseline(EGHParam::MinDot, Chart.Placement.MinGroundDot);
        Store->SetBaseline(EGHParam::Skin, Chart.Placement.ContactSkinCm);
        Store->SetBaseline(EGHParam::Inset, Chart.Placement.DecorInsetCm);
        Store->SetBaseline(EGHParam::SnapEnter, Chart.Placement.SnapEnterCm);
        Store->SetBaseline(EGHParam::SnapExit, Chart.Placement.SnapExitCm);
        Store->SetBaseline(EGHParam::BlastRadius, Chart.BlastRadius);
        Store->SetBaseline(EGHParam::NewSeed, Chart.TerrainSeed);
        Store->SetBaseline(EGHParam::NewDiameter, Chart.Home.DiameterM);
        if (HasAuthority())
        {
            BlastSpeed = Store->Configured(EGHParam::BlastSpeed, BlastSpeed);
            Store->SetBaseline(EGHParam::BlastSpeed, BlastSpeed);
            ImpactSpeed = Store->Configured(EGHParam::ImpactSpeed, ImpactSpeed);
            Store->SetBaseline(EGHParam::ImpactSpeed, ImpactSpeed);
            WinchSpeed = Store->Configured(EGHParam::WinchSpeed, WinchSpeed);
            Store->SetBaseline(EGHParam::WinchSpeed, WinchSpeed);
            WinchMaxForce = Store->Configured(EGHParam::WinchMaxForce, WinchMaxForce);
            Store->SetBaseline(EGHParam::WinchMaxForce, WinchMaxForce);
            RockImpactSpeed = Store->Configured(EGHParam::RockImpactSpeed, RockImpactSpeed);
            Store->SetBaseline(EGHParam::RockImpactSpeed, RockImpactSpeed);
            FoundationImpactSpeed = Store->Configured(EGHParam::FoundationImpactSpeed, FoundationImpactSpeed);
            Store->SetBaseline(EGHParam::FoundationImpactSpeed, FoundationImpactSpeed);
            MaxImpulseSpeed = Store->Configured(EGHParam::MaxImpulseSpeed, MaxImpulseSpeed);
            Store->SetBaseline(EGHParam::MaxImpulseSpeed, MaxImpulseSpeed);
            ImpactTargetsPerStep = Store->Configured(EGHParam::ImpactTargetsPerStep, ImpactTargetsPerStep);
            Store->SetBaseline(EGHParam::ImpactTargetsPerStep, ImpactTargetsPerStep);
            GameplayRules = Store->Snapshot(0);
            // 权威物理在后续仿真步直接使用配置字段，避免在每次物理接触时查表。
            Store->Changed.AddWeakLambda(this, [this, Store](EGHParam Id)
            {
                // 整批修改已提交，按领域版本只刷新一次。UE 对复制属性发送变化部分。
                if (!GH::Debug::Def(Id).Local() && GameplayRules.Revisions[uint16(Id)] != Store->Revision(Id))
                {
                    GameplayRules = Store->Snapshot(0);
                    ForceNetUpdate();
                }
                if (QuestCatalog.Version && (Id == EGHParam::QuestTarget || Id == EGHParam::QuestReward ||
                    Id == EGHParam::TrainHealth || Id == EGHParam::CounterPower || Id == EGHParam::TrainDown ||
                    Id == EGHParam::WildHealth || Id == EGHParam::WildPower || Id == EGHParam::WildDown ||
                    Id == EGHParam::LootOne || Id == EGHParam::LootTwo || Id == EGHParam::LootThree) &&
                    QuestCatalog.CaptureValues(GetWorld()))
                {
                    ForceNetUpdate();
                }
                if (SkillCatalog.Version && (Id == EGHParam::LearnPrice || Id == EGHParam::DashCost ||
                    Id == EGHParam::DashCooldownMs || Id == EGHParam::DashDurationMs || Id == EGHParam::DashSpeed) &&
                    SkillCatalog.CaptureValues(GetWorld()))
                {
                    ForceNetUpdate();
                }
                if (WallCatalog.Version && Id == EGHParam::StoneWallCost && WallCatalog.CaptureValues(GetWorld()))
                    ForceNetUpdate();
                if (JourneyCatalog.Version && (JourneyCatalog.TradeRevision != Store->Revision(EGHParam::BuyMetalPrice) ||
                    JourneyCatalog.RecipeRevision != Store->Revision(EGHParam::OrderWood)))
                {
                    JourneyCatalog.CaptureValues(GetWorld());
                    ForceNetUpdate();
                }
                switch (Id)
                {
                case EGHParam::BlastSpeed: BlastSpeed = Store->Get(Id); break;
                case EGHParam::ImpactSpeed: ImpactSpeed = Store->Get(Id); break;
                case EGHParam::WinchSpeed: WinchSpeed = Store->Get(Id); break;
                case EGHParam::WinchMaxForce: WinchMaxForce = Store->Get(Id); break;
                case EGHParam::RockImpactSpeed: RockImpactSpeed = Store->Get(Id); break;
                case EGHParam::FoundationImpactSpeed: FoundationImpactSpeed = Store->Get(Id); break;
                case EGHParam::MaxImpulseSpeed: MaxImpulseSpeed = Store->Get(Id); break;
                case EGHParam::ImpactTargetsPerStep: ImpactTargetsPerStep = int32(Store->Get(Id)); break;
                default: break;
                }
            });
        }
    }
    LocalHome = Chart.Home;
    LocalHome->HomeSeed = Chart.TerrainSeed;
    HomeTerrain = MakeShared<GH::Planet::FHomeTerrain>(Chart.TerrainSeed, Chart.Home.DiameterM);
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven planet id=%s version=%d seed=%u diameter=%d"),
        *Chart.Home.Id, Chart.GeneratorVersion, Chart.TerrainSeed, Chart.Home.DiameterM);
    if (GetNetMode() == NM_Client)
    {
        BuildRevision = INDEX_NONE;
        OpenHome();
    }
}

AGHHomeScene* AGHGalaxyGameState::GetHomeScene() const
{
    return HomeScene.Get();
}

AGHHomeScene* AGHGalaxyGameState::OpenHome()
{
    if (!HomeTerrain) return nullptr;
    if (HomeScene.IsValid()) return HomeScene.Get();
    FActorSpawnParameters Spawn;
    Spawn.ObjectFlags |= RF_Transient;
    HomeScene = GetWorld()->SpawnActor<AGHHomeScene>(Spawn);
    if (HomeScene.IsValid()) HomeScene->Start(*this);
    return HomeScene.Get();
}

void AGHGalaxyGameState::CloseHome()
{
    if (!HasAuthority() || !HomeScene.IsValid()) return;
    // 场景只在空服时卸载。已有玩家或仍在分页的连接继续使用当前碰撞和同步游标。
    for (auto It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
        if (auto* Player = It->Get(); Player && Player->GetNetConnection()) return;
    if (HomeScene->IsReady())
    {
        for (auto& Part : HomePieces)
        {
            if (Part.bRemoved || !Part.GroupId || Part.Id != Part.GroupId) continue;
            auto* Group = HomeScene->FindDebris(Part.GroupId);
            if (!Group || !Group->IsActiveGroup()) continue;
            auto* Body = CastChecked<UPrimitiveComponent>(Group->GetRootComponent());
            Part.Motion = MakeShared<GH::Building::FMotion>();
            Part.Motion->Pose = Group->GetActorTransform();
            Part.Motion->Velocity = Body->GetPhysicsLinearVelocity();
            Part.Motion->Spin = Body->GetPhysicsAngularVelocityInRadians();
            Part.Motion->bSleeping = !Body->IsAnyRigidBodyAwake();
        }
    }
    HomeScene->Destroy();
    HomeScene.Reset();
}
