#include "Building/GHConstructionTool.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/GHSlateTest.h"
#include "Tests/GHConstructionMeshChecks.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetCharacter.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBatchPlacementTest, "GalaxyHaven.Network.BatchPlacement",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHBatchPlacementTest::RunTest(const FString&)
{
    using namespace GH::Building;
    using namespace GH::SlateTests;
    UE_LOG(LogTemp,Display,TEXT("BatchPlacement mesh"));
    MeshChecks::Check(*this);
    // 拖动只允许终点变更，任何施工依据变更均须重新选取起点。
    FGHBuildRequest Begin;
    Begin.Action = EGHBuildAction::Place;
    Begin.Recipe = EGHBuildRecipe::Rectangle;
    Begin.ExpectedFloor = FVector(100,200,300);
    Begin.TargetId = 13;
    Begin.Revision = 8;
    auto Next = Begin;
    Next.EndOffset = FIntPoint(-1,-2);
    TestTrue(TEXT("反向拖选保留起点"), FBuildGesture::SameOrigin(Begin,Next));
    TestFalse(TEXT("反向拖选改变提交范围"), FPlacementSequence::SamePlacement(Begin,Next));
    Next = Begin;
    ++Next.Revision;
    TestFalse(TEXT("旧版本不能提交"), FBuildGesture::SameOrigin(Begin,Next));
    Next = Begin;
    ++Next.PreferredLevel;
    TestFalse(TEXT("切层不能复用预览"), FPlacementSequence::SamePlacement(Begin,Next));
    Next = Begin;
    Next.Recipe = EGHBuildRecipe::Line;
    TestFalse(TEXT("改施工方式终止旧选区"), FBuildGesture::SameOrigin(Begin,Next));
    Begin.Kind = uint8(EPart::Module);
    Begin.Recipe = EGHBuildRecipe::Single;
    Begin.Spec.Shape = EGHShape::ShortWall;
    Begin.Turns = 3;
    Begin.LocalCm = FIntVector(50,-100,160);
    Next = Begin;
    Next.Recipe = EGHBuildRecipe::Rectangle;
    Next.EndOffset = FIntPoint(-2,-1);
    TestTrue(TEXT("拖动沿用零件规格和朝向"), FBuildGesture::SameOrigin(Begin,Next));
    ++Next.Spec.Finish;
    TestFalse(TEXT("饰面变化取消原预览"),FBuildGesture::SameOrigin(Begin,Next));
    Next.Spec = Begin.Spec;
    Next.LocalCm.Z += 20;
    TestFalse(TEXT("对端抢占导致起点改变不能提交"),FBuildGesture::SameOrigin(Begin,Next));
    TestTrue(TEXT("地基铺面、墙沿边、装饰仅单件"),
        FBuildGesture::Drag(EPart::Foundation) == EGHBuildRecipe::Rectangle &&
        FBuildGesture::Drag(EPart::Wall) == EGHBuildRecipe::Line &&
        FBuildGesture::Drag(EPart::Decor) == EGHBuildRecipe::Single);
    TestFalse(TEXT("轻抖和缩放后的阈值不触发拖建"),
        FBuildGesture::Moved(FVector2D::ZeroVector,FVector2D(6,0),4.,1.5));
    TestTrue(TEXT("超出阈值开始投影"), FBuildGesture::Moved(FVector2D::ZeroVector,FVector2D(-7,0),4.,1.5));
    UE_LOG(LogTemp,Display,TEXT("BatchPlacement gestures"));
    struct FRun
    {
        double Start = FPlatformTime::Seconds();
        int32 Step = 0;
        int32 Inventory = 0;
        FVector2D A = FVector2D::ZeroVector, B = FVector2D::ZeroVector;
        FIntPoint End = FIntPoint::ZeroValue;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,Run]
    {
        if (FPlatformTime::Seconds() - Run->Start > 45.)
        {
            AddError(FString::Printf(TEXT("拖建输入超时，步骤 %d"),Run->Step));
            return true;
        }
        auto* World = GEngine->GameViewport->GetWorld();
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Pawn = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
        const auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        const auto* Bag = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
        const auto View = PlanetView();
        if (!View || !Pawn || !State || !Bag || !Bag->GetSnapshot().Revision || !State->IsBuildingReady() ||
            !View->bWalking || !View->HasKeyboardFocus() || !Pawn->GetCharacterMovement()->IsMovingOnGround())
            return false;
        auto& Slate = FSlateApplication::Get();
        const auto Window = Slate.FindWidgetWindow(View.ToSharedRef());
        if (!Window) return false;
        const auto Key = [](FKey K) { SendWalkKey(K,true); SendWalkKey(K,false); };
        const auto Left = EKeys::LeftMouseButton;
        const auto Press = [&](FVector2D Point,FKey Button,bool bDown)
        {
            auto Path = Slate.LocateWindowUnderMouse(Point,{Window.ToSharedRef()});
            const FPointerEvent Event(FSlateApplication::CursorPointerIndex, Point, Point,
                bDown ? TSet<FKey>{Button} : TSet<FKey>{}, Button, 0, {});
            if (bDown) Slate.RoutePointerDownEvent(Path,Event);
            else Slate.RoutePointerUpEvent(Path,Event);
        };
        const auto Move = [&](FVector2D Point, bool bDrag)
        {
            auto Path = Slate.LocateWindowUnderMouse(Point,{Window.ToSharedRef()});
            Slate.RoutePointerMoveEvent(Path,FPointerEvent(FSlateApplication::CursorPointerIndex,Point,
                bDrag ? Run->A : Point - FVector2D(1.,0.),bDrag ? TSet<FKey>{Left} : TSet<FKey>{},EKeys::Invalid,0,{}),false);
        };
        const auto& Geo = View->GetCachedGeometry();
        const auto Screen = [&](FVector2D UV){ return FVector2D(Geo.LocalToAbsolute(UV*FVector2D(Geo.GetLocalSize()))); };
        if (!Run->Step)
        {
            if (View->IsMouseLook()) Key(EKeys::P);
            Key(EKeys::Three);
            if (!TestTrue(TEXT("快捷栏进入地基工具"),View->bBuilding && View->Part == EPart::Foundation)) return true;
            Key(EKeys::Z);
            Key(EKeys::PageUp);
            if (!TestTrue(TEXT("地基直接拖动，无额外按键"), View->Part == EPart::Foundation &&
                View->ActionMode == EGHBuildAction::Place && !View->Construction.HasRecipe())) return true;
            ++Run->Step;
            return false;
        }
        if (Run->Step == 1)
        {
            const FModifierKeysState Shift(true,false,false,false,false,false,false,false,false);
            View->OnMouseWheel(Geo,FPointerEvent(0,Run->A,Run->A,{},EKeys::MouseScrollUp,1,Shift));
            ++Run->Step;
            return false;
        }
        if (Run->Step == 2)
        {
            // 同一帧用真实视口找两块相邻空地，以确定性的顺序排除山坡、角色与 UI。
            const auto Locate = [&]
            {
                for (double X : {.7,.3,.6,.4,.8,.2,.5})
                for (int32 Y = 0; Y <= 18; ++Y)
                {
                    Run->A = Screen({X,.27 + Y * .024});
                    FVector Eye, Aim;
                    if (!View->AimRay(Run->A,Eye,Aim)) continue;
                    TArray<FPiece> Parts;
                    FGHBuildRequest Candidate;
                    if (Pawn->PreviewBatch(Eye,Aim,Aim,EGHBuildRecipe::Rectangle,EPart::Foundation,0,AutoLevel,
                        Parts,Candidate,nullptr,View->Placement.LiftSteps) != EPlacement::Ready) continue;
                    for (const FVector2D Delta : {FVector2D(.23,0),FVector2D(-.23,0),FVector2D(0,.15),
                        FVector2D(0,-.15),FVector2D(.4,0),FVector2D(-.4,0),FVector2D(.12,.12),FVector2D(-.12,.12)})
                    {
                        FVector EndEye, EndAim;
                        Run->B = Run->A + Delta * FVector2D(Geo.GetLocalSize());
                        if (!View->AimRay(Run->B,EndEye,EndAim) || Pawn->PreviewBatch(Eye,Aim,EndAim,
                            EGHBuildRecipe::Rectangle,EPart::Foundation,0,AutoLevel,Parts,Candidate,nullptr,
                            View->Placement.LiftSteps) != EPlacement::Ready || Parts.Num()!=2) continue;
                        Run->End = Candidate.EndOffset;
                        return true;
                    }
                }
                return false;
            };
            if (!TestTrue(TEXT("找到双格矩形施工位置"), Locate())) return true;
            UE_LOG(LogTemp,Display,TEXT("BatchPlacement pair %s"),*Run->End.ToString());
            Run->Inventory = Bag->GetSnapshot().Revision;
            for (int32 I=0; I<4; ++I)
            {
                UE_LOG(LogTemp,Display,TEXT("BatchPlacement drag %d"),I);
                Move(Run->A,false);
                Press(Run->A,Left,true);
                Move(Run->B,true);
                View->Tick(Geo,FPlatformTime::Seconds(),0.f);
                if (!TestTrue(TEXT("鼠标移动保持起点和矩形预览"),View->StrokeStart && View->BuildPreview &&
                    View->BuildPreview->EndOffset == Run->End && !View->Placements.Pending())) return true;
                if (I==0) Key(EKeys::Escape);
                if (I==1)
                {
                    Press(Run->B,EKeys::RightMouseButton,true);
                    Press(Run->B,EKeys::RightMouseButton,false);
                }
                if (I==2) Key(EKeys::Tab);
                Press(Run->B,Left,false);
                if (I==2) Key(EKeys::Tab);
                if (I<3 && !TestTrue(TEXT("取消不提交"),!View->StrokeStart && !View->Placements.Pending() &&
                    Pawn->GetBuildReply().Operation == 0 && State->GetBuildRevision()==0)) return true;
            }
            if (!TestTrue(TEXT("松开只发一笔"), View->Placements.Pending()==1)) return true;
            ++Run->Step;
            return false;
        }
        const auto& Reply = Pawn->GetBuildReply();
        if (!Reply.Operation || View->Placements.Pending()) return false;
        const auto& Parts = State->GetHomePieces();
        if (!TestTrue(TEXT("一笔两基等高，库存无变化"),Reply.Action == EGHBuildAction::Place &&
            Reply.Result == EPlacement::Ready && Reply.Operation == 1 && !Reply.bReplay &&
            State->GetBuildRevision()==1 && Parts.Num()==2 && Parts[0].Fixed() && Parts[1].Fixed() &&
            FMath::Abs(Parts[0].Floor.InverseTransformPosition(Parts[1].Floor.GetLocation()).Z)<.01 &&
            Bag->GetSnapshot().Revision == Run->Inventory)) return true;
        Key(EKeys::Four);
        Key(EKeys::PageUp);
        if (!TestTrue(TEXT("PageUp 不切层不发操作"), View->Part == EPart::Wall &&
            !View->BuildPreview && !View->StrokeStart)) return true;
        Move(Run->A,false);
        Press(Run->A,EKeys::MiddleMouseButton,true);
        Press(Run->A,EKeys::MiddleMouseButton,false);
        if (!TestTrue(TEXT("中键采样地基，保留库存及原件"),View->Part==EPart::Foundation &&
            View->ActionMode==EGHBuildAction::Place && !View->Placements.Pending() &&
            Bag->GetSnapshot().Revision==Run->Inventory && State->GetBuildRevision()==1)) return true;
        Key(EKeys::Six);
        Key(EKeys::Z);
        if (!TestTrue(TEXT("切到立柱，旧键不改变选件"), View->Part == EPart::Post &&
            !View->Construction.HasRecipe() && !View->Placements.Pending())) return true;
        UE_LOG(LogTemp,Display,TEXT("NetworkBatchPlacement OK added=2 rev=1 cancelled=3"));
        return true;
    }));
    return true;
}

#endif
