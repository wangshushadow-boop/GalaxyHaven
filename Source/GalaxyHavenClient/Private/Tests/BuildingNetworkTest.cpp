#include "Planet/GHPlanetCharacter.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/CapsuleComponent.h"
#include "Components/DynamicMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHHomeScene.h"
#include "Tests/AutomationCommon.h"

namespace GH::Building::NetworkTest
{
    // 种子 2026，空服初始落点。把地基的 +X 对准两名角色的行进方向，留出无墙的入口。
    bool FindSite(AGHPlanetCharacter& A, AGHPlanetCharacter& B, FGHBuildRequest& Request)
    {
        const FVector Start = A.GetActorLocation();
        const FVector Other = B.GetActorLocation();
        const FVector Mid = (Start + Other) * .5;
        const FVector Up = (Mid - Planet::HomeCenter).GetSafeNormal();
        const FVector Across = Up.Cross(Other - Start).GetSafeNormal();
        for (double Range : {440., 500., 380., 560., 620.})
        for (double Sign : {1., -1.})
        {
            const FVector Forward = Across * Sign;
            const FVector Eye = Mid + Forward * Range + Up * 200;
            FPiece Plan;
            if (A.PreviewBuild(Eye, -Up, EPart::Foundation, 0, Plan, Request) != EPlacement::Ready) continue;
            const auto Direction = Plan.Floor.InverseTransformVector(Forward);
            const int32 Turns = (24 + FMath::RoundToInt(FMath::Atan2(Direction.Y, Direction.X) * 12 / UE_PI)) % 24;
            if (A.PreviewBuild(Eye, -Up, EPart::Foundation, Turns, Plan, Request) != EPlacement::Ready) continue;
            // 检查入口两侧实际台阶高度，避免在较低一侧选到需要跳跃的场地。
            bool bWalkable = true;
            for (double Side : {-100., 100.})
            {
                const FVector Edge = Plan.Floor.TransformPosition(FVector(-215, Side, 0));
                FHitResult Hit;
                bWalkable &= A.GetWorld()->LineTraceSingleByObjectType(Hit, Edge + Up * 100, Edge - Up * 100,
                    FCollisionObjectQueryParams(ECC_WorldStatic)) && (Edge - Hit.ImpactPoint).Dot(Up) < 37;
            }
            if (bWalkable) return true;
        }
        return false;
    }

    // 角色必须在地基的碰撞面上，单独看到模型或站在附近地面都不算。
    bool OnFloor(AGHPlanetCharacter& Pawn, const FPiece& Base)
    {
        FHitResult Hit;
        const FVector P = Pawn.GetActorLocation();
        const FVector Down = -Base.Floor.GetUnitAxis(EAxis::Z);
        return Pawn.GetCharacterMovement()->IsMovingOnGround() &&
            Pawn.GetWorld()->LineTraceSingleByChannel(Hit, P, P + Down * 110, ECC_Visibility,
                FCollisionQueryParams(SCENE_QUERY_STAT(BuildingFloor), false, &Pawn)) &&
            Hit.GetComponent() == Base.Body.Get() &&
            FMath::Abs(Hit.Distance - Pawn.GetCapsuleComponent()->GetScaledCapsuleHalfHeight()) < 6;
    }

    bool HasModelAndCollision(const FPiece& Part)
    {
        const auto* Box = Part.Body.Get();
        if (!Box || !Box->IsRegistered() || !Box->IsCollisionEnabled() ||
            Box->GetCollisionResponseToChannel(ECC_Pawn) != ECR_Block ||
            !Box->GetComponentTransform().Equals(Part.Pose(), .1) ||
            !Box->GetUnscaledBoxExtent().Equals(Part.Extent(), .1)) return false;
        int32 Count = 0;
        for (USceneComponent* Child : Box->GetAttachChildren())
        {
            const auto* Model = Cast<UDynamicMeshComponent>(Child);
            if (Model && Model->ComponentHasTag(TEXT("HomeBuildingVisual")) && Model->IsRegistered() &&
                !Model->IsCollisionEnabled()) ++Count;
        }
        return Count == 1;
    }

