#include "Planet/GHPlanetCharacter.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "BuildingNetworkChecks.h"
#include "Building/GHWall.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"

namespace GH::Building::WallTest
{
    // WallNetworkTest.cpp 中的模型唯一性和墙面投影面积检查。
    bool HasModel(const USceneComponent& Root, FName Tag, const FTransform& Pose, int32 Cells);
}

namespace GH::Building::BlastTest
{
    // 两次均在外表面引爆，保留底部一排，第二发瞄准首轮未破坏的实心格。
    const FVector Centers[] = {FVector(10, 6.25, 12), FVector(10, 138.5, 12)};
    constexpr int32 Hole = 6 * Wall::Columns + 14;

    bool Check(const AGHGalaxyGameState& State, int32 Rev, int32& Solid, int32& Boxes)
    {
        const auto& Parts = State.GetHomePieces();
        if (Parts.Num() != (Rev == 5 ? 3 : 2)) return false;
        // 4 米墙第二发之后，顶行第 21 列仍在两球之外，却与下方断开。
        if (Rev == 5 && (Parts[2].Id != 3 || Parts[2].GroupId != 3 || Parts[2].WallId != 2 ||
            Parts[2].Body.IsValid() || Parts[2].Cells.Num() != Wall::Count)) return false;
        const auto& Base = Parts[0];
        const auto& P = Parts[1];
        if (!Base.Fixed() || Base.Id != 1 || Base.Kind != EPart::Foundation || !Base.Body.IsValid() ||
            !P.Fixed() || P.Id != 2 || P.FloorId != 1 || P.WallId != 2 || P.Kind != EPart::Wall ||
            P.Slot != 2 || !Base.Supports(P) || !P.Body.IsValid() || P.Cells.Num() != Wall::Count) return false;
        const double Radius = State.GetBlastRadius();
        const auto Pose = P.Pose();
        const FVector Offset = Pose.GetUnitAxis(EAxis::X) * 30;
        FCollisionQueryParams Query(SCENE_QUERY_STAT(BlastWall), false);
        for (auto* Pawn : TActorRange<AGHPlanetCharacter>(State.GetWorld())) Query.AddIgnoredActor(Pawn);
        TArray<FHitResult> Hits;
        TSet<const UGHBuildingBox*> Affected;
        Solid = 0;
        int32 Covered = 0;
        for (int32 I = 0; I < Wall::Count; ++I)
        {
            // 按原始整墙和两次球心独立计算，不能用服务器下发的上一版材料当作答案。
            const FVector Cell = Wall::CellCenter(I);
            const auto AffectedBy = [&](int32 Shot)
            {
                const FVector Delta = (Cell - Centers[Shot]).GetAbs();
                const FVector Gap = Delta - FVector(Wall::Thickness, Wall::CellWidth, Wall::CellHeight) * .5;
                return Gap.ComponentMax(FVector::ZeroVector).Size() <= Radius;
            };
            bool bKeep = Wall::Original(I) && I != Hole;
            for (int32 Shot = 0; Shot < Rev - 3; ++Shot)
                bKeep &= !AffectedBy(Shot);
            if (Rev == 5)
            {
                const bool bDetached = I == 12 * Wall::Columns + 21;
                if (Parts[2].Cells[I] != uint8(bDetached) || (bDetached && !bKeep)) return false;
                bKeep &= !bDetached;
            }
            if (P.Cells[I] != uint8(bKeep)) return false;
            const FVector C = Pose.TransformPosition(Cell);
            State.GetWorld()->LineTraceMultiByObjectType(Hits, C + Offset, C - Offset,
                FCollisionObjectQueryParams(ECC_WorldDynamic), Query);
            const int32 Row = I / Wall::Columns;
            const bool bSeal = (Row == 13 || Row == 14) && P.Cells[12 * Wall::Columns + I % Wall::Columns];
            if (Hits.Num() != int32(bKeep || bSeal)) return false;
            if (!bKeep && !bSeal) continue;
            ++Covered;
            const auto* Box = Cast<UGHBuildingBox>(Hits[0].GetComponent());
            if (!Box || Box->PieceIndex != 1 || Box->GetCollisionResponseToChannel(ECC_Pawn) != ECR_Block ||
                !FMath::IsNearlyEqual(double(Hits[0].Distance), 20., .2)) return false;
            if (bKeep) ++Solid;
            if (Rev < 5 && AffectedBy(Rev - 3)) Affected.Add(Box);
        }
        // 球内各格的真实碰撞必须来自同一构件的多个盒，避免只测到单盒爆破。
        Boxes = Affected.Num();
        return (Rev == 5 || Boxes > 1) && WallTest::HasModel(*P.Body.Get(), TEXT("HomeBuildingVisual"), Pose, Covered);
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBlastNetworkTest, "GalaxyHaven.Network.Blast",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHBlastNetworkTest::RunTest(const FString&)
{
    using namespace GH::Building;
    struct FRun
    {
        double Start = FPlatformTime::Seconds(), Done = 0;
        int32 Pending = 0, ExpectedRevision = 0, Checked = INDEX_NONE, FirstShot = 0;
        bool bReplay = false, bForgedRejected = false, bReplayed = false, bStaleRejected = false;
        EPlacement Expected = EPlacement::Ready;
        FGHBuildRequest Request;
        TWeakObjectPtr<UGHBuildingBox> Body;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run]
    {
        const double Now = FPlatformTime::Seconds();
        if (Run->Done) return Now - Run->Done > 2;
        auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
        auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        const int32 Rev = State ? State->GetBuildRevision() : -1;
        const auto Fail = [&](const TCHAR* Reason)
        {
            AddError(FString::Printf(TEXT("NetworkBlast %s 版本=%d 已查=%d 操作=%d"),
                Reason, Rev, Run->Checked, Run->Pending));
            return true;
        };
        if (Now - Run->Start > 60) return Fail(TEXT("超时"));
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Local = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
        if (!Local || !Local->GetPlayerState() || !State || World->GetNetMode() != NM_Client ||
            !State->IsBuildingReady() || !State->GetHomeScene() || !State->GetHomeScene()->IsReady() ||
            !Local->GetCharacterMovement()->IsMovingOnGround()) return false;
        AGHPlanetCharacter* Other = nullptr;
        for (auto* Pawn : TActorRange<AGHPlanetCharacter>(World))
            if (Pawn->GetLocalRole() == ROLE_SimulatedProxy) Other = Pawn;
        if (!Other || !Other->GetPlayerState()) return false;
        const int32 Player = Local->GetPlayerState()->GetPlayerId();
        if (Player == Other->GetPlayerState()->GetPlayerId()) return false;
        const bool bA = Player < Other->GetPlayerState()->GetPlayerId();
        bool bUnchanged = false;
        if (Run->Pending)
        {
            const auto& Reply = Local->GetBuildReply();
            if (Reply.Operation != Run->Pending || (Run->bReplay && !Reply.bReplay)) return false;
            UE_LOG(LogTemp, Display, TEXT("NetworkBlast player=%d op=%d action=%d result=%d id=%d rev=%d replay=%d"),
                Player, Reply.Operation, int32(Reply.Action), int32(Reply.Result), Reply.PieceId, Reply.Revision, int32(Reply.bReplay));
            if (Reply.Action != Run->Request.Action || Reply.Result != Run->Expected || Reply.bReplay != Run->bReplay ||
                Reply.Revision != Run->ExpectedRevision ||
                Reply.PieceId != (Reply.Result == EPlacement::Ready ? (Reply.Revision == 1 ? 1 : 2) : 0))
                return Fail(TEXT("裁决、构件 ID、回执版本或重放标记错误"));
            bUnchanged = Reply.bReplay || Reply.Result == EPlacement::Stale;
            if (Reply.bReplay) Run->bReplayed = true;
            else if (Reply.Result == EPlacement::Stale)
            {
                if (Reply.Revision == 3) Run->bForgedRejected = true;
                else Run->bStaleRejected = true;
            }
            else if (Reply.Revision == 4) Run->FirstShot = Reply.Operation;
            Run->Pending = 0;
            Run->bReplay = false;
        }
        if (Rev < Run->ExpectedRevision) return false;
        const auto& Parts = State->GetHomePieces();
        // 乙可能稍晚启动。乙负责开孔，保证两端从完整墙开始观察。
        if (!bA && Rev <= 2 && Run->Checked < Rev - 1) Run->Checked = Rev - 1;
        if (Rev > 5 || State->GetBuildRecoveryCount() || (bUnchanged && Rev != Run->Checked))
            return Fail(TEXT("重复结算或意外恢复"));
        if (Rev != Run->Checked || bUnchanged)
        {
            if (!bUnchanged && Rev != Run->Checked + 1) return Fail(TEXT("遗漏版本"));
            if (Rev < 3 && (Parts.Num() != Rev || !NetworkChecks::StaticScene(*State, Rev)))
                return Fail(TEXT("初始构件、模型或碰撞错误"));
            if (Rev >= 3)
            {
                int32 Solid = 0, Boxes = 0;
                if (!BlastTest::Check(*State, Rev, Solid, Boxes) || (bUnchanged && Parts[1].Body != Run->Body))
                    return Fail(TEXT("球形范围、碰撞或模型错误"));
                Run->Body = Parts[1].Body;
                UE_LOG(LogTemp, Display, TEXT("NetworkBlast rev=%d radius=%.1f solid=%d nextBoxes=%d unchanged=%d"),
                    Rev, double(State->GetBlastRadius()), Solid, Boxes, int32(bUnchanged));
            }
            Run->Checked = Rev;
        }
        if (Rev == 5)
        {
            if (bA && (!Run->bForgedRejected || !Run->bReplayed || !Run->bStaleRejected))
                return Fail(TEXT("缺少伪造、重放或旧版本验证"));
            UE_LOG(LogTemp, Display, TEXT("NetworkBlast OK player=%d rev=5 shots=2 wall=2"), Player);
            Run->Done = Now;
            return false;
        }
        if (bA == (Rev == 2)) return false;
        FPiece Plan;
        auto& Request = Run->Request;
        const auto Send = [&](EPlacement Expected = EPlacement::Ready)
        {
            Run->Expected = Expected;
            Run->ExpectedRevision = Rev + int32(Expected == EPlacement::Ready);
            Run->Pending = Local->SubmitBuild(Request);
            return Run->Pending ? false : Fail(TEXT("未提交请求"));
        };
        if (!Rev)
        {
            if (!NetworkChecks::FindSite(*Local, Other, false, Request)) return Fail(TEXT("地基选址失败"));
            return Send();
        }
        if (Rev == 1)
        {
            const auto& Floor = Parts[0].Floor;
            TArray<int32> Targets{1};
            if (Local->PreviewBlast(Floor.TransformPosition(FVector(60, 30, 195)), -Floor.GetUnitAxis(EAxis::Z),
                Plan, Request, &Targets) != EPlacement::NoChange || !Targets.IsEmpty())
                return Fail(TEXT("仅有地基时仍可引爆"));
            if (Local->PreviewBuild(Floor.TransformPosition(FVector(60, 30, 195)), -Floor.GetUnitAxis(EAxis::Z),
                EPart::Wall, 2, Plan, Request) != EPlacement::Ready || Plan.Slot != 2)
                return Fail(TEXT("墙体预览失败"));
            return Send();
        }
        const auto Pose = Parts[1].Pose();
        const auto Aim = -Pose.GetUnitAxis(EAxis::X);
        if (Rev == 2)
        {
            const auto Eye = Pose.TransformPosition(Wall::CellCenter(BlastTest::Hole) + FVector(140, 0, 0));
            if (Local->PreviewWall(Eye, Aim, Aim, EGHBuildAction::Erase, Plan, Request) != EPlacement::Ready ||
                Request.TargetId != 2) return Fail(TEXT("单格开孔失败"));
            return Send();
        }
        if (Rev == 4 && !Run->bReplayed)
        {
            // 先同号重发完整意图，等旧回执返回。再换一个新号提交同一份过期预览。
            if (!Run->FirstShot) return Fail(TEXT("缺少首次爆破回执"));
            Run->bReplay = true;
            Run->Pending = Run->FirstShot;
            Local->ServerBuild(Request, Run->Pending);
            return false;
        }
        if (Rev == 4 && !Run->bStaleRejected) return Send(EPlacement::Stale);
        const auto Hit = Pose.TransformPosition(BlastTest::Centers[Rev - 3]);
        TArray<int32> Targets;
        if (Local->PreviewBlast(Hit - Aim * 140, Aim, Plan, Request, &Targets) != EPlacement::Ready ||
            Targets != TArray<int32>{2} ||
            Request.Action != EGHBuildAction::Blast || Plan.Id != 2 || Request.TargetId != 2 ||
            !Request.Hit.Equals(Hit, .1)) return Fail(TEXT("爆心未命中墙体表面"));
        if (Rev == 3 && !Run->bForgedRejected)
        {
            Request.Hit += Pose.GetUnitAxis(EAxis::Y) * 50;
            return Send(EPlacement::Stale);
        }
        return Send();
    }));
    return true;
}
#endif
