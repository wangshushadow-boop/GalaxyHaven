#include "Planet/GHPlanetCharacter.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBuildingSync.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Players/GHCharacterRecord.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Tests/GHPlanetChecks.h"
#include "Planet/GHHomeScene.h"
#include "Tests/AutomationCommon.h"

namespace GH::Planet::ResourceTest
{
    // 在三端从初始树表选出同一个目标。重连时仍查原编号，不能跳过已经移除的树。
    const FTree* Target(const FHomeTerrain& Field, int32 PreloadM)
    {
        FVector Center = Field.Landmarks().Plateau;
        for (const auto& Route : Field.Routes())
            if (Route.Kind == EResourceRoute::Wood) Center = Route.PointsM.Last();
        const FTree* Best = nullptr;
        for (const auto& Tree : Field.Trees())
        {
            // 空服重连从台地订阅。预留出生偏移与笔刷邻域，不依赖全星同步。
            if (FVector::Dist(Tree.RootM, Field.Landmarks().Plateau) + 12. > PreloadM) continue;
            if (!Best || FVector::DistSquared(Tree.RootM, Center) < FVector::DistSquared(Best->RootM, Center))
                Best = &Tree;
        }
        return Best;
    }

    bool Landed(const AGHPlanetCharacter& Pawn)
    {
        const auto* Player = Pawn.GetPlayerState();
        const auto* Movement = Pawn.GetCharacterMovement();
        if (!Pawn.GetController() || !Player || Player->GetPlayerId() < 0 || !Movement->IsMovingOnGround()) return false;
        // 静态地表不绑定移动平台。直接复测脚下支撑，排除刚生成时悬空的初始姿态。
        FFindFloorResult Floor;
        Movement->FindFloor(Pawn.GetActorLocation(), Floor, false);
        return Floor.IsWalkableFloor() && Floor.GetDistanceToFloor() <= 5.f;
    }

    void LogLanding(const AGHGalaxyGameState& State, const AGHPlanetCharacter& Pawn)
    {
        const FVector P = Pawn.GetActorLocation();
        UE_LOG(LogTemp, Display, TEXT("ResourceLanding galaxy=%u player=%d x=%.2f y=%.2f z=%.2f controller=%s"),
            State.GetChart().Seed, Pawn.GetPlayerState()->GetPlayerId(), P.X, P.Y, P.Z, *Pawn.GetController()->GetName());
    }

    // 路线终点可能在台地加载圈外。只请求真实站位和树根射线需要的碰撞。
    bool TargetReady(AGHGalaxyGameState& State, const FTree& Tree)
    {
        const FVector Root = State.Planet().Frame().ToWorld(Tree.RootM);
        if (!State.HasAuthority())
        {
            auto* PC = State.GetWorld()->GetFirstPlayerController();
            const auto* Sync = PC ? PC->FindComponentByClass<UGHBuildingSync>() : nullptr;
            if (!Sync || !Sync->Ready() || !Sync->Covers(FBox::BuildAABB(Root, FVector(550.)))) return false;
        }
        return State.Planet().Scene()->EnsureMovement(Root, Root, 550.);
    }

    AGHGalaxyGameState* Ready(ENetMode Mode)
    {
        for (const auto& Context : GEngine->GetWorldContexts())
        {
            auto* World = Context.World();
            auto* State = World && World->GetNetMode() == Mode ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
            if (State && State->Planet().Scene() && State->Planet().Scene()->IsReady() && State->Planet().Structures().IsReady())
                return State;
        }
        return nullptr;
    }

    // 伐木后树干碰撞消失，开挖后树根下方必须能探到真实凹坑。
    bool Cleared(const AGHGalaxyGameState& State, const FTree& Tree)
    {
        const auto Field = State.Planet().Terrain();
        if (!Field->TreeRemoved(Tree.Id) || Field->GetChanges().IsEmpty()) return false;
        const FVector Root = State.Planet().Frame().ToWorld(Tree.RootM), Up = Tree.RootM.GetSafeNormal();
        FHitResult Hit;
        if (!State.GetWorld()->LineTraceSingleByChannel(Hit, Root + Up * 500., Root - Up * 400., ECC_Visibility))
            return false;
        return Hit.GetComponent() && Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface")) &&
            Up.Dot(Root - Hit.ImpactPoint) > 50.;
    }
}

