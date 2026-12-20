#include "Planet/GHPlanetCharacter.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "BuildingNetworkChecks.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHHomeScene.h"
#include "Tests/AutomationCommon.h"

namespace GH::Building::CollapseTest
{
    using namespace NetworkChecks;

    bool Dig(AGHPlanetCharacter& Player, const FTransform& Floor)
    {
        const auto* Bag = Player.GetController()->FindComponentByClass<UGHInventoryComponent>();
        if (!Bag || !Bag->GetSnapshot().Revision) return false;
        // 2.5 米球刷从前沿外侧切掉整排三个支点。柱和墙使重心偏向被挖掉的一侧。
        const FVector Eye = Floor.TransformPosition(FVector(-235, 0, 130));
        const FVector Aim = -Floor.GetUnitAxis(EAxis::Z);
        FHitResult Hit;
        if (Player.TraceBrush(Planet::FTerrainBrush(Planet::ETool::Dig,5), Eye, Aim, Hit) != Planet::EBrushResult::Ready) return false;
        Player.Equip(EGHHeldItem::Drill);
        Player.ServerEditTerrain(uint8(Planet::ETool::Dig), Eye, Aim, Hit.ImpactPoint, Bag->GetSnapshot().Revision, 5);
        return true;
    }

    struct FRun
    {
        double Started = FPlatformTime::Seconds();
        double Next = 0, Done = 0, Released = 0;
        double Movement = 0;
        int32 Pending = 0, ExpectedRevision = 0, ExpectedId = 0;
        EPlacement Expected = EPlacement::Ready;
        FGHBuildRequest Request;
        bool bReplay = false, bDug = false, bObserved = false, bProbed = false;
    };

