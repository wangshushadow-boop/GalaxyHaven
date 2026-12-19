#include "Planet/GHPlanetCharacter.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "BuildingNetworkChecks.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHJointNetworkTest, "GalaxyHaven.Network.Joint",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHJointNetworkTest::RunTest(const FString&)
{
    using namespace GH::Building;
    using namespace GH::Building::NetworkChecks;
    enum class ECheck { New, Race, Replay };
    struct FRun
    {
        double Start = FPlatformTime::Seconds(), Done = 0;
        int32 Pending = 0, ExpectedRevision = 0, Probe = 0;
        EGHBuildAction Action = EGHBuildAction::Place;
        EPlacement Expected = EPlacement::Ready;
        ECheck Check = ECheck::New;
        FGHBuildRequest Race;
        int32 RaceOperation = 0;
        bool bWon = false, bCheckedBroken = false;
        TWeakObjectPtr<UGHBuildingBox> Original;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run]
    {
        const double Now = FPlatformTime::Seconds();
        auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
        auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        const int32 Rev = State ? State->GetBuildRevision() : INDEX_NONE;
        const auto Fail = [&](const TCHAR* Reason)
        {
            AddError(FString::Printf(TEXT("接头联机测试%s，版本=%d 操作=%d 预期版本=%d 检查=%d"),
                Reason, Rev, Run->Pending, Run->ExpectedRevision, Run->Probe));
            return true;
        };
        if (Run->Done) return Rev == 6 ? Now - Run->Done > 2. : Fail(TEXT("脱落后重复提交"));
        if (Now - Run->Start > 60) return Fail(TEXT("超时"));
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Local = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
        if (!Local || !Local->GetPlayerState() || World->GetNetMode() != NM_Client || !State ||
            !State->IsBuildingReady() || !State->GetHomeScene() || !State->GetHomeScene()->IsReady() ||
            !Local->GetCharacterMovement()->IsMovingOnGround()) return false;
        AGHPlanetCharacter* Other = nullptr;
        for (auto* P : TActorRange<AGHPlanetCharacter>(World))
            if (P->GetLocalRole() == ROLE_SimulatedProxy) Other = P;
        if (!Other || !Other->GetPlayerState()) return false;
        const int32 Player = Local->GetPlayerState()->GetPlayerId();
        const int32 Peer = Other->GetPlayerState()->GetPlayerId();
        if (Player == Peer) return false;
        const bool bA = Player < Peer;

        if (Run->Pending)
        {
            const auto& Reply = Local->GetBuildReply();
            if (Reply.Operation != Run->Pending) return false;
            if (Run->Check == ECheck::Race)
            {
                Run->bWon = Reply.Result == EPlacement::Ready;
                Run->Expected = Run->bWon ? EPlacement::Ready : EPlacement::Stale;
                UE_LOG(LogTemp, Display, TEXT("NetworkJoint race player=%d op=%d base=2 won=%d revision=%d"),
                    Player, Reply.Operation, int32(Run->bWon), Reply.Revision);
            }
            const int32 Target = Run->Action == EGHBuildAction::Place ? Reply.Revision : 2;
            if (Reply.Action != Run->Action || Reply.Result != Run->Expected || Reply.Revision != Run->ExpectedRevision ||
                Reply.bReplay != (Run->Check == ECheck::Replay) || Reply.PieceId != (Reply.Result == EPlacement::Ready ? Target : 0))
                return Fail(TEXT("服务端裁决、操作版本或构件编号错误"));
            Run->Pending = 0;
        }
        if (Rev < Run->ExpectedRevision) return false;

        const auto Send = [&](const FGHBuildRequest& Intent, EPlacement Expected = EPlacement::Ready, ECheck Check = ECheck::New)
        {
            Run->Action = Intent.Action;
            Run->Expected = Expected;
            Run->Check = Check;
            Run->ExpectedRevision = Check == ECheck::New ? Rev + (Expected == EPlacement::Ready) : 3;
            if (Check == ECheck::Replay)
            {
                Run->Pending = Run->RaceOperation;
                Local->ServerBuild(Intent, Run->Pending);
            }
            else
            {
                Run->Pending = Local->SubmitBuild(Intent);
                if (Check == ECheck::Race) Run->RaceOperation = Run->Pending;
            }
            return Run->Pending ? false : Fail(TEXT("无法提交意图"));
        };
        FGHBuildRequest Intent;
        FPiece Plan;
        const auto& Parts = State->GetHomePieces();
        if (!Rev)
        {
            if (!bA) return false;
            if (!FindSite(*Local, Other, false, Intent)) return Fail(TEXT("找不到地基位置"));
            return Send(Intent);
        }
        if (Parts.IsEmpty() || Parts[0].Kind != EPart::Foundation || Parts[0].Id != 1 || !Parts[0].Fixed())
            return Fail(TEXT("静态地基异常"));
        const auto& Base = Parts[0];
        if (Rev == 1)
        {
            if (bA) return false;
            const FVector Eye = Base.Floor.TransformPosition(FVector(60, 30, 195));
            if (Local->PreviewBuild(Eye, -Base.Floor.GetUnitAxis(EAxis::Z), EPart::Post, 2, Plan, Intent) != EPlacement::Ready)
                return Fail(TEXT("无法在地基上立柱"));
            return Send(Intent);
        }
        if (Rev > 6 || Parts.Num() != 2) return Fail(TEXT("版本或构件数异常"));
        const auto& Post = Parts[1];
        const int32 DamageA = FMath::Min(100, (Rev - 2) * 50);
        const int32 DamageB = FMath::Max(0, (Rev - 4) * 50);
        if (Post.Id != 2 || Post.Kind != EPart::Post || Post.FloorId != Base.Id || Post.bRemoved ||
            Post.JointDamage(0) != DamageA || Post.JointDamage(1) != DamageB)
            return Fail(TEXT("接头身份或损伤错误"));
        AGHBuildingDebris* Group = nullptr;
        for (auto* Actor : TActorRange<AGHBuildingDebris>(World))
        {
            if (!Actor->IsActiveGroup()) continue;
            if (Group) return Fail(TEXT("重复生成残件"));
            Group = Actor;
        }
        if (Rev == 6)
        {
            if (!Group) return false;
            double Movement = 0;
            if (Group->GetGroupId() != Post.Id || Post.GroupId != Post.Id || !StaticScene(*State, 1) ||
                !Shape(*Group, Parts, 1, Movement)) return Fail(TEXT("脱落组成员、碰撞或模型错误"));
            UE_LOG(LogTemp, Display, TEXT("NetworkJoint OK player=%d revision=%d floor=%d group=%d members=1 damage=%d,%d"),
                Player, Rev, Base.Id, Post.GroupId, DamageA, DamageB);
            Run->Done = Now;
            return false;
        }
        if (Group || !Post.Fixed() || !Base.Supports(Post) || !StaticScene(*State, 2))
            return Fail(TEXT("接头未全部断开就失去支撑"));
        const FVector Eye = Local->GetActorLocation() + Local->GetActorUpVector() * 50;
        const FVector Aim = (Post.Pose().GetLocation() - Eye).GetSafeNormal();
        const uint8 Index = Rev < 4 ? 0 : 1;
        if (Local->PreviewJoint(Eye, Aim, Index, Plan, Intent) != EPlacement::Ready || Plan.Id != Post.Id ||
            Intent.Action != EGHBuildAction::StrikeJoint || Intent.TargetId != Post.Id || Intent.LowerId != Base.Id ||
            Intent.JointIndex != Index || Intent.Revision != Rev) return Fail(TEXT("无法选中对应柱脚接头"));

        // 用可持续观察的手持状态同步两端取样，避免靠固定等待时间模拟并发。
        if (!Run->RaceOperation)
        {
            if (!Run->Race.TargetId)
            {
                if (Rev != 2) return Fail(TEXT("未取得同一版本的预览"));
                Run->Original = Post.Body;
                Run->Race = Intent;
                Local->Equip(EGHHeldItem::Pickaxe);
            }
            if (Other->HeldItem() == EGHHeldItem::Empty) return false;
            return Send(Run->Race, EPlacement::Ready, ECheck::Race);
        }
        if (Run->Original != Post.Body) return Fail(TEXT("仅损伤接头却重建了碰撞"));
        if (Rev == 3)
        {
            // 交替使用新旧操作号，确保不会把上一条回执当作重放回执。
            const auto Original = Run->bWon ? EPlacement::Ready : EPlacement::Stale;
            const int32 Probe = Run->Probe;
            if (Probe <= 8) ++Run->Probe;
            switch (Probe)
            {
            case 0: Intent.JointIndex = 2; return Send(Intent, EPlacement::Invalid);
            case 1: return Send(Run->Race, Original, ECheck::Replay);
            case 2: Intent.LowerId = Post.Id; return Send(Intent, EPlacement::Stale);
            case 3: Intent = Run->Race; Intent.JointIndex = 1; return Send(Intent, EPlacement::Invalid, ECheck::Replay);
            case 4: Intent.Hit.Z += 50; return Send(Intent, EPlacement::Stale);
            case 5: return Send(Run->Race, Original, ECheck::Replay);
            case 6: ++Intent.TerrainRevision; return Send(Intent, EPlacement::Stale);
            case 7: Intent.TargetId = Base.Id; return Send(Intent, EPlacement::Stale);
            case 8: return Send(Run->Race, EPlacement::Stale);
            }
            if (!bA)
            {
                if (Local->HeldItem() == EGHHeldItem::Pickaxe)
                    Local->Equip(Run->bWon ? EGHHeldItem::Shovel : EGHHeldItem::Drill);
                return false;
            }
            if (Other->HeldItem() == EGHHeldItem::Pickaxe) return false;
            if (Other->HeldItem() != (Run->bWon ? EGHHeldItem::Drill : EGHHeldItem::Shovel))
                return Fail(TEXT("两端竞争未得到一胜一败"));
            // 甲丢弃断边增量，强制经分页快照恢复。乙直接接收同一笔增量。
            State->SkipNextBuildDeltaForTest();
            return Send(Intent);
        }
        // 另一端确认上一击的独立接头状态后，才允许下一击。
        if (Rev == 4)
        {
            FGHBuildRequest Broken;
            if (Local->PreviewJoint(Eye, Aim, 0, Plan, Broken) != EPlacement::BrokenJoint)
                return Fail(TEXT("已断接头仍可选中"));
            if (bA)
            {
                if (!Run->bCheckedBroken)
                {
                    if (State->GetBuildRecoveryCount() != 1 || !State->ReplaySkippedBuildDeltaForTest() ||
                        State->GetBuildRevision() != 4 || State->GetHomePieces()[1].Body != Run->Original)
                        return Fail(TEXT("单边断裂快照恢复或旧增量重放错误"));
                    UE_LOG(LogTemp, Display, TEXT("NetworkJoint recovered=4 ignored=4 damage=100,0"));
                    Run->bCheckedBroken = true;
                    Local->Equip(EGHHeldItem::Empty);
                }
                return false;
            }
            if (!Run->bCheckedBroken)
            {
                Run->bCheckedBroken = true;
                Intent.JointIndex = 0;
                return Send(Intent, EPlacement::BrokenJoint);
            }
        }
        else if (!bA)
        {
            if (Local->HeldItem() != EGHHeldItem::Empty) Local->Equip(EGHHeldItem::Empty);
            return false;
        }
        if (Other->HeldItem() != EGHHeldItem::Empty) return false;
        UE_LOG(LogTemp, Display, TEXT("NetworkJoint supported player=%d revision=%d post=%d damage=%d,%d"),
            Player, Rev, Post.Id, DamageA, DamageB);
        return Send(Intent);
    }));
    return true;
}
#endif
