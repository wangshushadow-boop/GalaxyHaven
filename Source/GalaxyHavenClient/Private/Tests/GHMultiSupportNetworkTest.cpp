#include "Building/GHBlockTypes.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "BuildingNetworkChecks.h"
#include "Tests/GHSlateTest.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHMultiSupportNetworkTest,"GalaxyHaven.Network.MultiSupport",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHMultiSupportNetworkTest::RunTest(const FString&)
{
    using namespace GH::Building;
    struct FRun
    {
        double Start = FPlatformTime::Seconds(), Next = 0., Done = 0.;
        int32 Pending = 0, Expected = 0, Checked = INDEX_NONE;
        int32 Wood = 0, InventoryVersion = 0;
        int32 Axis = 0;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,Run]
    {
        const double Now = FPlatformTime::Seconds();
        auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
        auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        const int32 Rev = State ? State->GetBuildRevision() : INDEX_NONE;
        const auto Fail = [&](const TCHAR* Reason, int32 Code = 0)
        {
            AddError(FString::Printf(TEXT("NetworkMultiSupport %s 版本=%d 已查=%d 操作=%d 代号=%d"),
                Reason,Rev,Run->Checked,Run->Pending,Code));
            return true;
        };
        if (Run->Done) return Rev == 7 ? Now-Run->Done > 2. : Fail(TEXT("重复提交"));
        if (Now-Run->Start > 75.) return Fail(TEXT("超时"));
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
        const auto* Bag = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
        if (!Pawn || !Pawn->GetPlayerState() || World->GetNetMode() != NM_Client || !State ||
            !State->IsBuildingReady() || !State->GetHomeScene() || !State->GetHomeScene()->IsReady() ||
            !Bag || !Bag->GetSnapshot().Revision || !Pawn->GetCharacterMovement()->IsMovingOnGround()) return false;
        AGHPlanetCharacter* Other = nullptr;
        for (auto* P : TActorRange<AGHPlanetCharacter>(World))
            if (P->GetLocalRole() == ROLE_SimulatedProxy) Other = P;
        if (!Other || !Other->GetPlayerState()) return false;
        const int32 Player = Pawn->GetPlayerState()->GetPlayerId();
        const int32 Peer = Other->GetPlayerState()->GetPlayerId();
        if (Player == Peer) return false;
        const bool bBuilder = Player < Peer;
        if (Run->Pending)
        {
            const auto& Reply = Pawn->GetBuildReply();
            if (Reply.Operation != Run->Pending) return false;
            if (Reply.bReplay || Reply.Result != EPlacement::Ready || Reply.Revision != Run->Expected ||
                Reply.PieceId != FMath::Min(Run->Expected,5))
                return Fail(TEXT("提交被拒绝或编号错误"),int32(Reply.Result));
            if (Rev < Run->Expected) return false;
            Run->Pending = 0;
        }

        const auto& Stock = Bag->GetSnapshot();
        const auto& Parts = State->GetHomePieces();
        if (Run->Checked != Rev)
        {
            if (Rev > 7 || Rev != Run->Checked+1) return Fail(TEXT("遗漏建筑版本"));
            if (!Rev)
            {
                Run->InventoryVersion = Stock.Revision;
                Run->Wood = Stock.Quantity(GH::Inventory::Wood);
            }
            const int32 Count = FMath::Min(Rev,5);
            const int32 Paid = bBuilder ? Count : 0;
            if (Stock.Revision < Run->InventoryVersion + Paid) return false;
            const int32 Used = Run->Wood - Stock.Quantity(GH::Inventory::Wood);
            if (Stock.Revision != Run->InventoryVersion + Paid || Used != Paid)
                return Fail(TEXT("施工或断边扣料错误"));
            if (Parts.Num() != Count || !NetworkChecks::StaticScene(*State,Count))
                return Fail(TEXT("静态数量、模型或碰撞不一致"));
            for (int32 I = 0; I < Count; ++I)
            {
                const auto& P = Parts[I];
                if (!P.Fixed() || P.Kind != EPart::Module || P.Id != I+1 || P.FloorId != 1 ||
                    P.Spec.Material != Block::Wood || P.Spec.Shape != (I && I < 4 ? EGHShape::Cube : EGHShape::Tile1))
                    return Fail(TEXT("拼装件身份异常"),P.Id);
            }
            if (Rev >= 5)
            {
                const auto& Top = Parts[4];
                if (Top.SupportCount() != 3 || Top.SupportAt(0) != 4 || Top.SupportAt(1) != 2 ||
                    Top.SupportAt(2) != 3 || Top.BrokenSupports.Num() != Rev-5 ||
                    !Parts[3].Supports(Top) || Parts[1].Supports(Top) != (Rev < 7) || Parts[2].Supports(Top) != (Rev < 6))
                    return Fail(TEXT("支点序号改变、断边或传力不一致"));
                if (Rev == 7)
                {
                    UE_LOG(LogTemp,Display,TEXT("NetworkMultiSupport OK player=%d builder=%d revision=7 parts=5 contacts=3 cuts=2,1 remaining=4 wood=%d"),
                        Player,int32(bBuilder),Used);
                    Run->Done = Now;
                    return false;
                }
            }
            Run->Checked = Rev;
            Run->Next = Now+.8;
        }
        if (!Rev)
        {
            if (!bBuilder && Pawn->HeldItem() != EGHHeldItem::Drill) Pawn->Equip(EGHHeldItem::Drill);
            if (bBuilder && Other->HeldItem() != EGHHeldItem::Drill) return false;
        }
        if (!bBuilder || Now < Run->Next) return false;
        FGHBuildRequest Request;
        FPiece Plan;
        if (Rev < 5)
        {
            FGHPartSpec Spec;
            Spec.Shape = Rev && Rev < 4 ? EGHShape::Cube : EGHShape::Tile1;
            Spec.Material = Block::Wood;
            const auto Preview = [&](FVector Eye,FVector Aim)
            {
                return Pawn->PreviewBuild(Eye,Aim,EPart::Module,0,Plan,Request,false,0,0,INDEX_NONE,0,nullptr,AutoLevel,Spec);
            };
            if (!Rev)
            {
                const FVector Mid = (Pawn->GetActorLocation()+Other->GetActorLocation())*.5;
                const FVector Up = (Mid-GH::Planet::HomeCenter).GetSafeNormal();
                const FVector Across = Up.Cross(Other->GetActorLocation()-Pawn->GetActorLocation()).GetSafeNormal();
                bool bFound = false;
                for (double Angle : {0.,180.,-30.,30.,-60.,60.})
                for (double Range : {300.,400.,500.,560.,600.,650.})
                {
                    if (bFound || Preview(Mid+Across.RotateAngleAxis(Angle,Up)*Range+Up*200.,-Up) != EPlacement::Ready ||
                        !Plan.GroundModule()) continue;
                    const auto Body = Plan.Floor.InverseTransformPosition(Pawn->GetActorLocation()+Pawn->GetActorUpVector()*50.);
                    if (Body.Z < 90.) continue;
                    Run->Axis = FMath::Abs(Body.X) < FMath::Abs(Body.Y) ? 0 : 1;
                    bFound = true;
                }
                if (!bFound) return Fail(TEXT("没有可见的地面落点"));
            }
            else
            {
                // 从两翼到中间放三块互不接触的方块，盖板瞄准最后一块。
                const auto& Floor = Parts[0].Floor;
                FVector Local(0.,0.,220.);
                Local[Run->Axis] = Rev == 1 ? -40. : Rev == 2 ? 40. : 0.;
                const auto Status = Preview(Floor.TransformPosition(Local),-Floor.GetUnitAxis(EAxis::Z));
                if (Status != EPlacement::Ready || (Rev < 4 ? Plan.HostId != 1 :
                    (Plan.HostId != 4 || Plan.LinkId != 2 || Plan.ExtraSupports != TArray<int32>{3})))
                    return Fail(TEXT("未自动贴合预期支点"),int32(Status));
            }
        }
        else
        {
            const auto& Floor = Parts[0].Floor;
            const auto Eye = Floor.TransformPosition(FVector(0.,0.,220.));
            const auto Aim = -Floor.GetUnitAxis(EAxis::Z);
            if (Rev == 5)
            {
                // 直接给真实场景视图稳定的瞄准射线，滚轮走正式输入路径。正向越过第三端，再反向选回。
                const auto View = GH::SlateTests::PlanetView();
                if (!View || !View->bWalking || !View->Camera.IsValid()) return false;
                if (!View->bBagOpen) View->ToggleBag();
                View->SelectAction(EGHBuildAction::StrikeJoint);
                const auto& Geometry = View->GetCachedGeometry();
                const FVector2D Center = Geometry.LocalToAbsolute(Geometry.GetLocalSize()*.5f);
                const auto Select = [&](float Delta,int32 Index,int32 Lower)
                {
                    if (Delta != 0.f)
                    {
                        const FPointerEvent Wheel(FSlateApplication::CursorPointerIndex,Center,Center,
                            TSet<FKey>{},EKeys::Invalid,Delta,FModifierKeysState());
                        if (!View->OnMouseWheel(Geometry,Wheel).IsEventHandled()) return false;
                    }
                    View->AimJoint(Eye,Aim);
                    return View->JointCount == 3 && View->JointIndex == Index && View->BuildPreview &&
                        View->BuildPreview->TargetId == 5 && View->BuildPreview->JointIndex == Index &&
                        View->BuildPreview->LowerId == Lower;
                };
                if (!Select(0.f,0,4) || !Select(1.f,1,2) || !Select(1.f,2,3) ||
                    !Select(1.f,0,4) || !Select(-1.f,2,3))
                    return Fail(TEXT("视图滚轮选择接面失败"),View->JointIndex);
                Request = View->BuildPreview.GetValue();
                UE_LOG(LogTemp,Display,TEXT("NetworkMultiSupport wheel player=%d indices=0,1,2,0,2 selected=3"),Player);
            }
            else
            {
                if (Pawn->PreviewJoint(Eye,Aim,2,Plan,Request) != EPlacement::BrokenJoint)
                    return Fail(TEXT("已断第三端不能再次敲击"));
                const auto Status = Pawn->PreviewJoint(Eye,Aim,1,Plan,Request);
                if (Status != EPlacement::Ready || Plan.Id != 5 || Request.JointIndex != 1 || Request.LowerId != 2)
                    return Fail(TEXT("无法选中对应接面"),int32(Status));
            }
        }
        Run->Pending = Pawn->SubmitBuild(Request);
        Run->Expected = Rev+1;
        return Run->Pending ? false : Fail(TEXT("未提交"));
    }));
    return true;
}
#endif
