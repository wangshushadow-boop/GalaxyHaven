#include "Building/GHPartShape.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/GHSlateTest.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/SGHHotbar.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Planet/GHPlanetCharacter.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHModuleFitTest, "GalaxyHaven.Network.ModuleFit",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHModuleFitTest::RunTest(const FString&)
{
    using namespace GH::Building;
    using namespace GH::Pack;
    using namespace GH::SlateTests;
    struct FRun
    {
        double Start = FPlatformTime::Seconds();
        double Next = 0.;
        int32 Step = 0;
        int32 Heading = 0;
        FVector2D Point = FVector2D::ZeroVector;
        GH::Inventory::FAmounts Amounts{};
        FGHPartSpec Spec;
        FTransform FirstPose;
    };
    const auto Run = MakeShared<FRun>();
    Run->Spec.Shape = EGHShape::Tile1;
    Run->Spec.Material = Block::Wood;

    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,Run]
    {
        const double Now = FPlatformTime::Seconds();
        if (Now - Run->Start > 48.)
        {
            AddError(FString::Printf(TEXT("组合放置超时，步骤 %d"),Run->Step));
            return true;
        }
        if (Now < Run->Next || FScreenshotRequest::IsScreenshotRequested()) return false;
        const auto Capture = [](const TCHAR* Phase)
        {
            FString Path;
            if (!FParse::Value(FCommandLine::Get(),TEXT("GHBuildFrames="),Path))
            {
                if (!FParse::Param(FCommandLine::Get(),TEXT("HomeScreenshots"))) return;
                Path = TEXT("ModuleFit");
            }
            FScreenshotRequest::RequestScreenshot(Path+TEXT("-")+Phase+TEXT(".png"),true,false);
        };
        auto* World = GEngine->GameViewport->GetWorld();
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
        const auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        const auto* Bag = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
        const auto View = PlanetView();
        if (!View || !View->Hotbar || !Pawn || !Bag || !State || !State->IsBuildingReady() ||
            !View->bWalking || !Pawn->GetCharacterMovement()->IsMovingOnGround() ||
            !Bag->GetSnapshot().Revision || View->Placements.Pending()) return false;
        const auto& Stock = Bag->GetSnapshot();
        const auto& Parts = State->GetHomePieces();
        auto& Slate = FSlateApplication::Get();
        const auto Window = Slate.FindWidgetWindow(View.ToSharedRef());
        if (!Window) return false;
        const auto Key = [](FKey K) { SendWalkKey(K,true); SendWalkKey(K,false); };
        const auto Center = [&](FName Tag) -> FVector2D
        {
            const auto Widget = FindWidget(View.ToSharedRef(),Tag);
            if (!Widget) return FVector2D::ZeroVector;
            const auto& Tile = Widget->GetCachedGeometry();
            return Tile.LocalToAbsolute(Tile.GetLocalSize() * .5f);
        };
        const FKey Left = EKeys::LeftMouseButton;
        const auto Press = [&](FVector2D Point, FKey KeyCode, bool bDown)
        {
            auto Path = Slate.LocateWindowUnderMouse(Point,{Window.ToSharedRef()});
            const FPointerEvent Event(FSlateApplication::CursorPointerIndex,Point,Point,
                bDown ? TSet<FKey>{KeyCode} : TSet<FKey>{},KeyCode,0,{});
            if (bDown) Slate.RoutePointerDownEvent(Path,Event);
            else Slate.RoutePointerUpEvent(Path,Event);
        };
        const auto Move = [&](FVector2D Point, bool bDown)
        {
            auto Path = Slate.LocateWindowUnderMouse(Point,{Window.ToSharedRef()});
            const FPointerEvent Event(FSlateApplication::CursorPointerIndex,Point,Point-FVector2D(1.,0.),
                bDown ? TSet<FKey>{Left} : TSet<FKey>{},EKeys::Invalid,0,{});
            Slate.RoutePointerMoveEvent(Path,Event,false);
        };
        const auto Click = [&](FKey Button)
        {
            Move(Run->Point,false);
            Press(Run->Point,Button,true);
            Press(Run->Point,Button,false);
        };
        const auto& Geo = View->GetCachedGeometry();
        const auto Screen = [&](double X,double Y){ return FVector2D(Geo.LocalToAbsolute(
            FVector2D(X,Y)*FVector2D(Geo.GetLocalSize()))); };
        // 用真实射线挑选朝上可见的面，宿主命中同时检验复制后的可碰撞实体。
        const auto Locate = [&](int32 Host)
        {
            for (int32 I = 0; I < 36; ++I)
            for (int32 J = 0; J < 25; ++J)
            {
                const auto Point = Screen(.5 + (I%2 ? 1. : -1.) * (I/2)*.018,.32+J*.017);
                FVector Eye,Aim;
                if (!View->AimRay(Point,Eye,Aim)) continue;
                FPiece Plan;
                FGHBuildRequest Preview;
                if (Host == 0)
                {
                    if (Pawn->PreviewBuild(Eye,Aim,EPart::Foundation,0,Plan,Preview,!View->SnapHeld()) != EPlacement::Ready ||
                        Plan.Floor.InverseTransformPosition(Eye).Z < 150 ||
                        Plan.Floor.InverseTransformPosition(Pawn->GetActorLocation()+Pawn->GetActorUpVector()*50).Z < 80)
                        continue;
                }
                else if (Pawn->PreviewBuild(Eye,Aim,EPart::Module,0,Plan,Preview,false,0,0,INDEX_NONE,0,
                    nullptr,AutoLevel,Run->Spec) != EPlacement::Ready || Plan.HostId != Host ||
                    Plan.LocalCm.Z <= Parts.Last().LocalCm.Z) continue;
                Run->Point = Point;
                return true;
            }
            return false;
        };
        const auto Charged = [&](int32 Placed, bool bSwapped)
        {
            auto Stone = Run->Spec;
            Stone.Material = Block::Stone;
            GH::Inventory::FAmounts WoodPrice{}, StonePrice{};
            Module::GetIngredients(Run->Spec,WoodPrice);
            Module::GetIngredients(Stone,StonePrice);
            for (int32 I = 0; I < GH::Inventory::ResourceCount; ++I)
                if (Stock.Quantity(I) != Run->Amounts[I]-Placed*WoodPrice[I]-int32(bSwapped)*StonePrice[I])
                    return false;
            return true;
        };
        switch (Run->Step)
        {
        case 0:
            if (!View->HasKeyboardFocus()) return false;
            if (View->IsMouseLook()) Key(EKeys::P);
            Key(EKeys::Three);
            View->RotateView(FVector2D(0.,90.));
            break;
        case 1:
            if (!Locate(0))
            {
                if (++Run->Heading >= 12)
                {
                    AddError(TEXT("未找到能看清上表面的地基位置"));
                    return true;
                }
                View->RotateView(FVector2D(UE_PI/(.006*6.),0.));
                Run->Next = Now+.2;
                return false;
            }
            Click(Left);
            if (!TestTrue(TEXT("单击提交地基"),View->Placements.Pending() != 0)) return true;
            break;
        case 2:
            if (!TestTrue(TEXT("一块地基"),Parts.Num() == 1 && Parts[0].Fixed())) return true;
            for (int32 I = 0; I < GH::Inventory::ResourceCount; ++I) Run->Amounts[I] = Stock.Quantity(I);
            Key(EKeys::Tab);
            Capture(TEXT("Pack"));
            break;
        case 3:
        {
            const int32 Index = Stock.Layout.Slots.IndexOfByPredicate([](const FGHBagSlot& Slot)
            { return Slot.Item() == EEntry::Wood && Slot.Count; });
            if (!TestTrue(TEXT("从木材格展开形状"),ClickButton(*FString::Printf(TEXT("Shape%d"),Index)))) return true;
            Capture(TEXT("Shapes"));
            break;
        }
        case 4:
            if (!TestTrue(TEXT("点击小板规格"),ClickButton(*FString::Printf(TEXT("PartShape%d"),int32(Run->Spec.Shape))) &&
                View->Hotbar->Selection(EEntry::Wood).Spec == Run->Spec)) return true;
            break;
        case 5:
        {
            const auto Wood = Center("PackResource0");
            Press(Wood,Left,true);
            Press(Center("Hotbar1"),Left,false);
            if (!TestTrue(TEXT("背包绑定不扣料"),View->Hotbar->Get(0).Spec == Run->Spec &&
                Charged(0,false) && Parts.Num() == 1)) return true;
            Press(Wood,Left,true);
            Move(Screen(.01,.5),true);
            if (!TestTrue(TEXT("材料拖出背包后显示建造预览"),View->bPulling)) return true;
            if (!TestTrue(TEXT("在地基上表面找到可施工位置"),Locate(Parts[0].Id))) return true;
            Move(Run->Point,true);
            View->Tick(Geo,Now,0.f);
            if (!TestTrue(TEXT("预览保留规格且未扣料"),View->BuildPreview && View->BuildPreview->Spec == Run->Spec &&
                Charged(0,false))) return true;
            Capture(TEXT("Drop"));
            break;
        }
        case 6:
            Press(Run->Point,Left,false);
            if (!TestTrue(TEXT("拖放提交单件"),!View->bBagOpen && View->Placements.Pending())) return true;
            break;
        case 7:
            if (!TestTrue(TEXT("第一件依附地基"),Parts.Num() == 2 && Parts[1].Fixed() &&
                Parts[1].Spec == Run->Spec && Parts[1].HostId == Parts[0].Id)) return true;
            if (!Charged(1,false)) return false;
            Run->FirstPose = Parts[1].Pose();
            Key(EKeys::Four);
            Key(EKeys::One);
            if (!TestTrue(TEXT("重选快捷格后命中第一件"),View->Part == EPart::Module && View->PartSpec == Run->Spec &&
                Locate(Parts[1].Id))) return true;
            Click(Left);
            if (!TestTrue(TEXT("提交相连第二件"),View->Placements.Pending() != 0)) return true;
            break;
        case 8:
            if (!TestTrue(TEXT("板面严密相接、宿主正确"),Parts.Num() == 3 && Parts[2].Fixed() &&
                Parts[2].HostId == Parts[1].Id && Parts[2].LocalCm-Parts[1].LocalCm == FIntVector(0,0,20))) return true;
            if (!Charged(2,false)) return false;
            if (!TestTrue(TEXT("开启换料"),ClickButton("MaterialSwap"))) return true;
            break;
        case 9:
            if (!TestTrue(TEXT("选择石材"),ClickButton("ModuleMaterial") && View->PartSpec.Material == Block::Stone &&
                View->ActionMode == EGHBuildAction::MaterialSwap)) return true;
            break;
        case 10:
            if (!TestTrue(TEXT("命中第二件实体"),Locate(Parts[2].Id))) return true;
            Move(Run->Point,false);
            View->Tick(Geo,Now,0.f);
            Capture(TEXT("Swap"));
            break;
        case 11:
            Click(Left);
            if (!TestTrue(TEXT("确认换材"),View->Placements.Pending() != 0)) return true;
            break;
        case 12:
            if (!TestTrue(TEXT("原位换料，结构与其余件不变"),Parts.Num() == 3 && Parts[2].Fixed() &&
                Parts[2].HostId == Parts[1].Id && Parts[2].Spec.Material == Block::Stone &&
                Parts[2].Spec.Shape == Run->Spec.Shape && Parts[1].Pose().Equals(Run->FirstPose,.01) &&
                Parts[1].Spec == Run->Spec)) return true;
            if (!Charged(2,true)) return false;
            Key(EKeys::Four);
            Click(EKeys::MiddleMouseButton);
            if (!TestTrue(TEXT("中键读取换料后的规格，不消耗库存"),View->Part == EPart::Module &&
                View->PartSpec == Parts[2].Spec && View->ActionMode == EGHBuildAction::Place &&
                !View->Placements.Pending() && State->GetBuildRevision() == 4 && Charged(2,true))) return true;
            Capture(TEXT("Final"));
            break;
        case 13:
            Key(EKeys::Six);
            break;
        case 14:
            if (!TestTrue(TEXT("边中柱手选接点不自动施工"),ClickButton("BuildAnchor6") &&
                View->Placement.PreferredSlot == 6 && !View->Placements.Pending())) return true;
            if (!TestTrue(TEXT("切换到另一个角，中心键恢复自动选点"),ClickButton("BuildAnchor3") &&
                View->Placement.PreferredSlot == 3 && ClickButton("BuildAnchor8") &&
                View->Placement.PreferredSlot == INDEX_NONE && State->GetBuildRevision() == 4 && Charged(2,true))) return true;
            UE_LOG(LogTemp,Display,TEXT("NetworkModuleFit OK count=3 rev=4"));
            return true;
        }
        Run->Next = Now+.16;
        ++Run->Step;
        return false;
    }));
    return true;
}
#endif
