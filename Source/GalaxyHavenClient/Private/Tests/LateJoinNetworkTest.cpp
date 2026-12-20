#include "Planet/GHPlanetCharacter.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "BuildingNetworkChecks.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"

namespace GH::Building::LateJoinTest
{
    // 检查记录和实际接头。旧柱、旧屋顶仍有历史记录，不能重新参与支撑。
    bool Matches(const AGHGalaxyGameState& State, int32 Revision)
    {
        constexpr int32 Records[] = {0, 1, 2, 3, 4, 4, 4, 5, 6};
        constexpr int32 Fixed[] = {0, 1, 2, 3, 4, 2, 2, 3, 4};
        const auto& Pieces = State.GetHomePieces();
        if (State.GetBuildRevision() != Revision || Pieces.Num() != Records[Revision] ||
            !NetworkChecks::StaticScene(State, Fixed[Revision])) return false;
        const FPiece* Base = Pieces.FindByPredicate([](const auto& P) { return P.Id == 1; });
        if (!Base || Base->Contacts != 0x1ff) return false;
        TSet<int32> Seen;
        TArray<uint64> Joints, Expected;
        for (const auto& P : Pieces)
        {
            const EPart Kind = P.Id == 1 ? EPart::Foundation : P.Id == 4 || P.Id == 6 ? EPart::Roof : EPart::Post;
            const int32 Slot = P.Id == 3 || P.Id == 5 ? 2 : 0;
            const bool bRemoved = (P.Id == 3 && Revision >= 5) || (P.Id == 4 && Revision >= 6);
            const int32 Group = P.Id == 4 && Revision == 5 ? 4 : 0;
            if (P.Id < 1 || P.Id > Pieces.Num() || Seen.Contains(P.Id) || P.FloorId != 1 ||
                P.Kind != Kind || P.Slot != Slot || !P.Floor.Equals(Base->Floor, .01) ||
                P.bRemoved != bRemoved || P.GroupId != Group || !P.BrokenSupports.IsEmpty()) return false;
            Seen.Add(P.Id);
            if (!P.Fixed()) continue;
            for (const auto& Lower : Pieces)
                if (Lower.Fixed() && Lower.Supports(P)) Joints.Add(JointId(P, Lower));
        }
        const auto Link = [&](uint64 Upper, uint64 Lower) { Expected.Add((Upper << 32) | Lower); };
        if (Revision >= 2) Link(2, 1);
        if (Revision == 3 || Revision == 4) Link(3, 1);
        if (Revision == 4) { Link(4, 2); Link(4, 3); }
        if (Revision >= 7) Link(5, 1);
        if (Revision == 8) { Link(6, 2); Link(6, 5); }
        Expected.Sort();
        Joints.Sort();
        return Joints == Expected;
    }

    TArray<uint32> Components(const AGHHomeScene& Scene)
    {
        TArray<uint32> Ids;
        for (const auto* C : Scene.GetComponents())
            if (C->IsA<UGHBuildingBox>() || C->ComponentHasTag(TEXT("HomeBuildingVisual")))
                Ids.Add(C->GetUniqueID());
        Ids.Sort();
        return Ids;
    }
}