    bool Start(FAutomationTestBase& Test, bool bDig)
    {
        const auto Run = MakeShared<FRun>();
        ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([&Test, Run, bDig]
        {
            const double Now = FPlatformTime::Seconds();
            if (Run->Done) return Now - Run->Done > 2;
            if (Now < Run->Next) return false;
            auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
            const int32 Rev = State ? State->GetBuildRevision() : -1;
            const auto Fail = [&](const TCHAR* Reason)
            {
                Test.AddError(FString::Printf(TEXT("%s，挖掘=%d 版本=%d 操作=%d 位移=%.1f"), Reason,
                    int32(bDig), Rev, Run->Pending, Run->Movement));
                return true;
            };
            if (Now - Run->Started > 60) return Fail(TEXT("联机拆除或地基失稳超时"));
            auto* PC = World ? World->GetFirstPlayerController() : nullptr;
            auto* Local = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
            if (!Local || !Local->GetPlayerState() || World->GetNetMode() != NM_Client || !State ||
                !State->GetHomeScene() || !State->GetHomeScene()->IsReady() ||
                !Local->GetCharacterMovement()->IsMovingOnGround()) return false;
            AGHPlanetCharacter* Other = nullptr;
            for (auto* P : TActorRange<AGHPlanetCharacter>(World))
                if (P->GetLocalRole() == ROLE_SimulatedProxy) Other = P;
            if (!Other || !Other->GetPlayerState()) return false;
            const int32 Id = Local->GetPlayerState()->GetPlayerId();
            const bool bA = Id < Other->GetPlayerState()->GetPlayerId();
            const auto& Parts = State->GetHomePieces();
            if (Run->Pending)
            {
                const auto& Reply = Local->GetBuildReply();
                if (Reply.Operation != Run->Pending || (Run->bReplay && !Reply.bReplay)) return false;
                if (Reply.Action != Run->Request.Action || Reply.Result != Run->Expected || Reply.Revision != Run->ExpectedRevision ||
                    Reply.bReplay != Run->bReplay || (Run->ExpectedId && Reply.PieceId != Run->ExpectedId))
                    return Fail(TEXT("服务端回执结果、操作版本或目标编号错误"));
                if (Reply.Result == EPlacement::Occupied)
                    UE_LOG(LogTemp, Display, TEXT("NetworkCollapse debris blocked player=%d revision=%d"), Id, Rev);
                // 在最后一次真实建造上检查幂等重放和旧预览，结构损失本身没有玩家回执。
                if (!bDig && !bA && Reply.Revision == 8 && Reply.Result == EPlacement::Ready)
                {
                    if (!Run->bReplay)
                    {
                        Run->bReplay = true;
                        Local->ServerBuild(Run->Request, Run->Pending);
                        return false;
                    }
                    // 原操作重试返回旧回执。相同的旧瞄准换新操作号必须被拒绝。
                    Run->bReplay = false;
                    Run->Expected = EPlacement::Stale;
                    Run->ExpectedId = 0;
                    Run->Pending = Local->SubmitBuild(Run->Request);
                    return Run->Pending ? false : Fail(TEXT("旧预览未能发送"));
                }
                Run->Pending = 0;
                Run->Next = Now + .12;
                return false;
            }
            if (Rev < Run->ExpectedRevision) return false;
            const auto Send = [&](int32 ExpectedId = 0, EPlacement Expected = EPlacement::Ready)
            {
                Run->Pending = Local->SubmitBuild(Run->Request);
                Run->ExpectedId = ExpectedId;
                Run->ExpectedRevision = Rev + (Expected == EPlacement::Ready);
                Run->Expected = Expected;
                return Run->Pending ? false : Fail(TEXT("未能发送建造或拆除意图"));
            };
            FPiece Plan;
            if (!Rev)
            {
                if (!bA) return false;
                if (!FindSite(*Local, Other, bDig, Run->Request)) return Fail(TEXT("找不到测试场地"));
                return Send();
            }
            if (Parts.IsEmpty()) return Fail(TEXT("缺少地基记录"));
            const auto& Base = Parts[0];
            const auto Place = [&](EPart Kind, int32 Turns)
            {
                const FVector Eye = Base.Floor.TransformPosition(FVector(60, 30, 195));
                const FVector Aim = -Base.Floor.GetUnitAxis(EAxis::Z);
                return Local->PreviewBuild(Eye, Aim, Kind, Turns, Plan, Run->Request);
            };
            AGHBuildingDebris* Group = nullptr;
            for (auto* Actor : TActorRange<AGHBuildingDebris>(World))
            {
                if (!Actor->IsActiveGroup()) continue;
                if (Group) return Fail(TEXT("同次失稳重复创建残件组"));
                Group = Actor;
            }
            // 甲乙交替提交，后一笔只能在收到前一笔确认后的场景上生成。
            if (Rev < 4 || Rev == 6 || Rev == 7)
            {
                if (bA != (Rev % 2 == 0)) return false;
                if (Rev >= 6 && (Group || !StaticScene(*State, Rev - 4))) return false;
                EPart Kind = EPart::Post;
                if (Rev == 1 && bDig) Kind = EPart::Foundation;
                if (Rev == 3 || Rev == 7) Kind = bDig ? EPart::Wall : EPart::Roof;
                const int32 Turns = Rev == 2 || Rev == 6 || Kind == EPart::Wall ? 2 : 0;
                if (Place(Kind, Turns) != EPlacement::Ready || Plan.Slot != Turns)
                    return Fail(TEXT("搭建或清场后的原位预览失败"));
                return Send();
            }
            if (Parts.Num() < 4) return Fail(TEXT("初始构件不足四件"));
            const auto& Target = Parts[2];
            const auto& Upper = Parts[3];
            if (Rev == 4)
            {
                if (!bA || Run->bDug) return false;
                if (!StaticScene(*State, 4) || Target.Kind != EPart::Post || Target.Slot != 2)
                    return Fail(TEXT("初始静态构件不完整"));
                if (bDig)
                {
                    Run->bDug = Dig(*Local, Base.Floor);
                    return Run->bDug ? false : Fail(TEXT("未能瞄准地基前方的裸露地表"));
                }
                const FVector Eye = Local->GetActorLocation() + Local->GetActorUpVector() * 50;
                if (Local->PreviewDismantle(Eye, (Target.Pose().GetLocation() - Eye).GetSafeNormal(),
                    Plan, Run->Request) != EPlacement::Ready || Run->Request.TargetId != Target.Id)
                    return Fail(TEXT("未命中待拆立柱"));
                Run->ExpectedRevision = 5;
                return SignalLoss(Run->Request) ? false : Fail(TEXT("未触发立柱损失"));
            }
            if (Rev == 5)
            {
                if (!Group || (bDig && State->GetTerrainRevision() != 1)) return false;
                if (!Run->Released) Run->Released = Now;
                const int32 GroupId = bDig ? Base.Id : Upper.Id;
                if (Parts.Num() != 4 || Group->GetGroupId() != GroupId || !Parts[1].Fixed() ||
                    Upper.GroupId != GroupId || !StaticScene(*State, bDig ? 1 : 2))
                    return Fail(TEXT("静态成员与残件移交不一致"));
                if (!Shape(*Group, Parts, bDig ? 3 : 1, Run->Movement)) return false;
                // 同时检查客户端模拟结果和服务端持续发送的刚体位置，避免两端各自下落也能通过。
                const auto& Motion = Group->GetReplicatedMovement();
                const auto& Origin = bDig ? Base : Upper;
                const double ReplicatedDistance = FVector::Dist(Motion.Location, Origin.Pose().GetLocation());
                if (!Motion.bRepPhysics || ReplicatedDistance < 5. || Run->Movement < 8.) return false;
                if (bDig)
                {
                    const auto& Neighbor = Parts[1];
                    if (Target.GroupId != GroupId || Neighbor.FloorId != Neighbor.Id || Neighbor.Contacts != 0x1ff ||
                        !Neighbor.Floor.GetLocation().Equals(Base.Floor.TransformPosition(FVector(400, 0, 0)), .01))
                        return Fail(TEXT("地基组拆散或误伤相邻独立地基"));
                    if (Now - Run->Released < 1.) return false;
                    UE_LOG(LogTemp, Display, TEXT("NetworkFooting OK player=%d revision=%d group=%d members=3 neighbor=%d movement=%.1f server=%.1f"),
                        Id, Rev, GroupId, Neighbor.Id, Run->Movement, ReplicatedDistance);
                    Run->Done = Now;
                    return false;
                }
                if (!Target.bRemoved || !Base.Fixed() || Upper.Kind != EPart::Roof)
                    return Fail(TEXT("拆柱未单独释放屋顶"));
                if (!Run->bObserved)
                {
                    UE_LOG(LogTemp, Display, TEXT("NetworkCollapse released player=%d group=%d roof=%d movement=%.1f server=%.1f"),
                        Id, GroupId, Upper.Id, Run->Movement, ReplicatedDistance);
                    Run->bObserved = true;
                }
                if (bA) return false;
                // 下落中的屋顶已进入刚拆出的柱位。此时尚可瞄准地板，在原槽位提交真实请求。
                if (!Run->bProbed)
                {
                    if (Place(EPart::Post, 2) == EPlacement::Occupied && Plan.Slot == Target.Slot)
                    {
                        Run->bProbed = true;
                        return Send(0, EPlacement::Occupied);
                    }
                    if (Now - Run->Released > 2.) return Fail(TEXT("未验证残件阻挡原址重建"));
                    return false;
                }
                if (Now - Run->Released < 2.5) return false;
                if (AimRoof(*Local, *Group, Run->Request))
                {
                    Run->ExpectedRevision = 6;
                    return SignalLoss(Run->Request) ? false : Fail(TEXT("未触发屋顶残件清理"));
                }
                return false;
            }
            if (Rev != 8 || Parts.Num() != 6 || !Run->bObserved || Group || !StaticScene(*State, 4) ||
                !Target.bRemoved || !Upper.bRemoved || Parts[4].Id <= Upper.Id || Parts[5].Id <= Parts[4].Id ||
                !Parts[4].Pose().Equals(Target.Pose(), .01) || !Parts[5].Pose().Equals(Upper.Pose(), .01))
                return Fail(TEXT("未完整清理或未在原址分配新编号"));
            UE_LOG(LogTemp, Display, TEXT("NetworkCollapse rebuilt OK player=%d revision=%d post=%d roof=%d static=4 groups=0"),
                Id, Rev, Parts[4].Id, Parts[5].Id);
            Run->Done = Now;
            return false;
        }));
        return true;
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHCollapseTest, "GalaxyHaven.Network.Collapse",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHFootingTest, "GalaxyHaven.Network.Footing",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHCollapseTest::RunTest(const FString&) { return GH::Building::CollapseTest::Start(*this, false); }
bool FGHFootingTest::RunTest(const FString&) { return GH::Building::CollapseTest::Start(*this, true); }
#endif
