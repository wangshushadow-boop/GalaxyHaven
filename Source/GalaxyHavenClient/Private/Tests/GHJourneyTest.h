#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBlueprintComponent.h"
#include "Combat/GHTrainingBeast.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHStock.h"
#include "Journey/GHJourney.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetFrame.h"

namespace GH::JourneyTests
{
    using Action = EGHAction;
    using Result = EGHResult;
    enum class EExpect { Success, Refusal, Full, Replay, Conflict, WrongStation, ResourceRace, Stale, Blocked, NotReady };

    inline bool ApproachMarker(AGHPlanetCharacter& Pawn, FVector PointM, double RangeCm)
    {
        const FVector Delta = Planet::FrameFor(Pawn.GetWorld()).ToWorld(PointM) - Pawn.GetActorLocation();
        if (Delta.Size() > RangeCm)
        {
            Pawn.AddMovementInput(FVector::VectorPlaneProject(Delta, Pawn.GetActorUpVector()).GetSafeNormal(), .65f);
            return false;
        }
        return Pawn.GetVelocity().SizeSquared() < 100. && Pawn.Actions().Allows(EGHMotion::Interact);
    }

    // 回执、日志和库存可能分帧到达。所有旅程场景等三者对齐后再推进。
    struct FJourneyTest
    {
        FAutomationTestBase& Test;
        const TCHAR* Name;
        const double Timeout;
        bool bFirst = false;
        int32 Step = 0;
        double Started = FPlatformTime::Seconds();
        double Resume = 0;
        int32 Pending = 0;
        int32 PendingLayout = 0;
        EExpect Expected = EExpect::Success;
        FGHReceipt Original;
        FGHJourneyRequest Request;
        int32 InitialWood = 0;
        int32 BuildOperation = 0;
        int32 PlatformUpload = 0;

        FJourneyTest(FAutomationTestBase& InTest, const TCHAR* InName, double Seconds = 100.)
            : Test(InTest), Name(InName), Timeout(Seconds) {}
        virtual ~FJourneyTest() = default;
        virtual bool Advance(AGHPlanetCharacter*, UGHJourney*, UGHInventoryComponent*, double) = 0;

        bool Fail(const TCHAR* Reason)
        {
            Test.AddError(FString::Printf(TEXT("Network%s %s 甲=%d 阶段=%d 请求=%d 格位=%d"),
                Name, Reason, bFirst, Step, Pending, PendingLayout));
            return true;
        }

        bool Accepts(const FGHReceipt& Reply) const
        {
            if (Expected == EExpect::Replay)
                return Reply.bReplay && Reply.Result == Original.Result && Reply.Revision == Original.Revision &&
                    Reply.Inventory == Original.Inventory && Reply.Layout == Original.Layout;
            if (Reply.bReplay) return false;
            switch (Expected)
            {
            case EExpect::Success: return Reply.Result == Result::Success;
            case EExpect::Blocked: return Reply.Result == Result::Blocked;
            case EExpect::NotReady: return Reply.Result == Result::NotReady;
            case EExpect::Refusal:
                switch (Request.Action)
                {
                case Action::Collect:
                case Action::Loot: return Reply.Result == Result::NotReady;
                case Action::Accept:
                case Action::Learn:
                case Action::TurnIn: return Reply.Result == Result::Already;
                case Action::Trade: return Request.DefinitionId == 1003 && Reply.Result == Result::Funds;
                case Action::Dash: return Reply.Result == Result::Cooldown;
                case Action::Charge: return Reply.Result == Result::NoTarget;
                case Action::ReleaseCharge: return Reply.Result == Result::NoTarget;
                case Action::BuildMill: return Reply.Result == Result::NoFloor;
                default: return false;
                }
            case EExpect::Full: return Reply.Result == Result::NoRoom;
            case EExpect::WrongStation:
            case EExpect::Conflict: return Reply.Result == Result::Invalid;
            case EExpect::ResourceRace: return Reply.Result == Result::Success || Reply.Result == Result::Stale ||
                                               Reply.Result == Result::Depleted;
            case EExpect::Stale: return Reply.Result == Result::Stale;
            default: return false;
            }
        }

        bool Wait(UGHJourney& Journey, int32 RequestId, int32 Next, EExpect Expect = EExpect::Success)
        {
            Pending = RequestId;
            Request = Journey.LastRequest();
            Expected = Expect;
            Step = Next;
            return Pending ? false : Fail(TEXT("请求没有发出"));
        }

        bool Send(UGHJourney& Journey, Action Intent, int32 Next, EExpect Expect = EExpect::Success)
        {
            auto* Target = Intent == Action::Charge ? Journey.State().Camp->Beast.Get() : nullptr;
            return Wait(Journey, Journey.Send(Intent, 0, Target), Next, Expect);
        }

        bool Resend(UGHJourney& Journey, FGHJourneyRequest Intent, int32 Next, EExpect Expect)
        {
            Original = Journey.Last();
            Journey.ServerAct(Intent);
            Pending = Intent.Id;
            Request = Intent;
            Expected = Expect;
            Step = Next;
            return false;
        }