    enum class EWho { A, B, Both };
    struct FAction
    {
        EWho Who;
        int32 Revision;
        EPart Kind;
        int32 Turns;
        EPlacement Expected;
    };
    constexpr FAction Actions[] = {
        {EWho::A, 0, EPart::Foundation, 0, EPlacement::Occupied},
        {EWho::A, 0, EPart::Wall, 0, EPlacement::NeedFloor},
        {EWho::A, 0, EPart::Foundation, 0, EPlacement::Ready},
        {EWho::A, 1, EPart::Roof, 0, EPlacement::NeedSupport},
        {EWho::Both, 1, EPart::Post, 0, EPlacement::Ready},
        {EWho::A, 2, EPart::Post, 2, EPlacement::Stale},
        {EWho::A, 2, EPart::Roof, 0, EPlacement::Overload},
        {EWho::A, 2, EPart::Post, 2, EPlacement::Ready},
        {EWho::B, 3, EPart::Wall, 0, EPlacement::Ready},
        {EWho::A, 4, EPart::Beam, 0, EPlacement::Ready},
        {EWho::A, 5, EPart::Roof, 0, EPlacement::Ready}
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHNetworkBuildingTest, "GalaxyHaven.Network.Building",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FGHNetworkBuildingTest::RunTest(const FString&)
{
    using namespace GH::Building;
    using namespace GH::Building::NetworkTest;
    struct FRun
    {
        double Begin = FPlatformTime::Seconds();
        double Next = 0;
        int32 Index = 0;
        int32 Operation = 0;
        int32 ReplayId = 0;
        FGHBuildRequest Request, OldPreview;
        bool bRacePrepared = false;
        bool bSignaled = false;
        bool bWalking = false;
        double Lane = 0;
        double Standing = 0;
        double Done = 0;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run]
    {
        const double Now = FPlatformTime::Seconds();
        if (Run->Done) return Now - Run->Done > 2;
        if (Now < Run->Next) return false;
        auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
        auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        const int32 Revision = State ? State->GetBuildRevision() : -1;
        if (Now - Run->Begin > 60)
        {
            AddError(FString::Printf(TEXT("联机建造超时，步骤 %d 操作 %d 版本 %d"), Run->Index, Run->Operation, Revision));
            return true;
        }
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Local = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
        if (!Local || World->GetNetMode() != NM_Client || !State || !State->GetHomeScene() ||
            !State->GetHomeScene()->IsReady() || !Local->GetPlayerState()) return false;
        AGHPlanetCharacter* Remote = nullptr;
        for (auto* Pawn : TActorRange<AGHPlanetCharacter>(World))
            if (Pawn->GetLocalRole() == ROLE_SimulatedProxy) Remote = Pawn;
        if (!Remote || !Remote->GetPlayerState()) return false;
        const int32 PlayerId = Local->GetPlayerState()->GetPlayerId();
        const int32 OtherId = Remote->GetPlayerState()->GetPlayerId();
        if (PlayerId == OtherId) return false;
        const auto Who = PlayerId < OtherId ? EWho::A : EWho::B;
        const auto& Parts = State->GetHomePieces();
        if (!Run->Next)
        {
            if (!Local->GetCharacterMovement()->IsMovingOnGround()) return false;
            Run->Next = Now + 1.5;
            return false;
        }

        while (Run->Index < UE_ARRAY_COUNT(Actions))
        {
            const auto& Action = Actions[Run->Index];
            const bool bRace = Action.Who == EWho::Both;
            if (!bRace && Action.Who != Who) { ++Run->Index; continue; }
            const auto& Reply = Local->GetBuildReply();
            if (Run->Operation)
            {
                if (Reply.Operation != Run->Operation || (Run->ReplayId && !Reply.bReplay)) return false;
                const bool bWon = Reply.Result == EPlacement::Ready;
                const bool bValid = bRace ? bWon || Reply.Result == EPlacement::Stale : Reply.Result == Action.Expected;
                UE_LOG(LogTemp, Display, TEXT("NetworkBuilding player=%d step=%d op=%d result=%d id=%d revision=%d replay=%d"),
                    PlayerId, Run->Index, Reply.Operation, int32(Reply.Result), Reply.PieceId, Reply.Revision, int32(Reply.bReplay));
                if (!TestTrue(TEXT("服务端裁决与版本一致"), bValid && Reply.Revision == Action.Revision + (bWon || bRace) &&
                    Reply.bReplay == (Run->ReplayId != 0))) return true;
                if (bWon && !TestTrue(TEXT("构件编号稳定"), Reply.PieceId > 0 &&
                    (!Run->ReplayId || Run->ReplayId == Reply.PieceId))) return true;
                if (bRace && bWon && !Run->ReplayId)
                {
                    Run->ReplayId = Reply.PieceId;
                    Local->ServerBuild(Run->Request, Run->Operation);
                    return false;
                }
                Run->ReplayId = Run->Operation = 0;
                ++Run->Index;
                Run->Next = Now + (bRace ? .6 : .15);
                return false;
            }
            if (Revision < Action.Revision || Parts.Num() < Action.Revision) return false;
            if (!bRace || !Run->bRacePrepared)
            {
                if (!TestTrue(TEXT("操作前版本和构件数符合预期"), Revision == Action.Revision && Parts.Num() == Revision)) return true;
                FPiece Plan;
                if (Action.Expected == EPlacement::Stale)
                    Run->Request = Run->OldPreview;
                else if (!Revision && Action.Expected == EPlacement::Ready)
                {
                    if (!TestTrue(TEXT("找到两人均可进入的地基"), FindSite(*Local, *Remote, Run->Request))) return true;
                }
                else
                {
                    const FVector Eye = Revision ? Parts[0].Floor.TransformPosition(FVector(60, 30, 195)) : Local->GetActorLocation();
                    const FVector Aim = Revision ? -Parts[0].Floor.GetUnitAxis(EAxis::Z) : -Local->GetActorUpVector();
                    const auto Result = Local->PreviewBuild(Eye, Aim, Action.Kind, Action.Turns, Plan, Run->Request);
                    if (!TestTrue(FString::Printf(TEXT("步骤 %d 预览结果 %d"), Run->Index, int32(Result)), Result == Action.Expected))
                        return true;
                    if (bRace)
                    {
                        // 两端先在同一版本取样，等对端也备好请求。保留另一个空角的合法预览来测试过期。
                        if (!TestTrue(TEXT("双方预览第零角，另一角也可放置"), Plan.Slot == 0 &&
                            Local->PreviewBuild(Eye, Aim, EPart::Post, 2, Plan, Run->OldPreview) == EPlacement::Ready &&
                            Plan.Slot == 2)) return true;
                        Run->bRacePrepared = true;
                        Run->Next = Now + (Who == EWho::B ? .8 : 0.);
                        return false;
                    }
                }
            }
            // 两端自动化启动时间可能相差数秒。乙拿到同版本预览后用一次真实跳跃通知甲。
            // 甲确认乙已经取样才提交，乙在跳起后提交保留的同一角位请求。
            if (bRace)
            {
                if (Who == EWho::A && !Remote->GetCharacterMovement()->IsFalling()) return false;
                if (Who == EWho::B)
                {
                    if (!Run->bSignaled)
                    {
                        Local->Jump();
                        Run->bSignaled = true;
                        Run->Next = Now + .18;
                        return false;
                    }
                    Local->StopJumping();
                }
            }
            Run->Operation = Local->SubmitBuild(Run->Request);
            return !TestTrue(TEXT("成功发送建造意图"), Run->Operation > 0);
        }

        if (Revision < 6) return false;
        if (!TestTrue(TEXT("确认重发和拒绝没有新增构件"), Revision == 6 && Parts.Num() == 6)) return true;
        const auto& Base = Parts[0];
        if (!Run->bWalking)
        {
            const EPart Kinds[] = {EPart::Foundation, EPart::Post, EPart::Post, EPart::Wall, EPart::Beam, EPart::Roof};
            TSet<int32> Seen;
            for (int32 I = 0; I < Parts.Num(); ++I)
            {
                const auto& P = Parts[I];
                if (!TestTrue(FString::Printf(TEXT("构件 %d 的编号、地基、占位、模型和碰撞"), I),
                    P.Id > 0 && !Seen.Contains(P.Id) && P.FloorId == Base.Id && P.Fixed() && P.Kind == Kinds[I] &&
                    P.Slot == (I == 2 ? 2 : 0) && P.Floor.Equals(Base.Floor, .01) && HasModelAndCollision(P))) return true;
                Seen.Add(P.Id);
            }
            Run->Lane = Base.Floor.InverseTransformPosition(Local->GetActorLocation()).Y < 0 ? -70 : 70;
            Run->bWalking = true;
        }
        const FVector Goal = Base.Floor.TransformPosition(FVector(0, Run->Lane, 0));
        const FVector Delta = FVector::VectorPlaneProject(Goal - Local->GetActorLocation(), Base.Floor.GetUnitAxis(EAxis::Z));
        if (Delta.Size() > 35) Local->AddMovementInput(Delta.GetSafeNormal());
        if (!OnFloor(*Local, Base) || !OnFloor(*Remote, Base)) { Run->Standing = 0; return false; }
        if (!Run->Standing) Run->Standing = Now;
        if (Now - Run->Standing < .8) return false;
        UE_LOG(LogTemp, Display, TEXT("NetworkBuilding both players standing OK player=%d revision=%d parts=%d floor=%d"),
            PlayerId, Revision, Parts.Num(), Base.Id);
        Run->Done = Now;
        return false;
    }));
    return true;
}
#endif