// 本用例只安排起始站位，所有采集都由两个客户端按实际射线提交，专服核对两份背包合计。
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHServerResourceRace, "GalaxyHaven.Server.ResourceRace",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHServerResourceRace::RunTest(const FString&)
{
    using namespace GH::Planet;
    using namespace GH::Planet::ResourceTest;
    struct FSession
    {
        double Start = FPlatformTime::Seconds();
        int32 Wood = 0;
        bool bPlaced = false;
        TWeakObjectPtr<AGHHomeScene> PreviousScene;
    };
    const auto Run = MakeShared<FSession>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run]
    {
        if (FPlatformTime::Seconds() - Run->Start > 300.) { AddError(TEXT("等待双人采集超时")); return true; }
        auto* State = Ready(NM_DedicatedServer);
        if (!State) return false;
        if (!Run->PreviousScene.IsExplicitlyNull())
        {
            // 两端退出、旧场景销毁后，只采样新场景中重新落地的玩家。
            if (Run->PreviousScene.IsValid()) return false;
            auto* PC = State->GetWorld()->GetFirstPlayerController();
            auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
            if (!Pawn || !Landed(*Pawn)) return false;
            LogLanding(*State, *Pawn);
            return true;
        }
        const auto Field = State->Planet().Terrain();
        const auto* Tree = Target(*Field, State->Planet().Radii().PreloadM);
        if (!TestNotNull(TEXT("存在可采树"), Tree)) return true;
        TArray<AGHPlanetCharacter*> Walkers;
        int32 Wood = 0;
        for (auto* Pawn : TActorRange<AGHPlanetCharacter>(State->GetWorld()))
        {
            auto* PC = Cast<APlayerController>(Pawn->GetController());
            const auto* Bag = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
            if (!Bag || !Bag->GetSnapshot().Revision) continue;
            if (!Run->bPlaced && (!Landed(*Pawn) || Pawn->HeldItem() != EGHHeldItem::Shovel)) return false;
            Wood += Bag->GetSnapshot().Quantity(GH::Inventory::Wood);
            Walkers.Add(Pawn);
        }
        if (Walkers.Num() != 2) return false;
        if (!Run->bPlaced)
        {
            auto& Home = State->Planet();
            if (!TargetReady(*State, *Tree)) return false;
            // 试算满包拒绝，不改变随后参与竞采的玩家背包。
            auto* Bag = Walkers[0]->GetController()->FindComponentByClass<UGHInventoryComponent>();
            auto Full = Bag->GetSnapshot();
            GH::Inventory::FAmounts Gain{};
            Gain[GH::Inventory::Wood] = Full.WoodLimit - Full.Quantity(GH::Inventory::Wood);
            if (!TestTrue(TEXT("准备满包"), Full.PlanMaterials(Gain) == GH::Inventory::EChange::Success)) return true;
            Gain[GH::Inventory::Wood] = Field->TreeWood();
            auto Result = GH::Inventory::EChange::Invalid;
            if (!TestTrue(TEXT("满包不砍树、不变更修订"), !Home.ChopTree(Tree->Id, [&]
                { Result = Full.PlanMaterials(Gain); return Result == GH::Inventory::EChange::Success; }) &&
                Result == GH::Inventory::EChange::NoCapacity && !Home.Revision() && !Field->TreeRemoved(Tree->Id)))
                return true;
            // 写入时角色仍持有旧背包，候选含本次木材。模拟数据库失败，随后两人仍可竞采同一棵树。
            {
                const auto& Current = Bag->GetSnapshot();
                const int32 Revision = Current.Revision, Layout = Current.Layout.Version;
                const int32 Held = Current.Quantity(GH::Inventory::Wood);
                bool bAttempted = false;
                using FWrite = FGHCharacterRecord::FWrite;
                TGuardValue<FWrite> Reject(FGHCharacterRecord::Write, FWrite::CreateLambda(
                    [&](uint32, int32, FGHCharacterRecord Candidate)
                    {
                        bAttempted = Candidate.Bag.Revision == Revision + 1 && Current.Revision == Revision &&
                            Candidate.Bag.Quantity(GH::Inventory::Wood) == Held + Field->TreeWood();
                        return false;
                    }));
                FText Error;
                if (!TestTrue(TEXT("存档失败不砍树、不发布候选库存"), !Home.ChopTree(Tree->Id, [&]
                    { return Bag->ApplyMaterials(Gain, Revision, Error, GH::Inventory::EGrant::Gather); }) &&
                    bAttempted && !Error.IsEmpty() && Current.Revision == Revision && Current.Layout.Version == Layout &&
                    Current.Quantity(GH::Inventory::Wood) == Held && !Home.Revision() && !Field->TreeRemoved(Tree->Id)))
                    return true;
            }
            const FVector Up = Tree->RootM.GetSafeNormal();
            FVector Side, Other;
            Up.FindBestAxisVectors(Side, Other);
            for (int32 I = 0; I < 2; ++I)
            {
                auto* Pawn = Walkers[I];
                LogLanding(*State, *Pawn);
                const FVector Away = Side * (I ? -1. : 1.);
                const FVector Normal = (Tree->RootM + Away * 2.5).GetSafeNormal();
                const FVector Body = State->Planet().Frame().ToWorld(Normal * (Field->Radius() + Field->SurfaceHeight(Normal) + 1.3));
                const FRotator Facing = FRotationMatrix::MakeFromZX(Normal, -Away).Rotator();
                Pawn->GetCharacterMovement()->SetGravityDirection(-Normal);
                if (!TestTrue(TEXT("玩家到达采集点"), Pawn->TeleportTo(Body, Facing))) return true;
                Pawn->GetController()->ClientSetLocation(Pawn->GetActorLocation(), Facing);
            }
            Run->Wood = Wood;
            Run->bPlaced = true;
            UE_LOG(LogTemp, Display, TEXT("ServerResourceRace placed tree=%d"), Tree->Id);
            return false;
        }
        const int32 Rev = State->Planet().Revision();
        if (Rev < 2) return false;
        if (!TestTrue(TEXT("两次竞采只成功伐木和挖掘各一次"), Rev == 2 && Cleared(*State, *Tree) &&
            Wood - Run->Wood == Field->TreeWood())) return true;
        UE_LOG(LogTemp, Display, TEXT("ServerResourceRace OK tree=%d wood=%d rev=%d samples=%d crc=%08x"),
            Tree->Id, Wood - Run->Wood, Rev, Field->GetChanges().Num(), Checks::EditDigest(*Field));
        if (!FParse::Param(FCommandLine::Get(), TEXT("GHResourceRestore"))) return true;
        Run->PreviousScene = State->Planet().Scene();
        Run->Start = FPlatformTime::Seconds();
        return false;
    }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHClientResourceRace, "GalaxyHaven.Network.ResourceRace",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FGHClientResourceRace::RunTest(const FString&)
{
    using namespace GH::Planet;
    using namespace GH::Planet::ResourceTest;
    using GH::Pack::EEntry;
    enum class EStage { Land, Equip, Preview, Armed, Submitted };
    struct FSession
    {
        double Start = FPlatformTime::Seconds(), Next = 0.;
        EStage Stage = EStage::Land;
        int32 Wood = 0, Soil = 0, Round = 0, Operation = 0;
        FGHTerrainRequest Request;
    };
    const auto Run = MakeShared<FSession>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run]
    {
        const double Now = FPlatformTime::Seconds();
        auto* State = Ready(NM_Client);
        const int32 Rev = State ? State->Planet().Revision() : INDEX_NONE;
        const auto Fail = [&](const TCHAR* Reason)
        {
            AddError(FString::Printf(TEXT("NetworkResourceRace %s 轮次=%d 阶段=%d 修订=%d"),
                Reason, Run->Round, int32(Run->Stage), Rev));
            return true;
        };
        if (Now - Run->Start > 300.) return Fail(TEXT("超时"));
        if (!State || Now < Run->Next) return false;
        if (Rev > 2) return Fail(TEXT("重复结算"));
        auto* World = State->GetWorld();
        auto* PC = World->GetFirstPlayerController();
        auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
        const auto* Bag = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
        if (!Pawn || !Bag || !Bag->GetSnapshot().Revision || !Pawn->GetCharacterMovement()->IsMovingOnGround())
            return false;
        const auto& Stock = Bag->GetSnapshot();
        if (Run->Stage == EStage::Land)
        {
            if (!Landed(*Pawn)) return false;
            if (Rev || Stock.bFreeTerrain) return Fail(TEXT("需要普通空服"));
            // 专服收到两把铲子的换装后才会传送。采样必须先于发出这条可靠请求。
            if (Pawn->HeldItem() == EGHHeldItem::Shovel) return Fail(TEXT("采样前已持铲"));
            LogLanding(*State, *Pawn);
            Run->Stage = EStage::Equip;
        }
        if (Run->Stage == EStage::Equip)
        {
            Pawn->Hands().EquipEntry(EEntry::Fill);
            if (Pawn->HeldItem() != EGHHeldItem::Shovel) return false;
            Run->Wood = Stock.Quantity(GH::Inventory::Wood);
            Run->Soil = Stock.Quantity(GH::Inventory::Soil);
            Run->Stage = EStage::Preview;
            return false;
        }

        const auto Field = State->Planet().Terrain();
        const auto* Tree = Target(*Field, State->Planet().Radii().PreloadM);
        if (!Tree) return Fail(TEXT("缺失目标树"));
        const bool bTree = !Run->Round;
        if (Run->Stage == EStage::Preview)
        {
            const FVector Root = State->Planet().Frame().ToWorld(Tree->RootM), Up = Tree->RootM.GetSafeNormal();
            if (FVector::Dist(Pawn->GetActorLocation(), Root) > 500.) return false;
            if (!TargetReady(*State, *Tree)) return false;
            const FVector Eye = bTree ? Pawn->GetActorLocation() + Up * 50. : Root + Up * 220.;
            const FVector Aim = bTree ? (Root + Up * 130. - Eye).GetSafeNormal() : -Up;
            FTerrainBrush Brush(ETool::Dig);
            Brush.Tune(World);
            FHitResult Hit;
            if (Pawn->TerrainTool()->TraceBrush(Brush, Eye, Aim, Hit) != GH::Interaction::ESiteResult::Ready ||
                (bTree ? State->Planet().Scene()->TreeId(Hit.GetComponent()) != Tree->Id :
                    !Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface"))))
                return Fail(TEXT("未命中预期的树干或树下地表"));
            Run->Request = FGHTerrainRequest(*State, Brush, Eye, Aim, Hit.ImpactPoint);
            Run->Request.InventoryRevision = Stock.Revision;
            if (bTree) Run->Request.TreeId = Tree->Id;
            if (Rev != Run->Round) return Fail(TEXT("两人未能在同一修订下完成瞄准"));
            Run->Stage = EStage::Armed;
        }

        if (Run->Stage == EStage::Armed)
        {
            // 换装复制充当双端屏障。对方先提交时仍用缓存的旧瞄准，不能重新读取现场版本。
            Pawn->Hands().EquipEntry(bTree ? EEntry::Tunnel : EEntry::Fill);
            const auto Signal = bTree ? EGHHeldItem::Drill : EGHHeldItem::Shovel;
            if (Pawn->HeldItem() != Signal) return false;
            bool bPeerReady = false;
            for (auto* Peer : TActorRange<AGHPlanetCharacter>(World))
                if (Peer->GetLocalRole() == ROLE_SimulatedProxy && Peer->HeldItem() == Signal) bPeerReady = true;
            if (!bPeerReady && Rev == Run->Round) return false;
            if (!bTree) Pawn->Hands().EquipEntry(EEntry::Tunnel);
            if (Pawn->HeldItem() != EGHHeldItem::Drill) return Fail(TEXT("钻机未就绪"));
            Run->Operation = Pawn->TerrainTool()->SubmitTerrain(Run->Request);
            if (!Run->Operation) return Fail(TEXT("未发出施工意图"));
            Run->Stage = EStage::Submitted;
            return false;
        }

        const auto& Reply = Pawn->TerrainTool()->GetTerrainReply();
        if (Reply.Operation != Run->Operation || Rev == Run->Round) return false;
        const bool bWon = Reply.bSuccess;
        const int32 Delta = Stock.Revision - Run->Request.InventoryRevision;
        if (Delta < int32(bWon)) return false;
        if (Delta != int32(bWon) || !Field->TreeRemoved(Tree->Id)) return Fail(TEXT("回执、库存或树号不一致"));
        const int32 Wood = Stock.Quantity(GH::Inventory::Wood) - Run->Wood;
        UE_LOG(LogTemp, Display, TEXT("NetworkResourceRace result round=%d won=%d delta=%d"),
            Run->Round, int32(bWon), Delta);
        if (bTree)
        {
            if (Wood != (bWon ? Field->TreeWood() : 0)) return Fail(TEXT("木材未按胜负入包"));
            ++Run->Round;
            Run->Next = Now + .5;
            Run->Stage = EStage::Preview;
            return false;
        }
        const int32 Soil = Stock.Quantity(GH::Inventory::Soil) - Run->Soil;
        if (Rev != 2 || (bWon ? Soil <= 0 : Soil != 0) || !Cleared(*State, *Tree))
            return Fail(TEXT("挖掘入包或碰撞不符"));
        UE_LOG(LogTemp, Display, TEXT("NetworkResourceRace OK tree=%d wood=%d rev=%d samples=%d crc=%08x"),
            Tree->Id, Wood, Rev, Field->GetChanges().Num(), Checks::EditDigest(*Field));
        return true;
    }));
    return true;
}