        bool Tick()
        {
            const double Now = FPlatformTime::Seconds();
            if (Now - Started > Timeout) return Fail(TEXT("超时"));
            auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            auto* PC = World ? World->GetFirstPlayerController() : nullptr;
            auto* Local = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
            auto* Journey = PC ? PC->FindComponentByClass<UGHJourney>() : nullptr;
            auto* PackComponent = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
            if (!Local || !Local->GetPlayerState() || !Journey || !PackComponent || World->GetNetMode() != NM_Client)
                return false;
            const auto& Bag = PackComponent->GetSnapshot();
            const auto& State = Journey->State();
            const auto& Reply = Journey->Last();
            if (!Bag.Revision || !Bag.Layout.Version || Bag.Layout.Version < PendingLayout) return false;
            PendingLayout = 0;
            if (Pending)
            {
                if (Reply.Id != Pending || Reply.Action != Request.Action ||
                    (Expected == EExpect::Replay && !Reply.bReplay && Reply.Result == Result::Success)) return false;
                if (Reply.DefinitionId != Request.DefinitionId || Reply.CatalogVersion != Request.CatalogVersion) return false;
                if (!Accepts(Reply))
                    return Fail(*FString::Printf(TEXT("裁决不符 操作=%d 预期=%d 实际=%d 重放=%d"),
                        int32(Request.Action), int32(Expected), int32(Reply.Result), Reply.bReplay));
                if (State.Revision < Reply.Revision || Bag.Revision < Reply.Inventory || Bag.Layout.Version < Reply.Layout)
                    return false;
                if ((Expected == EExpect::Refusal || Expected == EExpect::Full ||
                    Expected == EExpect::Blocked || Expected == EExpect::NotReady ||
                    Expected == EExpect::WrongStation) &&
                    (Request.Inventory != Bag.Revision || Request.Layout != Bag.Layout.Version || Request.Journal != State.Revision))
                    return Fail(TEXT("拒绝后背包或日志版本变化"));
                Pending = 0;
            }
            return Advance(Local, Journey, PackComponent, Now);
        }

        bool PlaceFloor(AGHPlanetCharacter& Local, AGHPlanetCharacter* Other = nullptr)
        {
            using namespace GH::Building;
            auto* Book = Local.GetController()->FindComponentByClass<UGHBlueprintComponent>();
            if (!Book) return Fail(TEXT("缺少组合组件"));
            if (!PlatformUpload)
            {
                FBlueprintDesign Design;
                for (int32 Y : {0,-20,20,-40,40,-60,60})
                {
                    auto& P = Design.Parts.AddDefaulted_GetRef();
                    P.Kind = EPart::Module;
                    P.Id = Design.Parts.Num();
                    P.LocalCm = FIntVector(0,Y,10);
                    P.Spec.Material = 1;
                    P.Spec.Shape = EGHShape::Rod2;
                    P.Rotation = 2;
                }
                PlatformUpload = Book->Register(Design);
                return PlatformUpload ? false : Fail(TEXT("台面设计登记未发送"));
            }
            if (Book->Completed() != PlatformUpload) return false;
            if (Book->Result() != EPlacement::Ready) return Fail(TEXT("台面设计登记失败"));
            const FVector Mid = Other ? (Local.GetActorLocation() + Other->GetActorLocation()) * .5 : Local.GetActorLocation();
            const FVector Up = Planet::FrameFor(Local.GetWorld()).UpAt(Mid);
            const FVector Across = Other ? Up.Cross(Other->GetActorLocation() - Local.GetActorLocation()).GetSafeNormal() :
                Local.GetActorForwardVector();
            for (double Range : {450., 400., 500., 360.})
            for (int32 Angle = 0; Angle < 360; Angle += 15)
            {
                const FVector Eye = Mid + Across.RotateAngleAxis(Angle, Up) * Range + Up * 250;
                FConstructionPlan Plan;
                FGHBuildRequest Build;
                if (Book->Preview(Eye,-Up,0,false,Plan,Build) != EPlacement::Ready ||
                    Plan.Added.Num() != 7 || Plan.Cost.Required(Stock::Index(1,EGHShape::Rod2)) != 7) continue;
                const auto Mount = AGHFieldStation::MillPose(Plan.Added[0]);
                TArray<int32> Supports;
                if (!Mount || !AGHFieldStation::MillSupport(*Mount,Plan.Added,Supports) || Supports.Num() != 7)
                    continue;
                const FVector Center = Mount->GetLocation();
                // 参与建厂的玩家都必须能看到建成后的台面，射线终点稍离开实体表面。
                const auto CanSeeTop = [&](const AGHPlanetCharacter& Walker)
                {
                    const FVector From = Walker.GetActorLocation() + Walker.GetActorUpVector() * 50;
                    return FVector::Dist(Center, Walker.GetActorLocation()) <= 590 &&
                        Mount->InverseTransformPosition(From).Z > 10 &&
                        !Local.GetWorld()->LineTraceTestByChannel(From, Center + Mount->GetUnitAxis(EAxis::Z), ECC_Visibility,
                            FCollisionQueryParams(SCENE_QUERY_STAT(MillTest), true, &Walker));
                };
                if (!CanSeeTop(Local) || (Other && !CanSeeTop(*Other))) continue;
                BuildOperation = Local.Construction()->SubmitBuild(Build);
                ++Step;
                return false;
            }
            return Fail(TEXT("未找到空地"));
        }
    };
}
#endif
