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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHJointBridgeNetworkTest, "GalaxyHaven.Network.JointBridge",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHJointBridgeNetworkTest::RunTest(const FString&)
{
    using namespace GH::Building;
    using namespace GH::Building::NetworkChecks;
    struct FRun
    {
        double Start = FPlatformTime::Seconds(), Done = 0;
        int32 Pending = 0, ExpectedId = 0, ExpectedRevision = 0;
        EGHBuildAction Action = EGHBuildAction::Place;
        EPlacement Expected = EPlacement::Ready;
        bool bReplay = false;
        FGHBuildRequest OldHit;
        int32 OldOperation = 0, Released = 0, Probe = 0;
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
            AddError(FString::Printf(TEXT("双柱连廊%s，版本=%d 操作=%d 预期版本=%d 已移交=%d 重试=%d"),
                Reason, Rev, Run->Pending, Run->ExpectedRevision, Run->Released, Run->Probe));
            return true;
        };
        if (Now - Run->Start > 70) return Fail(TEXT("超时"));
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

        if (Run->Pending)
        {
            const auto& Reply = Local->GetBuildReply();
            if (Reply.Operation != Run->Pending) return false;
            if (Reply.Action != Run->Action || Reply.Result != Run->Expected || Reply.PieceId != Run->ExpectedId ||
                Reply.Revision != Run->ExpectedRevision || Reply.bReplay != Run->bReplay)
                return Fail(TEXT("服务端裁决或重放回执错误"));
            Run->Pending = 0;
        }
        if (Rev < Run->ExpectedRevision) return false;
        FGHBuildRequest Intent;
        FPiece Plan;
        const auto Send = [&](int32 Id, EPlacement Expected = EPlacement::Ready, bool bReplay = false)
        {
            Run->Action = Intent.Action;
            Run->Expected = Expected;
            Run->ExpectedId = Id;
            Run->ExpectedRevision = bReplay ? Intent.Revision + 1 : Rev + (Expected == EPlacement::Ready);
            Run->bReplay = bReplay;
            if (bReplay)
            {
                Run->Pending = Run->OldOperation;
                Local->ServerBuild(Intent, Run->Pending);
            }
            else Run->Pending = Local->SubmitBuild(Intent);
            return Run->Pending ? false : Fail(TEXT("无法提交意图"));
        };

        // 甲乙轮流施工。第一次放置地基、双柱和梁，清场后再按相同的槽位重建。
        const bool bTurn = (Player < Peer) == (Rev % 2 == 0);
        const auto& Parts = State->GetHomePieces();
        if (!Rev)
        {
            if (!bTurn) return false;
            if (!FindSite(*Local, Other, false, Intent)) return Fail(TEXT("找不到场地"));
            return Send(1);
        }
        if (Rev > 17 || Parts.Num() != FMath::Min(Rev, 4) + FMath::Max(0, Rev - 14) ||
            Parts[0].Id != 1 || Parts[0].Kind != EPart::Foundation || !Parts[0].Fixed()) return Fail(TEXT("地基或件数异常"));
        const auto& Base = Parts[0];
        AGHBuildingDebris* Group = nullptr;
        for (auto* Actor : TActorRange<AGHBuildingDebris>(World))
        {
            if (!Actor->IsActiveGroup()) continue;
            if (Group) return Fail(TEXT("同一批生成多个残件"));
            Group = Actor;
        }
        const FVector Eye = Local->GetActorLocation() + Local->GetActorUpVector() * 50;
        if (Rev == 8 || Rev == 13)
        {
            const bool bFirst = Rev == 8;
            const int32 Id = bFirst ? 2 : 3;
            const int32 Count = bFirst ? 1 : 2;
            const int32 Fixed = bFirst ? 3 : 1;
            if (!Group) return false;
            double Movement = 0;
            if (Group->GetGroupId() != Id || !Shape(*Group, Parts, Count, Movement) || !StaticScene(*State, Fixed) ||
                Parts[Id-1].GroupId != Id || Parts[Id-1].JointDamage(0) != 100 || Parts[Id-1].JointDamage(1) != 100 ||
                (bFirst ? !Parts[2].Fixed() || !Parts[3].Fixed() : !Parts[1].bRemoved || Parts[3].GroupId != Id))
                return Fail(TEXT("柱梁移交、碰撞或成员不一致"));
            // 清理前双方都要看到同一组。柱脚可能落在地基原位，不以刚体位移为判据。
            if (Run->Released != Rev)
            {
                if (Run->Released != (bFirst ? 0 : 8)) return Fail(TEXT("跳过前一轮残件检查"));
                Run->Released = Rev;
                UE_LOG(LogTemp, Display, TEXT("NetworkJointBridge released player=%d revision=%d group=%d members=%d static=%d"),
                    Player, Rev, Id, Count, Fixed);
                if (!bTurn) Local->Equip(EGHHeldItem::Pickaxe);
            }
            if (!bTurn || Other->HeldItem() != EGHHeldItem::Pickaxe) return false;
            for (const auto& Member : Group->GetMembers())
            {
                const auto Pose = Member.Relative * Group->GetActorTransform();
                if (Local->PreviewDismantle(Eye, (Pose.GetLocation()-Eye).GetSafeNormal(), Plan, Intent) == EPlacement::Ready &&
                    Intent.Action == EGHBuildAction::Clear && Intent.GroupId == Id) return Send(Id);
            }
            return false;
        }
        if (Group) return Fail(TEXT("出现额外残件或清场未生效"));
        if (Rev == 17)
        {
            if (Run->Released != 13 || !Run->OldOperation || !StaticScene(*State, 4))
                return Fail(TEXT("未完成两次移交和原址重建"));
            for (int32 I = 1; I <= 3; ++I)
            {
                const auto& Old = Parts[I];
                const auto& NewPart = Parts[I+3];
                if (!Old.bRemoved || Old.GroupId || !NewPart.Fixed() || NewPart.Id != I+4 || NewPart.FloorId != Base.Id ||
                    NewPart.Kind != Old.Kind || !NewPart.Pose().Equals(Old.Pose(), .01) ||
                    NewPart.JointDamage(0) || NewPart.JointDamage(1) || !NewPart.BrokenSupports.IsEmpty())
                    return Fail(TEXT("旧编号复活或旧伤继承到新构件"));
            }
            // 旧操作号仅返回原回执。新操作号即使伪造当前版本，也不能命中原槽位的新柱。
            Intent = Run->OldHit;
            if (Run->Probe == 0) { ++Run->Probe; return Send(Intent.TargetId, EPlacement::Ready, true); }
            if (Run->Probe == 1) { ++Run->Probe; return Send(0, EPlacement::Stale); }
            if (Run->Probe == 2) { ++Run->Probe; Intent.Revision = Rev; return Send(0, EPlacement::Stale); }
            if (!Run->Done)
            {
                UE_LOG(LogTemp, Display, TEXT("NetworkJointBridge OK player=%d revision=17 posts=5,6 beam=7 replay=%d"),
                    Player, Run->OldHit.Revision + 1);
                Run->Done = Now;
            }
            return Now - Run->Done > 2.;
        }
        if (!bTurn) return false;
        if (Rev < 4 || Rev >= 14)
        {
            const int32 Step = Rev < 4 ? Rev : Rev - 13;
            const EPart Kind = Step == 3 ? EPart::Beam : EPart::Post;
            const int32 Slot = Step == 1 ? 1 : 2;
            const FVector From = Base.Floor.TransformPosition(FVector(60, 30, 195));
            if (Local->PreviewBuild(From, -Base.Floor.GetUnitAxis(EAxis::Z), Kind, Slot, Plan, Intent) != EPlacement::Ready ||
                Plan.Slot != Slot) return Fail(TEXT("放置或重建预览失败"));
            return Send(Parts.Num() + 1);
        }

        // 每根柱脚先后击断 A、B。只断一边时不得失去静态支撑。
        const bool bFirst = Rev < 8;
        const auto& Post = Parts[bFirst ? 1 : 2];
        const int32 Hits = Rev - (bFirst ? 4 : 9);
        if (!Parts[3].Fixed() || !Post.Fixed() || !Post.Supports(Parts[3]) || !Base.Supports(Post) ||
            !StaticScene(*State, bFirst ? 4 : 3) || Post.JointDamage(0) != FMath::Min(100, Hits * 50) ||
            Post.JointDamage(1) != FMath::Max(0, (Hits - 2) * 50)) return Fail(TEXT("柱脚或横梁支撑异常"));
        if (Local->PreviewJoint(Eye, (Post.Pose().GetLocation()-Eye).GetSafeNormal(), uint8(Hits / 2), Plan, Intent) != EPlacement::Ready ||
            Intent.TargetId != Post.Id || Intent.LowerId != Base.Id) return Fail(TEXT("无法瞄准柱脚"));
        const bool bFailed = Send(Post.Id);
        if (Hits == 0)
        {
            Run->OldHit = Intent;
            Run->OldOperation = Run->Pending;
        }
        return bFailed;
    }));
    return true;
}
#endif
