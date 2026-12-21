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

namespace GH::Building::PlatformTest
{
    // 按实际施工规则探测能放下四块地基的坡面，不向游戏场景写入测试构件。
    static bool FindSite(AGHPlanetCharacter& Player, FGHBuildRequest& First, double& Side)
    {
        auto& World = *Player.GetWorld();
        const FVector Up = Player.GetActorUpVector();
        for (double Range : {350., 440., 540., 620.})
        for (int32 Angle = 0; Angle < 360; Angle += 15)
        {
            const FVector Front = Player.GetActorForwardVector().RotateAngleAxis(Angle, Up);
            const FVector Eye = Player.GetActorLocation() + Front * Range + Up * 160;
            FPiece Base;
            if (Player.PreviewBuild(Eye, -Up, EPart::Foundation, 0, Base, First) != EPlacement::Ready) continue;
            const FVector Dir = Base.Floor.InverseTransformVector(Front);
            const int32 Facing = FMath::RoundToInt(FMath::Atan2(Dir.Y, Dir.X) * 12 / UE_PI);
            // 先按照地形选择扩展方向，再试放。只朝角色正前方铺设会遗漏横坡上的平地。
            for (int32 Skew : {0, -2, 2, -3, 3, -1, 1, -4, 4})
            for (int32 Lift = 0; Lift <= Tuning(World).MaxLiftSteps; ++Lift)
            {
                const int32 Turns = (24 + Facing + Skew) % 24;
                if (Player.PreviewBuild(Eye, -Up, EPart::Foundation, Turns, Base, First, false, Lift) != EPlacement::Ready)
                    continue;
                const FVector Z = Base.Floor.GetUnitAxis(EAxis::Z);
                const FVector Body = Base.Floor.InverseTransformPosition(Player.GetActorLocation());
                if (Body.Z < -25 || Body.X > -225) continue;
                const TArray<FPiece> Proposed{Base};
                const auto Fits = [&](double X, double Y)
                {
                    FHitResult Hit;
                    FPiece Next;
                    int32 Target;
                    const FVector P = Base.Floor.TransformPosition(FVector(X,Y,0));
                    if (!World.LineTraceSingleByObjectType(Hit, P + Z * 240, P - Z * 400,
                        FCollisionObjectQueryParams(ECC_WorldStatic),
                        FCollisionQueryParams(SCENE_QUERY_STAT(PlatformSite),true,&Player))) return false;
                    const auto Result = Plan(World, Planet::HomeCenter, Proposed, Hit, EPart::Foundation, 5, false, 0, Next, Target);
                    return Result == EPlacement::Ready && Target == Base.Id && Next.Floor.GetLocation().Equals(P,.01);
                };
                if (!Fits(400,0)) continue;
                for (double Y : {400., -400.})
                    if (Fits(0,Y) && Fits(400,Y))
                    {
                        UE_LOG(LogTemp,Display,TEXT("PlatformSite range=%.1f angle=%d y=%.1f lift=%d skew=%d"), Range,Angle,Y,Lift,Skew);
                        Side = Y;
                        return true;
                    }
            }
        }
        return false;
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHPlatformTest,"GalaxyHaven.Network.Platform",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHPlatformTest::RunTest(const FString&)
{
    using namespace GH::Building;
    struct FRun
    {
        double Start = FPlatformTime::Seconds(), Side = 0, Done = 0;
        int32 Pending = 0, Expected = 0;
        bool bInvalidSent = false;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run]
    {
        const double Now = FPlatformTime::Seconds();
        if (Run->Done) return Now - Run->Done > 2.;
        auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
        auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        const int32 Rev = State ? State->GetBuildRevision() : -1;
        if (Now - Run->Start > 75)
        {
            AddError(FString::Printf(TEXT("拼接联调超时，版本 %d"), Rev));
            return true;
        }
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Local = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
        if (!Local || !Local->GetPlayerState() || !State || !State->IsBuildingReady() ||
            World->GetNetMode() != NM_Client || !Local->GetCharacterMovement()->IsMovingOnGround()) return false;
        AGHPlanetCharacter* Other = nullptr;
        for (auto* P : TActorRange<AGHPlanetCharacter>(World))
            if (P->GetLocalRole() == ROLE_SimulatedProxy) Other = P;
        if (!Other || !Other->GetPlayerState()) return false;
        const bool bBuilder = Local->GetPlayerState()->GetPlayerId() < Other->GetPlayerState()->GetPlayerId();
        const auto& Parts = State->GetHomePieces();
        if (Run->Pending)
        {
            const auto& Reply = Local->GetBuildReply();
            if (Reply.Operation != Run->Pending || Rev < Run->Expected) return false;
            const auto Result = Run->Expected == 5 && Run->bInvalidSent ? EPlacement::Invalid : EPlacement::Ready;
            if (!TestTrue(TEXT("回执与预览一致，未知预设拒绝且不升版本"),
                Reply.Result == Result && Reply.Revision == Run->Expected)) return true;
            Run->Pending = 0;
        }
        if (Rev == 6)
        {
            if (!TestTrue(TEXT("四块地基和一面墙"), Parts.Num() == 5 && Parts[4].Cells.Num() == Wall::Count)) return true;
            const auto& Origin = Parts[0].Floor;
            const double Y = Origin.InverseTransformPosition(Parts[1].Floor.GetLocation()).Y;
            if (!TestTrue(TEXT("两排相距四米"), FMath::IsNearlyEqual(FMath::Abs(Y),400.,.01))) return true;
            for (int32 I = 0; I < 4; ++I)
            {
                const FVector P = Origin.TransformPosition(FVector(I / 2 * 400,I % 2 * Y,0));
                if (!TestTrue(TEXT("同向等高、四米整格、独立碰撞"),
                    Parts[I].Kind == EPart::Foundation && Parts[I].Fixed() && Parts[I].Body.IsValid() &&
                    Parts[I].Floor.Equals(FTransform(Origin.GetRotation(), P),.01) &&
                    Parts[I].Body->GetComponentTransform().Equals(Parts[I].Pose(),.01))) return true;
            }
            const auto Pose = Parts[4].Pose();
            for (int32 I = 0; I < Wall::Count; ++I)
            {
                if (!Wall::Original(I)) continue;
                const bool bHole = I / Wall::Columns < 11 && FMath::Abs(2 * (I % Wall::Columns) + 1 - Wall::Columns) < 8;
                const FVector C = Pose.TransformPosition(Wall::CellCenter(I));
                const FVector D = Pose.GetUnitAxis(EAxis::X) * 30;
                if (!TestTrue(TEXT("门洞从底行开始，墙格和实际碰撞一致"), bool(Parts[4].Cells[I]) != bHole &&
                    World->LineTraceTestByChannel(C-D,C+D,ECC_Visibility) != bHole)) return true;
            }
            UE_LOG(LogTemp,Display,TEXT("NetworkPlatform OK builder=%d rev=6 floors=4 door=77"), bBuilder);
            Run->Done = Now;
            return false;
        }
        if (!bBuilder) return false;
        FGHBuildRequest Request;
        FPiece Preview;
        if (!Rev)
        {
            if (!TestTrue(TEXT("找到四格场地"), PlatformTest::FindSite(*Local,Request,Run->Side))) return true;
        }
        else if (Rev <= 4)
        {
            const auto& Floor = Parts[0].Floor;
            // 第二块瞄准邻格地表。第三、四块瞄准两排的前沿，验证之前的自由旋转不改变拼接方向。
            const FVector P = Rev == 1 ? FVector(-120,Run->Side,180) : Rev == 4 ? FVector(-150,0,180) :
                FVector(145,Rev == 3 ? Run->Side : 0,180);
            const auto Result = Local->PreviewBuild(Floor.TransformPosition(P), -Floor.GetUnitAxis(EAxis::Z),
                Rev == 4 ? EPart::Wall : EPart::Foundation, Rev == 4 ? 0 : 7, Preview, Request);
            if (!TestTrue(FString::Printf(TEXT("拼接或墙体预览 版本 %d 结果 %d"), Rev, int32(Result)),
                Result == EPlacement::Ready && Request.TargetId && (Rev != 4 || Preview.Slot == 2))) return true;
        }
        else
        {
            const FTransform Pose = Parts[4].Pose();
            const FVector Aim = -Pose.GetUnitAxis(EAxis::X);
            if (!TestTrue(TEXT("预览落地门洞"), Local->PreviewWall(Pose.TransformPosition(FVector(100,0,0)),
                Aim,Aim,EGHBuildAction::Cut,Preview,Request,nullptr,Wall::EOpening::Door) == EPlacement::Ready &&
                FMath::IsNearlyEqual(Wall::Fraction(Preview.Cells) * Wall::OriginalCount,88.))) return true;
            if (!Run->bInvalidSent)
            {
                Request.Opening = 255;
                Run->bInvalidSent = true;
            }
        }
        Run->Expected = Request.Opening == 255 ? Rev : Rev + 1;
        Run->Pending = Local->SubmitBuild(Request);
        return !TestTrue(TEXT("提交建造意图"),Run->Pending > 0);
    }));
    return true;
}
#endif