// 空服先开甲，日志出现 NetworkLateJoin ready 后再开乙。两端执行同一条自动化命令。
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHLateJoinNetworkTest, "GalaxyHaven.Network.LateJoin",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHLateJoinNetworkTest::RunTest(const FString&)
{
    using namespace GH::Building;
    struct FRun
    {
        double Start = FPlatformTime::Seconds();
        double Next = 0, Done = 0;
        int32 Initial = INDEX_NONE, Pending = 0, ExpectedRevision = 0, ExpectedId = 0;
        FGHBuildRequest Request;
        bool bSnapshot = false, bSkipped = false, bReplayed = false;
        bool bRejectSnapshots = FParse::Param(FCommandLine::Get(), TEXT("GHRejectBuildSnapshots"));
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run]
    {
        const double Now = FPlatformTime::Seconds();
        if (Run->Done && !Run->bRejectSnapshots) return Now - Run->Done > 2;
        if (Now < Run->Next) return false;
        auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
        auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        const int32 Rev = State ? State->GetBuildRevision() : -1;
        const auto Fail = [&](const TCHAR* Reason)
        {
            AddError(FString::Printf(TEXT("%s，初始版本=%d 当前=%d 操作=%d 恢复=%d"), Reason, Run->Initial, Rev,
                Run->Pending, State ? State->GetBuildRecoveryCount() : -1));
            return true;
        };
        if (Now - Run->Start > 100) return Fail(TEXT("等待晚加入或快照恢复超时"));
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Local = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
        auto* Scene = State ? State->GetHomeScene() : nullptr;
        if (Run->bRejectSnapshots)
        {
            if (!State || !PC || World->GetNetMode() != NM_Client) return false;
            if (PC->GetPawn()) return Fail(TEXT("坏快照客户端不应落地"));
            if (State->GetHomeError().IsEmpty()) return false;
            const FText Expected = NSLOCTEXT("GHBuilding", "SyncFailed", "建筑快照连续校验失败，请重新连接服务器。");
            if (!Scene || !Scene->IsReady() || !State->GetHomeError().EqualTo(Expected) ||
                State->GetBuildRecoveryCount() != 2 || Rev != INDEX_NONE || State->IsBuildingReady() ||
                !State->GetHomePieces().IsEmpty()) return Fail(TEXT("连续坏快照未明确终止同步或副本被污染"));
            // 继续观察两秒，确认没有第三次重试或迟到的角色分配。
            if (!Run->Done) Run->Done = Now;
            if (Now - Run->Done < 2) return false;
            UE_LOG(LogTemp, Display, TEXT("NetworkLateJoin reject OK revision=-1 recoveries=2 ready=0 pawn=0"));
            return true;
        }
        if (State && !State->GetHomeError().IsEmpty()) return Fail(*State->GetHomeError().ToString());
        if (!Local || World->GetNetMode() != NM_Client || !Scene || !Scene->IsReady() || !State->IsBuildingReady() ||
            !Local->GetCharacterMovement()->IsMovingOnGround()) return false;
        if (Run->Initial == INDEX_NONE)
        {
            if (Rev == 0 && State->PlayerArray.Num() > 1) return false;
            if ((Rev != 0 && Rev != 5) || State->GetBuildRecoveryCount()) return Fail(TEXT("首批快照版本不符"));
            Run->Initial = Rev;
        }
        const bool bLate = Run->Initial == 5;
        const auto& Parts = State->GetHomePieces();
        if (Run->Pending)
        {
            const auto& Reply = Local->GetBuildReply();
            if (Reply.Operation != Run->Pending) return false;
            if (Reply.Action != Run->Request.Action || Reply.Result != EPlacement::Ready ||
                Reply.PieceId != Run->ExpectedId || Reply.Revision != Run->ExpectedRevision || Reply.bReplay)
                return Fail(TEXT("操作回执与预期不符"));
            Run->Pending = 0;
        }
        if (bLate && Run->bSnapshot && !Run->bSkipped && State->HasSkippedBuildDeltaForTest())
        {
            // 乙确认版本 6 后刻意丢弃增量，此时本地仍须是 5。
            if (Rev != 5 || !LateJoinTest::Matches(*State, 5)) return Fail(TEXT("未保留漏收前的版本"));
            UE_LOG(LogTemp, Display, TEXT("NetworkLateJoin skipped=6 local=5"));
            Run->bSkipped = true;
        }
        if (Rev < Run->ExpectedRevision) return false;
        if (Rev > 8 || Rev < 0 || (bLate && Rev == 6)) return Fail(TEXT("发生意外版本跳转"));
        const auto Send = [&](int32 ExpectedId)
        {
            Run->ExpectedRevision = Rev + 1;
            Run->ExpectedId = ExpectedId;
            Run->Pending = Local->SubmitBuild(Run->Request);
            return Run->Pending ? false : Fail(TEXT("未能发出操作意图"));
        };
        if (!Rev)
        {
            if (!NetworkChecks::FindSite(*Local, nullptr, false, Run->Request)) return Fail(TEXT("未找到初始地基位置"));
            return Send(1);
        }
        if (Rev == 5 && Run->bSnapshot) return false;
        if (!LateJoinTest::Matches(*State, Rev)) return Fail(TEXT("构件、接头、模型或碰撞未与版本一致"));
        AGHBuildingDebris* Group = nullptr;
        for (auto* Actor : TActorRange<AGHBuildingDebris>(World))
        {
            if (!Actor->IsActiveGroup()) continue;
            if (Group) return Fail(TEXT("残件出现重复实体"));
            Group = Actor;
        }
        if (Rev != 5 && Group) return Fail(TEXT("清场后仍存在动态碰撞"));
        FPiece Plan;
        if (Rev == 4)
        {
            const auto* Target = Parts.FindByPredicate([](const auto& P) { return P.Id == 3; });
            const FVector Eye = Local->GetActorLocation() + Local->GetActorUpVector() * 50;
            if (Local->PreviewDismantle(Eye, (Target->Pose().GetLocation() - Eye).GetSafeNormal(), Plan,
                Run->Request) != EPlacement::Ready || Run->Request.TargetId != 3) return Fail(TEXT("未瞄准对角柱"));
            Run->ExpectedRevision = 5;
            return NetworkChecks::SignalLoss(Run->Request) ? false : Fail(TEXT("未触发对角柱损失"));
        }
        if (Rev == 5)
        {
            double Movement = 0;
            const auto* Roof = Parts.FindByPredicate([](const auto& P) { return P.Id == 4; });
            if (!Group || Group->GetGroupId() != 4 || !NetworkChecks::Shape(*Group, Parts, 1, Movement) ||
                !Group->GetReplicatedMovement().bRepPhysics || Movement < 8 ||
                FVector::Dist(Group->GetReplicatedMovement().Location, Roof->Pose().GetLocation()) < 5) return false;
            if (!bLate)
            {
                Run->bSnapshot = true;
                UE_LOG(LogTemp, Display, TEXT("NetworkLateJoin ready revision=5 records=4 fixed=1,2 joints=2-1 group=4"));
                return false;
            }
            if (!NetworkChecks::AimRoof(*Local, *Group, Run->Request)) return false;
            UE_LOG(LogTemp, Display, TEXT("NetworkLateJoin snapshot revision=5 records=4 fixed=1,2 joints=2-1 group=4"));
            Run->bSnapshot = true;
            // 模拟版本 6 已确认后丢失，仍须由下一笔增量发现缺口。
            State->SkipNextBuildDeltaForTest(true);
            Run->ExpectedRevision = 6;
            return NetworkChecks::SignalLoss(Run->Request) ? false : Fail(TEXT("未触发残件清理"));
        }
        if (Rev == 6 && !Run->Next)
        {
            // 给乙留出确认丢弃增量的时间，再发下一笔增量触发缺口检测。
            Run->Next = Now + 1;
            return false;
        }
        if (Rev == 7)
        {
            if (!bLate) return false;
            if (!Run->bSkipped || State->GetBuildRecoveryCount() != 1) return Fail(TEXT("缺失版本没有恰好补齐一次"));
            const auto Before = LateJoinTest::Components(*Scene);
            if (!State->ReplaySkippedBuildDeltaForTest() || !LateJoinTest::Matches(*State, 7) ||
                LateJoinTest::Components(*Scene) != Before || State->GetBuildRecoveryCount() != 1)
                return Fail(TEXT("旧增量重放改变了状态或重复安装组件"));
            Run->bReplayed = true;
            UE_LOG(LogTemp, Display, TEXT("NetworkLateJoin recovered=7 ignored=6 fixed=1,2,5 joints=2-1,5-1"));
            // 最后一笔只收到、未提交，之后两端都不再施工。应靠末页确认主动补齐。
            State->SkipNextBuildDeltaForTest();
        }
        if (Rev == 8)
        {
            if (!Run->bSnapshot || (bLate && !Run->bReplayed) || State->GetBuildRecoveryCount() != (bLate ? 2 : 0))
                return Fail(TEXT("恢复次数或重建步骤不符"));
            if (bLate)
            {
                const auto Before = LateJoinTest::Components(*Scene);
                if (!State->ReplaySkippedBuildDeltaForTest() || !LateJoinTest::Matches(*State, 8) ||
                    LateJoinTest::Components(*Scene) != Before || State->GetBuildRecoveryCount() != 2)
                    return Fail(TEXT("末笔增量未自动恢复或重放改变了最终状态"));
                UE_LOG(LogTemp, Display, TEXT("NetworkLateJoin tail=8 ignored=8 recoveries=2"));
            }
            UE_LOG(LogTemp, Display, TEXT("NetworkLateJoin OK initial=%d revision=8 recoveries=%d fixed=1,2,5,6 joints=2-1,5-1,6-2,6-5 groups=0"),
                Run->Initial, State->GetBuildRecoveryCount());
            Run->Done = Now;
            return false;
        }

        const auto* Base = Parts.FindByPredicate([](const auto& P) { return P.Id == 1; });
        const auto Kind = Rev == 3 || Rev == 7 ? EPart::Roof : EPart::Post;
        const int32 Turns = Rev == 2 || Rev == 6 ? 2 : 0;
        const FVector Eye = Base->Floor.TransformPosition(FVector(60, 30, 195));
        if (Local->PreviewBuild(Eye, -Base->Floor.GetUnitAxis(EAxis::Z), Kind, Turns, Plan, Run->Request)
            != EPlacement::Ready || Plan.Slot != Turns) return Fail(TEXT("建造或原址重建被拒绝"));
        return Send(Plan.Id);
    }));
    return true;
}
#endif