// 重连后等待台地和角色订阅范围追平，不能靠后续施工触发补发。
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHClientResourceRestore, "GalaxyHaven.Network.ResourceRestore",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FGHClientResourceRestore::RunTest(const FString&)
{
    using namespace GH::Planet;
    using namespace GH::Planet::ResourceTest;
    const double Start = FPlatformTime::Seconds();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Start]
    {
        if (FPlatformTime::Seconds() - Start > 300.) { AddError(TEXT("等待重连落地超时")); return true; }
        auto* State = Ready(NM_Client);
        auto* PC = State ? State->GetWorld()->GetFirstPlayerController() : nullptr;
        auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
        if (!Pawn || !Landed(*Pawn)) return false;
        const auto Field = State->Planet().Terrain();
        const auto* Tree = Target(*Field, State->Planet().Radii().PreloadM);
        const int32 Rev = State->Planet().Revision();
        if (Tree && !TargetReady(*State, *Tree)) return false;
        LogLanding(*State, *Pawn);
        if (TestTrue(TEXT("重连已追平树木、挖掘与地表碰撞"), Tree && Rev == 2 && Cleared(*State, *Tree)))
            UE_LOG(LogTemp, Display, TEXT("NetworkResourceRestore OK tree=%d rev=%d samples=%d crc=%08x"),
                Tree->Id, Rev, Field->GetChanges().Num(), Checks::EditDigest(*Field));
        return true;
    }));
    return true;
}
#endif
