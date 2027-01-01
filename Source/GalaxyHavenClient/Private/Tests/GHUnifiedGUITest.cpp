#include "Tests/GHStockUITest.h"
#include "Building/GHBuildGesture.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/GHPoseReady.h"
#include "Tests/GHCampTest.h"
#include "UI/Journey/GHCampWidgets.h"
#include "UI/Building/SGHBlueprintPanel.h"
#include "Building/GHBlueprintComponent.h"
#include "Components/LineBatchComponent.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/SViewport.h"
#include "Tests/AutomationCommon.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHPlanetCharacter.h"
#include "UI/Settings/SGHSettingsMenu.h"
#include "UnrealClient.h"

bool FGHStockUITestRun::Start(FAutomationTestBase& Test,const TCHAR* Scenario)
{
    auto Run = MakeShared<FGHStockUITestRun>();
    Run->Case = Scenario;
    if (Run->Case == TEXT("UnifiedGUI")) FParse::Value(FCommandLine::Get(),TEXT("GHBuildFrames="),Run->Frames);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run,&Test]{ return Run->Tick(Test); }));
    return true;
}

bool FGHStockUITestRun::Tick(FAutomationTestBase& Test)
{
    using namespace GH::Building;
    using namespace GH::SlateTests;
    const auto Fail = [&](const TCHAR* Why)
    {
        Test.AddError(FString::Printf(TEXT("%s 第 %d 步，%s"),*Case,Step,Why));
        return true;
    };
    const double Now = FPlatformTime::Seconds();
    if (Now-Begin > 125.) return Fail(TEXT("等待场景或交互回执超时"));
    if (Now < Next || FScreenshotRequest::IsScreenshotRequested()) return false;
    auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
    auto* PC = World ? World->GetFirstPlayerController() : nullptr;
    auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
    auto* Bag = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
    const auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
    const auto View = PlanetView();
    if (!View || !View->Camera.OnSurface() || !View->Hotbar || !Pawn || !Pawn->GetPlayerState() || !Bag ||
        !Bag->GetSnapshot().Revision || !State || !State->Planet().Structures().IsReady() ||
        !Pawn->GetCharacterMovement()->IsMovingOnGround()) return false;
    const auto& Stock = Bag->GetSnapshot();
    const auto& Parts = State->Planet().Structures().Pieces();
    const auto Rev = State->Planet().Structures().Revision();
    const bool bHouse = Case == TEXT("StockHouse");
    const bool bGUI = Case == TEXT("UnifiedGUI");
    const bool bBar = Case == TEXT("Hotbar");
    const bool bPack = Case == TEXT("FieldPack");
    const bool bBatch = Case == TEXT("BatchPlacement");
    const bool bContinue = Case == TEXT("ContinuousPlacement");
    // 只在开局分配角色。观察端完成检查后允许先退出，不让已确认的施工者重新等待队友。
    if (!Step && (bHouse || bGUI || bBar))
    {
        AGHPlanetCharacter* Peer = nullptr;
        for (auto* P : TActorRange<AGHPlanetCharacter>(World))
            if (P->GetLocalRole() == ROLE_SimulatedProxy) Peer = P;
        if (!Peer || !Peer->GetPlayerState()) return false;
        if (Peer->GetPlayerState()->GetPlayerId() < Pawn->GetPlayerState()->GetPlayerId()) Player = 2;
    }
    const int32 Available = Stock.StockCount(1,EGHShape::Cube);
    const bool bObserver = Player == 2 && !bBar && !bHouse;
    const auto Key = [](FKey K){ SendWalkKey(K,true); SendWalkKey(K,false); };
    auto& Slate = FSlateApplication::Get();
    const auto Window = Slate.FindWidgetWindow(View.ToSharedRef());
    if (!Window) return false;
    const auto Left = EKeys::LeftMouseButton;
    const auto Move = [&](FVector2D Point,bool Held)
    {
        auto Path = Slate.LocateWindowUnderMouse(Point,{Window.ToSharedRef()});
        Slate.RoutePointerMoveEvent(Path,FPointerEvent(FSlateApplication::CursorPointerIndex,Point,
            Held ? A : Point-FVector2D(1,0), Held ? TSet<FKey>{Left} : TSet<FKey>{},EKeys::Invalid,0,{}),false);
    };
    const auto Press = [&](FVector2D Point,bool Down,FKey Button = EKeys::LeftMouseButton)
    {
        auto Path = Slate.LocateWindowUnderMouse(Point,{Window.ToSharedRef()});
        const FPointerEvent Event(FSlateApplication::CursorPointerIndex,Point,Point,
            Down ? TSet<FKey>{Button} : TSet<FKey>{},Button,0,{});
        if (Down) Slate.RoutePointerDownEvent(Path,Event);
        else Slate.RoutePointerUpEvent(Path,Event);
    };
    const auto TurnOutsidePanel = [&]
    {
        const bool bBag = View->Modes.BagOpen();
        const auto& Geo = View->GetCachedGeometry();
        FVector2D Point = Geo.LocalToAbsolute(FVector2D(Geo.GetLocalSize())*FVector2D(.1,.4));
        if (bBag)
        {
            const auto BagWindow = FindWidget(View.ToSharedRef(),"BagWindow");
            if (!BagWindow) return false;
            if (BagWindow->GetCachedGeometry().IsUnderLocation(Point))
                Point = Geo.LocalToAbsolute(FVector2D(Geo.GetLocalSize())*FVector2D(.9,.4));
            if (BagWindow->GetCachedGeometry().IsUnderLocation(Point)) return false;
        }
        const auto Drag = [&](FVector2D From,FVector2D To)
        {
            auto Path = Slate.LocateWindowUnderMouse(To,{Window.ToSharedRef()});
            Slate.RoutePointerMoveEvent(Path,FPointerEvent(FSlateApplication::CursorPointerIndex,To,From,
                TSet<FKey>{EKeys::RightMouseButton},EKeys::Invalid,0,{}),false);
        };
        const FVector2D End = Point + FVector2D(24,0);
        const FVector Before = View->Camera.Forward();
        if (bGUI && Step == 4)
        {
            // 材料页外的右键只临时捕获，改绑成滚轮后同一条事件也要完成释放。
            auto* Settings = View->Preferences;
            const FInputChord Right(EKeys::RightMouseButton);
            const int32 Slot = Settings->Conflict(Right);
            if (View->Blueprints->OverPanel(Point) || !Settings->Bind(Slot,FInputChord(EKeys::MouseScrollUp))) return false;
            const auto Path = Slate.LocateWindowUnderMouse(Point,{Window.ToSharedRef()});
            const auto Reply = Slate.RouteMouseWheelOrGestureEvent(Path,FPointerEvent(FSlateApplication::CursorPointerIndex,
                Point,Point,{},EKeys::MouseWheelAxis,1.f,{}));
            if (!Settings->Bind(Slot,Right) || !Reply.IsEventHandled() || View->HasMouseCapture() || View->Camera.Controls.IsOrbiting())
                return false;
        }
        Press(Point,true,EKeys::RightMouseButton);
        Drag(Point,End);
        const bool bTurning = View->Camera.Controls.IsOrbiting() && !View->PointerInput.IsPressed() && View->HasMouseCapture() &&
            View->GetCursor() == EMouseCursor::Default && !View->Camera.Forward().Equals(Before);
        Drag(End,Point);
        Press(Point,false,EKeys::RightMouseButton);
        return bTurning && !View->Camera.Controls.IsOrbiting() && !View->HasMouseCapture() && !View->IsMouseLook() &&
            View->GetCursor() == EMouseCursor::Default && !View->Modes.Building() &&
            (bBag ? View->Modes.BagOpen() : View->Blueprints->Browsing());
    };
    const auto Center = [&](FName Name) -> FVector2D
    {
        const auto Widget = FindWidget(View.ToSharedRef(),Name);
        if (!Widget) return FVector2D::ZeroVector;
        const auto& Geo = Widget->GetCachedGeometry();
        return Geo.LocalToAbsolute(Geo.GetLocalSize()*.5f);
    };
    const auto Capture = [&](const TCHAR* Phase)
    {
        if (!Frames.IsEmpty() && Player == 1) FScreenshotRequest::RequestScreenshot(Frames+TEXT("-")+Phase+TEXT(".png"),true,false);
    };
    const auto Advance = [&](int32 To)
    {
        Step = To;
        Next = Now+.16;
        return false;
    };
    switch (Step)
    {
    case 0:
        if (!View->HasKeyboardFocus()) return false;
        StockBefore = Available;
        if (bObserver) return Advance(20);
        if (bHouse)
        {
            if (Available || Stock.Quantity(GH::Inventory::Wood)!=5) return Fail(TEXT("普通开局应为 5 份木料且无成品"));
            if (Player == 2 && !Rev) return false;
            if (Rev != Player-1) return Fail(TEXT("普通开局的两人首笔顺序错误"));
            Revision = Rev;
            Existing = Parts.Num();
            Key(EKeys::J);
            return Advance(1);
        }
        SendWalkKey(EKeys::A,true);
        Key(EKeys::B);
        if (!View->Walk.HeldKeys.Contains(EKeys::A)) return Fail(TEXT("打开建造栏打断了行走"));
        SendWalkKey(EKeys::A,false);
        if (View->Walk.HeldKeys.Contains(EKeys::A)) return Fail(TEXT("打开建造栏后未收到移动松键"));
        return Advance(4);
    case 1:
        if (!ClickButton("StockMax")) return false;
        return Advance(2);
    case 2:
    {
        const auto Craft = FindWidget(View.ToSharedRef(),"StockCraft");
        if (!Craft || !Craft->IsEnabled()) return false;
        auto* Journal = PC->FindComponentByClass<UGHJourney>();
        if (!Journal) return Fail(TEXT("缺少营地组件"));
        GH::Camp::FVisit Old{Journal, FGHActorIntent(*Pawn)};
        ++Old.Actor.Control;
        if (!GH::Camp::RejectsStaleClick(GH::Camp::StockBench(Old, Bag), "StockCraft", *Journal))
            return Fail(TEXT("重控后旧工作台仍能提交方材加工"));
        if (!ClickButton("StockCraft")) return false;
        return Advance(3);
    }
    case 3:
        if (Available < 1) return false;
        if (Available != 5 || Stock.Quantity(GH::Inventory::Wood) != 0)
            return Fail(TEXT("营地加工数量与开局木料不符"));
        StockBefore = Available;
        Key(EKeys::B);
        return Advance(4);
    case 4:
        if (!View->Blueprints->Browsing() || View->Modes.BagOpen() || View->Modes.CampOpen() ||
            !FindWidget(View->Blueprints.ToSharedRef(),"BuildMaterials") || View->Modes.Building() ||
            View->Construction.Shown() || View->Blueprints->Aiming() || Pawn->Hands().IsCarrying()) return Fail(TEXT("B 应只打开材料页"));
        if (FindWidget(View->Blueprints.ToSharedRef(),"StockMaterial1").IsValid() !=
            Module::Catalog().ContainsByPredicate([&Stock](const auto& Def){ return Stock.StockCount(1,Def.Shape) > 0; }))
            return Fail(TEXT("木材格与建材仓库存不符"));
        if (!TurnOutsidePanel()) return Fail(TEXT("材料页外右键转镜应保留目录和光标"));
        Capture(TEXT("stock"));
        return Advance(bGUI ? 87 : 5);
    case 87:
        if (!ClickButton("BuildCatalogDismantle") || View->BlueprintActive() ||
            View->Modes.Action() != EGHBuildAction::Dismantle || View->IsMouseLook())
            return Fail(TEXT("材料页应能直接切换到拆除工具"));
        return Advance(88);
    case 88:
    {
        const auto& Geo = View->GetCachedGeometry();
        const auto Point = Geo.LocalToAbsolute(Geo.GetLocalSize()*.5f);
        const FKey Right = EKeys::RightMouseButton;
        // 施工工具仍在手上时，全景拖动也应优先交给相机。
        View->ToggleLanding();
        const auto Orbit = PC->GetViewTarget()->GetActorQuat();
        A = Point;
        B = A + FVector2D(32,0);
        Press(A,true);
        Move(B,true);
        Press(B,false);
        if (View->Camera.OnSurface() || Orbit.Equals(PC->GetViewTarget()->GetActorQuat()))
            return Fail(TEXT("拆除工具拦截了全景拖动"));
        View->ToggleLanding();
        View->UpdateFollowCamera(2.);
        const auto Before = PC->GetViewTarget()->GetActorTransform();
        Press(Point,true,Right);
        Press(Point,false,Right);
        if (!View->Modes.Building() || View->HasMouseCapture()) return Fail(TEXT("右键单击不应退出施工或保留捕获"));
        Press(Point,true,Right);
        if (!View->Camera.Controls.IsOrbiting() || !View->HasMouseCapture()) return Fail(TEXT("施工右键未接管转镜"));
        SendWalkKey(EKeys::W,true);
        if (!View->Walk.HeldKeys.Contains(EKeys::W)) return Fail(TEXT("施工转镜期间无法行走"));
        SendWalkKey(EKeys::W,false);
        View->RotateView(FVector2D(0,55));
        View->ZoomCamera(1.);
        View->UpdateFollowCamera(.05);
        Press(Point,false,Right);
        const auto Moved = PC->GetViewTarget()->GetActorTransform();
        if (View->HasMouseCapture() || Before.GetRotation().Equals(Moved.GetRotation()))
            return Fail(TEXT("施工转镜未生效或未归还光标"));
        Key(EKeys::Home);
        View->UpdateFollowCamera(2.);
        if (!Before.Equals(PC->GetViewTarget()->GetActorTransform(),.05)) return Fail(TEXT("Home 未复位跟随机位"));
        View->RotateView(FVector2D(0,55));
        Key(EKeys::V);
        View->UpdateFollowCamera(2.);
        if (!View->Camera.OnSurface() || View->Camera.NearView() || !View->Modes.Building())
            return Fail(TEXT("施工中按 V 应沿用跟随镜头拉远查看整星"));
        Key(EKeys::Home);
        View->UpdateFollowCamera(2.);
        if (!View->Camera.OnSurface() || !Before.Equals(PC->GetViewTarget()->GetActorTransform(),.05))
            return Fail(TEXT("整星观察后 Home 未复位跟随机位"));
        return Advance(89);
    }
    case 89:
        if (View->IsMouseLook() || View->Modes.Action() != EGHBuildAction::Dismantle)
            return Fail(TEXT("返回施工后应保留光标和拆除工具"));
        Key(EKeys::Escape);
        if (View->Modes.Building() || Rev || Available != StockBefore || View->Placements.Pending())
            return Fail(TEXT("退出拆除时误提交或未退出"));
        Key(EKeys::B);
        return Advance(5);
    case 5:
        if (Available > 0)
        {
            SendWalkKey(EKeys::D,true);
            const bool bClicked = ClickButton("StockMaterial1");
            const bool bMoving = View->Walk.HeldKeys.Contains(EKeys::D);
            SendWalkKey(EKeys::D,false);
            if (!bClicked || !bMoving || !View->Blueprints->Browsing() || View->Modes.Building())
                return Fail(TEXT("单击材料不得打断行走或开始施工"));
        }
        if (bGUI && Available > 0)
        {
            A = Center("StockMaterial1");
            const auto& Geo = View->GetCachedGeometry();
            B = Geo.LocalToAbsolute(FVector2D(Geo.GetLocalSize())*FVector2D(.1,.4));
            Move(A,false);
            Press(A,true);
            Move(B,true);
            Key(EKeys::Escape);
            Press(B,false);
            if (!View->Blueprints->Browsing() || View->Blueprints->Typing())
                return Fail(TEXT("Esc 应只取消材料拖拽"));
            Move(A,false);
            Press(A,true);
            Move(B,true);
            Press(B,false);
            return Advance(85);
        }
        return Advance(86);
    case 85:
        if (!FindWidget(View.ToSharedRef(),"StockDropCount") || !View->Blueprints->Typing() ||
            !ClickButton("StockDropCancel")) return Fail(TEXT("拖出材料应先选择丢下数量并允许取消"));
        return Advance(90);
    case 90:
        Move(A,false);
        Press(A,true);
        Move(B,true);
        Press(B,false);
        return Advance(91);
    case 91:
        Press(B,true);
        Press(B,false);
        if (!View->Blueprints->Typing() || !View->HasKeyboardFocus()) return Fail(TEXT("点击场景后数量选择状态错误"));
        Key(EKeys::Escape);
        if (!View->Blueprints->Browsing() || View->Blueprints->Typing()) return Fail(TEXT("失焦后 Esc 应只关闭数量选择"));
        return Advance(86);
    case 86:
        if (View->Blueprints->Typing() || View->Modes.Building() || Available != StockBefore ||
            !ClickButton("BuildSets")) return Fail(TEXT("材料页误扣库存或无法切换至构件页"));
        return Advance(6);
    case 6:
        for (const FName Tag : {FName("BuildPart20"),FName("BuildPart100"),FName("BuildPart200"),FName("BuildPart400"),
            FName("BuildPreset0"),FName("BuildPreset1"),FName("BuildPreset2"),FName("BlueprintRecord"),FName("BuildCatalogDismantle")})
            if (!FindWidget(View->Blueprints.ToSharedRef(),Tag)) return Fail(TEXT("构件列表缺少内置构件或新建入口"));
        if (!TurnOutsidePanel()) return Fail(TEXT("构件页外右键转镜应保留目录和光标"));
        SendWalkKey(EKeys::D,true);
        if (!View->Walk.HeldKeys.Contains(EKeys::D)) return Fail(TEXT("构件页拦截了移动键"));
        SendWalkKey(EKeys::D,false);
        Key(EKeys::Tab);
        return Advance(7);
    case 7:
        if (!View->Modes.BagOpen() || View->BlueprintActive() || FindWidget(View.ToSharedRef(),"BagTab4"))
            return Fail(TEXT("背包与建造目录未分离"));
        if (!TurnOutsidePanel()) return Fail(TEXT("背包外右键转镜应保留背包和光标"));
        Key(EKeys::I);
        if (View->Modes.BagOpen()) return Fail(TEXT("I 未关闭背包"));
        if (bGUI)
        {
            const auto Side = EKeys::ThumbMouseButton;
            const int32 Slot = View->Preferences->Conflict(FInputChord(EKeys::I));
            if (!View->Preferences->Bind(Slot,FInputChord(Side))) return Fail(TEXT("背包侧键绑定失败"));
            Press(B,true,Side);
            Press(B,false,Side);
            return Advance(92);
        }
        if (bPack)
        {
            Key(EKeys::J);
            if (!View->Modes.CampOpen() || !FindWidget(View.ToSharedRef(), "CampClose"))
                return Fail(TEXT("未打开营地"));
            Key(EKeys::Escape);
            if (View->Modes.CampOpen() || FindWidget(View.ToSharedRef(), "CampClose") ||
                FindWidget(View.ToSharedRef(), "StockCraft")) return Fail(TEXT("关闭营地后仍保留操作控件"));
            if (Rev || Available != StockBefore) return Fail(TEXT("关闭面板时发生了施工"));
            Key(EKeys::Tab);
            return Advance(70);
        }
        Key(EKeys::B);
        return Advance(8);
    case 92:
    {
        if (!View->Modes.BagOpen()) return Fail(TEXT("侧键未打开背包"));
        const FVector2D SlotPoint = Center("PackResource0");
        Press(SlotPoint,true,EKeys::ThumbMouseButton);
        Press(SlotPoint,false,EKeys::ThumbMouseButton);
        const int32 Slot = View->Preferences->Conflict(FInputChord(EKeys::ThumbMouseButton));
        if (View->Modes.BagOpen() || !View->Preferences->Bind(Slot,FInputChord(EKeys::I)))
            return Fail(TEXT("背包内侧键未关闭背包或恢复绑定失败"));
        Key(EKeys::B);
        return Advance(8);
    }
    case 70:
    {
        const auto WindowBox = FindWidget(View.ToSharedRef(),"BagWindow");
        if (!WindowBox || !FindWidget(View.ToSharedRef(),"PackResource0")) return Fail(TEXT("未找到木料格"));
        const auto& Geo = View->GetCachedGeometry();
        A = Center("PackResource0");
        B = Geo.LocalToAbsolute(FVector2D(Geo.GetLocalSize())*FVector2D(.08,.44));
        if (WindowBox->GetCachedGeometry().IsUnderLocation(B))
            B = Geo.LocalToAbsolute(FVector2D(Geo.GetLocalSize())*FVector2D(.92,.44));
        if (WindowBox->GetCachedGeometry().IsUnderLocation(B)) return Fail(TEXT("未找到背包外的拖放目标"));
        Move(A,false);
        Press(A,true);
        if (!View->EntryDrag().Pressed() || View->EntryDrag().Item != GH::Pack::EEntry::Wood) return Fail(TEXT("未按住原料"));
        Move(B,true);
        if (View->EntryDrag().Pulling() || View->Construction.Shown()) return Fail(TEXT("拖原料直接生成施工预览"));
        Press(B,false);
        if (View->EntryDrag().Pressed() || View->Placements.Pending() || View->Modes.Building() || Rev || StockBefore != Available)
            return Fail(TEXT("拖原料触发误施工"));
        return Advance(71);
    }
    case 71:
        A = Center("PackFill");
        B = Center("Hotbar9");
        Move(A,false);
        Press(A,true);
        Move(B,true);
        Press(B,false);
        if (View->Hotbar->Model().Get(8).Item != GH::Pack::EEntry::Fill || !View->Modes.BagOpen() || Rev || StockBefore != Available)
            return Fail(TEXT("工具快捷格绑定失败"));
        Key(EKeys::I);
        return Advance(21);
    case 8:
        if (!ClickButton("BuildSets")) return Fail(TEXT("无法打开构件列表"));
        return Advance(80);
    case 80:
        if (!ClickButton("BuildPreset1",EKeys::RightMouseButton) || View->IsMouseLook() || View->Camera.Controls.IsOrbiting())
            return Fail(TEXT("右键门框应只打开材质选择"));
        return Advance(81);
    case 81:
        if (!TurnOutsidePanel() || !ClickButton("BuildMaterial2") || !View->Blueprints->Browsing() || View->Modes.Building() ||
            View->Placements.Pending() || Available != StockBefore)
            return Fail(TEXT("更换材质不应进入预览或扣料"));
        return Advance(bBar ? 82 : 83);
    case 83:
        if (!ClickButton("BuildPart20") || !View->Modes.Placing() ||
            View->Construction.Part() != GH::Pack::FBinding::Stock(1,EGHShape::Cube).Spec || View->BlueprintActive())
            return Fail(TEXT("选择单位方块未进入预览，或方块材质受门框换材影响"));
        return Advance(9);
    case 82:
        A = Center(Player == 1 ? "BuildPart100" : "BuildPart400");
        B = Center("Hotbar8");
        Move(A,false);
        Press(A,true);
        Move(B,true);
        Press(B,false);
        if (View->Hotbar->Model().Get(7) != GH::Pack::FBinding::Stock(1,Player == 1 ? EGHShape::Rod1 : EGHShape::Rod4))
            return Fail(TEXT("拖动到第八格未保留材质和规格"));
        A = Center("HotbarToggle");
        if (!ClickButton("HotbarToggle")) return Fail(TEXT("快捷栏无法收起"));
        return Advance(93);
    case 93:
    {
        auto& Bar = View->Hotbar->Model();
        const auto Choice = Bar.Get(7);
        if (!Bar.IsHidden() || View->Hotbar->PointAt(B,Choice) || !A.Equals(Center("HotbarToggle"),1.))
            return Fail(TEXT("收起快捷栏后旧格仍可绑定或按钮发生位移"));
        if (View->IsWorldPoint(A) || !View->Hotbar->PointAt(A,Choice) || Bar.CanDropHere())
            return Fail(TEXT("折叠按钮不应穿透场景或接受绑定"));
        Bar.ClearTarget();
        Key(EKeys::Eight);
        if (View->BlueprintActive() || !View->Modes.Building() || View->Construction.Part() != Choice.Spec || Rev || Available != StockBefore)
            return Fail(TEXT("隐藏快捷栏时按 8 未仅切换到相应方材"));
        GH::PoseTests::CaptureFrame(TEXT("HotbarHidden"),true);
        return Advance(94);
    }
    case 94:
        if (!View->IsWorldPoint(B) || !ClickButton("HotbarToggle")) return Fail(TEXT("隐藏区域拦截场景输入或无法展开"));
        GH::PoseTests::CaptureFrame(TEXT("HotbarVisible"),true);
        return Advance(95);
    case 95:
        if (!View->Hotbar->Contains(B) || View->IsWorldPoint(B) ||
            View->Construction.Part() != View->Hotbar->Model().Get(7).Spec || View->Placements.Pending())
            return Fail(TEXT("展开后快捷格未恢复或误触发施工"));
        UE_LOG(LogTemp,Display,TEXT("NetworkHotbar OK slot8=%s"),Player == 1 ? TEXT("Rod1") : TEXT("Rod4"));
        return true;
    case 9:
        if (!View->Construction.Alignment.Expanded())
        {
            if (!ClickButton("BuildTools")) return Fail(TEXT("无法展开建造工具"));
            return Advance(9);
        }
        if (bGUI)
        {
            if (!ClickButton("BuildSpan") || View->Construction.Alignment.Mode() != EGHBuildPattern::Span)
                return Fail(TEXT("两点搭接入口不可用"));
            return Advance(30);
        }
        if (bBatch)
        {
            if (!ClickButton("BuildVolume") || View->Construction.Alignment.Mode() != EGHBuildPattern::Volume)
                return Fail(TEXT("立体拖建入口不可用"));
            return Advance(10);
        }
        return Advance(36);
    case 30:
        SendWalkKey(EKeys::G,true);
        if (View->IsBuildAdjusting(EKeys::G)) return Fail(TEXT("两点搭接不应调整抓取点"));
        SendWalkKey(EKeys::G,false);
        if (!ClickButton("BuildAlign") || View->Construction.Alignment.HasGrip()) return Fail(TEXT("复位抓取点失败"));
        if (!ClickButton("BuildPlane") || View->Construction.Alignment.Mode() != EGHBuildPattern::Plane)
            return Fail(TEXT("切回面拖建失败"));
        return Advance(31);
    case 31:
        if (!ClickButton("BuildTrim") || View->Modes.Action() != EGHBuildAction::Shorten)
            return Fail(TEXT("截短入口不可用"));
        return Advance(32);
    case 32:
        if (!ClickButton("BuildRemove") || View->Modes.Action() != EGHBuildAction::Dismantle)
            return Fail(TEXT("拆除入口不可用"));
        if (Rev || Available != StockBefore || View->Placements.Pending()) return Fail(TEXT("切换工具发生误操作"));
        if (!ClickButton("ChooseBuildItem")) return Fail(TEXT("无法从拆除切换至选件"));
        return Advance(33);
    case 33:
        if (View->Modes.Building() || !ClickButton("BuildSets")) return Fail(TEXT("无法从拆除切换至构件列表"));
        return Advance(84);
    case 84:
        if (!ClickButton("BuildPart20") || !View->Modes.Placing() || View->BlueprintActive())
            return Fail(TEXT("无法结束拆除并重新选件"));
        return Advance(36);
    case 34:
        if (!View->Construction.Draft().Frozen || View->Placements.Pending() || Rev || StockBefore != Available)
            return Fail(TEXT("立体底面未锁定或提前扣费"));
        if (!ClickButton("LayersPlus") || View->Construction.Alignment.LayerCount() != 2) return Fail(TEXT("无法将底面加至两层"));
        return Advance(35);
    case 35:
        if (!View->Construction.Shown() || View->Construction.Shown()->Layers != 2 || View->Placements.Pending() || Rev)
            return Fail(TEXT("加层后未重新报价"));
        View->ToggleLanding();
        Key(EKeys::Enter);
        Key(EKeys::Enter);
        if (View->Camera.OnSurface() || !View->Construction.Draft().Frozen || View->Construction.Shown() || View->Placements.Pending())
            return Fail(TEXT("全景确认键不应恢复或提交地表草稿"));
        Key(EKeys::Escape);
        if (!View->Menu->Active() || !View->Construction.Draft().Frozen) return Fail(TEXT("全景 Esc 应打开菜单并保留草稿"));
        Key(EKeys::Escape);
        Key(EKeys::Home);
        if (!View->Camera.OnSurface() || !View->Construction.Draft().Frozen) return Fail(TEXT("返回地表时草稿丢失"));
        Key(EKeys::Escape);
        if (View->Construction.Draft().Frozen || !View->Modes.Building() || Available != StockBefore)
            return Fail(TEXT("取消立体拖建时误退出或误扣库存"));
        return Advance(36);
    case 36:
        if (!View->Construction.Alignment.Expanded())
        {
            if (!ClickButton("BuildTools")) return Fail(TEXT("无法展开建造工具"));
            return Advance(36);
        }
        if (!ClickButton("BuildLine") || View->Construction.Alignment.Mode() != EGHBuildPattern::Line)
            return Fail(TEXT("线形控制无法点击"));
        return Advance(10);
    case 10:
    {
        if (View->IsMouseLook()) { Key(EKeys::Escape); return Advance(10); }
        const auto& Geo = View->GetCachedGeometry();
        const FVector2D Size(Geo.GetLocalSize());
        for (double X : {.68,.32,.58,.42,.76,.24,.5})
        for (int32 I=0; I<22; ++I)
        {
            A = Geo.LocalToAbsolute(Size*FVector2D(X,.28+I*.016));
            if (!View->IsWorldPoint(A)) continue;
            Move(A,false);
            View->AimBrush(A);
            if (!View->Construction.Shown()) continue;
            B = A;
            Qty = 1;
            if (bBatch || bHouse)
            {
                const auto StartIntent = *View->Construction.Shown();
                for (double D : {.05,-.05,.09,-.09,.13,-.13,.17,-.17})
                {
                    const auto End = A+FVector2D(Size.X*D,0);
                    FVector Eye,Aim;
                    if (!View->IsWorldPoint(End) || !View->AimRay(End,Eye,Aim)) continue;
                    auto Input = StartIntent;
                    Input.Pattern = View->Construction.Alignment.Mode();
                    Input.Drag = {Eye,Aim};
                    FConstructionPlan Plan;
                    FGHBuildRequest Actual;
                    if (Pawn->Construction().PreviewStock(Input,Plan,Actual) == EPlacement::Ready && Plan.Added.Num()>1)
                    {
                        B = End;
                        Qty = Plan.Added.Num();
                        break;
                    }
                }
                if (Qty < 2) continue;
            }
            Capture(TEXT("ready"));
            return Advance(11);
        }
        return Fail(TEXT("未找到可达的施工射线"));
    }
    case 11:
        Move(A,false);
        View->AimBrush(A);
        Press(A,true);
        if (!View->Construction.Draft().Stroke) return Fail(TEXT("左键未锁定起点"));
        if (Qty > 1) Move(B,true);
        View->AimBrush(B);
        if (!View->Construction.Shown()) return Fail(TEXT("拖动没有有效预览"));
        if (bBatch)
        {
            // 相机与拖建分别接收输入，观察期间不能重新取终点或提前提交。
            const auto Draft = *View->Construction.Shown();
            const auto Before = View->Camera.Forward();
            const auto EndPoint = View->AimPoint();
            const auto Right = EKeys::RightMouseButton;
            Press(B,true,Right);
            SendWalkKey(EKeys::W,true);
            const bool bWalking = View->Walk.HeldKeys.Contains(EKeys::W);
            SendWalkKey(EKeys::W,false);
            // 到达窗口边缘时屏幕坐标不再变化，原始相对位移仍然有效。
            View->OnMouseMove(View->GetCachedGeometry(),FPointerEvent(FSlateApplication::CursorPointerIndex,
                EndPoint,EndPoint,FVector2D(24,0),TSet<FKey>{Left,Right},{}));
            if (!bWalking || Before.Equals(View->Camera.Forward()) || !View->AimPoint().Equals(EndPoint))
                return Fail(TEXT("拖建环视应响应相对移动并保持原终点"));
            Press(B,false,Right);
            if (!View->HasMouseCapture() || !View->Construction.Draft().Stroke || View->Camera.Controls.IsOrbiting())
                return Fail(TEXT("松右键须保留左键拖建"));
            View->UpdateFollowCamera(2.);
            const auto Eye = PC->GetViewTarget()->GetActorLocation();
            View->OnMouseWheel(View->GetCachedGeometry(),FPointerEvent(FSlateApplication::CursorPointerIndex,
                B,B,TSet<FKey>{Left},EKeys::MouseWheelAxis,-1.f,{}));
            View->UpdateFollowCamera(2.);
            View->AimBrush(B);
            if (Eye.Equals(PC->GetViewTarget()->GetActorLocation(),.01) || !View->Construction.Shown() ||
                *View->Construction.Shown() != Draft || View->Placements.Pending())
                return Fail(TEXT("拖建缩放未生效或观察时施工范围发生变化"));
        }
        if (bContinue && !Revision)
        {
            if (Rev || Available != StockBefore) return Fail(TEXT("按下即误提交"));
            return Advance(12);
        }
        return Advance(13);
    case 12:
        if (Rev || Available != StockBefore || !View->Construction.Draft().Stroke) return Fail(TEXT("按住时发生自动施工"));
        return Advance(13);
    case 13:
        Move(B,true);
        View->AimBrush(B);
        if (bBatch) Press(B,true,EKeys::RightMouseButton);
        Press(B,false);
        if (bBatch)
        {
            if (View->Construction.Draft().Stroke || !View->Camera.Controls.IsOrbiting() || !View->HasMouseCapture())
                return Fail(TEXT("先松左键应结束拖建并保持环视"));
            Press(B,false,EKeys::RightMouseButton);
            if (View->HasMouseCapture() || View->Camera.Controls.IsOrbiting() || View->PointerInput.IsPressed() || View->bBuildCapture)
                return Fail(TEXT("最后松右键未归还指针"));
        }
        if (bBatch && View->Construction.Alignment.Mode() == EGHBuildPattern::Volume) return Advance(34);
        Paid += Qty;
        ++Revision;
        return Advance(14);
    case 14:
        if (View->Placements.Pending() || Rev < Revision) return false;
        if (Rev != Revision || Available != StockBefore-Paid || Parts.Num() != Existing+Paid ||
            Pawn->Construction().GetBuildReply().Result != EPlacement::Ready) return Fail(TEXT("放置与方材扣费未同步"));
        if (bContinue && Revision == 1) return Advance(10);
        return Advance(20);
    case 20:
        if (!Rev || Parts.IsEmpty() || (bHouse && Rev<2)) return false;
        if (bHouse && (Rev!=2 || Paid<2 || StockBefore-Paid != Available || Parts.Num()<=Paid))
            return Fail(TEXT("两人未分别完成拖建，或对方施工错误扣费"));
        if (bObserver && (Available != StockBefore || Pawn->Construction().GetBuildReply().Operation)) return Fail(TEXT("观察端被扣费"));
        for (const auto& Part : Parts)
            if (!Part.Fixed() || Part.Kind != EPart::Module || Part.Spec.Shape != EGHShape::Cube || !Part.Body.IsValid())
                return Fail(TEXT("复制的方材规格或碰撞错误"));
        Capture(TEXT("placed"));
        return Advance(bGUI && !bObserver ? 40 : 21);
    case 40:
    {
        FString Profile;
        FGuid Id;
        if (!FParse::Value(FCommandLine::Get(),TEXT("GHBlueprintProfile="),Profile) ||
            !FGuid::Parse(Profile,Id) || !Id.IsValid() || !FBlueprintLibrary().List().IsEmpty())
            return Fail(TEXT("组合存盘测试要求独立空档位"));
        Key(EKeys::B);
        return Advance(41);
    }
    case 41:
        if (!ClickButton("BuildSets")) return Fail(TEXT("切换构件页失败"));
        return Advance(42);
    case 42:
        if (!ClickButton("BlueprintRecord")) return Fail(TEXT("进入框选失败"));
        return Advance(43);
    case 43:
    {
        auto* Client = World->GetGameViewport();
        FVector2D Pixel,Size;
        if (!Client || !Client->GetGameViewportWidget() || Parts.Num()!=1 ||
            !PC->ProjectWorldLocationToScreen(Parts[0].Pose().GetLocation(),Pixel))
            return Fail(TEXT("无法投影目标方材"));
        Client->GetViewportSize(Size);
        const auto& Geo = Client->GetGameViewportWidget()->GetCachedGeometry();
        const FVector2D Point = Geo.LocalToAbsolute(Pixel*FVector2D(Geo.GetLocalSize())/Size);
        A = Point-FVector2D(16.,16.);
        B = Point+FVector2D(16.,16.);
        Move(A,false);
        Press(A,true);
        Move(B,true);
        Press(B,false);
        if (View->Blueprints->Held()) return Fail(TEXT("框选未释放"));
        return Advance(44);
    }
    case 44:
        if (!ClickButton("BlueprintCaptureEdit")) return Fail(TEXT("无法打开选区编辑器"));
        return Advance(45);
    case 45:
    {
        // 选区轮廓是世界线，检查实际注册的线段，不能只检查 Slate 面板是否隐藏。
        auto* Lens = PC->GetViewTarget();
        if (!View->Camera.Active() || Lens == Pawn) return Fail(TEXT("框选时主镜头未接管"));
        auto* PreviewHost = View->Scene.Get();
        if (!PreviewHost || Lens->FindComponentByTag<ULineBatchComponent>(TEXT("HomeBuildingOutline")))
            return Fail(TEXT("蓝图轮廓应由地表现场承载"));
        const auto PreviewLines = [PreviewHost]
        {
            int32 Count = 0;
            for (const auto* Batch : TInlineComponentArray<ULineBatchComponent*>(PreviewHost))
                if (Batch->IsRegistered() && Batch->ComponentHasTag(TEXT("HomeBuildingOutline")))
                    Count += Batch->BatchedLines.Num();
            return Count;
        };
        const int32 Lines = PreviewLines();
        if (!Lines) return Fail(TEXT("切镜前未生成蓝图选区轮廓"));
        const auto& Geo = View->GetCachedGeometry();
        PC->SetViewTarget(Pawn);
        View->Tick(Geo,Now,0.f);
        const bool bClean = PC->GetViewTarget() == Pawn && View->BlueprintActive() && PreviewLines() == 0;
        PC->SetViewTarget(Lens);
        View->Tick(Geo,Now,0.f);
        if (!bClean) return Fail(TEXT("外部镜头接管时选区丢失或轮廓残留"));
        if (!View->Camera.Active() || !View->BlueprintActive() || PreviewLines() != Lines)
            return Fail(TEXT("交还主镜头后未重绘选区轮廓"));
        auto Name = StaticCastSharedPtr<SEditableTextBox>(FindWidget(View.ToSharedRef(),"BlueprintName"));
        if (!Name || !ClickButton("BlueprintName") || !View->Blueprints->Typing())
            return Fail(TEXT("组合名称输入框未获取焦点"));
        const auto Title = Name->GetText().ToString();
        PC->SetViewTarget(Pawn);
        View->Tick(Geo,Now,0.f);
        Slate.ProcessKeyCharEvent(FCharacterEvent(TEXT('x'),{},0u,false));
        const bool bUnchanged = !View->Blueprints->Typing() && Name->GetText().ToString() == Title;
        PC->SetViewTarget(Lens);
        View->Tick(Geo,Now,0.f);
        if (!bUnchanged || !ClickButton("BlueprintName") || !View->Blueprints->Typing())
            return Fail(TEXT("切镜后名称框仍接收字符或无法恢复编辑"));
        // 分开发送按键和字符事件，检验重绑定逻辑不会截走输入法提交的文本。
        Key(EKeys::B);
        Slate.ProcessKeyCharEvent(FCharacterEvent(TEXT('b'),{},0u,false));
        Key(EKeys::J);
        Slate.ProcessKeyCharEvent(FCharacterEvent(TEXT('j'),{},0u,false));
        Key(EKeys::Eight);
        Slate.ProcessKeyCharEvent(FCharacterEvent(TEXT('8'),{},0u,false));
        if (!Name->GetText().ToString().Contains(TEXT("bj8")) || !View->Blueprints->Typing() || View->Modes.PanelOpen())
            return Fail(TEXT("名称中的按键穿透到建造、营地或快捷格"));
        return Advance(46);
    }
    case 46:
        if (!ClickButton("BlueprintSave")) return Fail(TEXT("不能保存组合"));
        return Advance(47);
    case 47:
    {
        if (!View->Blueprints->Browsing() || !FindWidget(View.ToSharedRef(),"BuildSet0"))
            return Fail(TEXT("保存后构件列表缺少新构件"));
        A = Center("BuildSet0");
        B = Center("Hotbar8");
        auto* Lens = PC->GetViewTarget();
        const auto& Geo = View->GetCachedGeometry();
        const auto Original = View->Hotbar->Model().Get(7);
        Move(A,false);
        Press(A,true);
        Move(B,true);
        if (!View->Blueprints->HasMouseCapture() || !View->Hotbar->Model().CanDropHere())
            return Fail(TEXT("蓝图拖动未捕获鼠标或未命中快捷栏"));
        PC->SetViewTarget(Pawn);
        View->Tick(Geo,Now,0.f);
        const bool bReleased = !View->Blueprints->HasMouseCapture() && !View->Hotbar->Model().CanDropHere();
        Press(B,false);
        PC->SetViewTarget(Lens);
        View->Tick(Geo,Now,0.f);
        if (!bReleased || !View->Blueprints->Browsing() || View->Hotbar->Model().Get(7) != Original)
            return Fail(TEXT("外部切镜后蓝图拖动未取消或错误绑定"));

        // 切镜与松键之间没有 Tick，也不能进入场景预览。
        Move(A,false);
        Press(A,true);
        PC->SetViewTarget(Pawn);
        Press(A,false);
        PC->SetViewTarget(Lens);
        if (!View->Blueprints->Browsing() || View->Blueprints->HasMouseCapture())
            return Fail(TEXT("同帧切镜仍选中蓝图或保留了鼠标捕获"));

        Move(A,false);
        Press(A,true);
        Move(B,true);
        Press(B,false);
        const auto Choice = View->Hotbar->Model().Get(7);
        FBlueprintEntry Loaded;
        if (!Choice.IsDesign() || !FBlueprintLibrary().Read(Choice.Design,Choice.Revision,Choice.Digest,Loaded) ||
            Loaded.Design.Parts.Num()!=1 || !Loaded.Name.Contains(TEXT("bj8")))
            return Fail(TEXT("组合快捷格或重读内容不符"));
        Key(EKeys::B);
        if (View->BlueprintActive() || View->Modes.Building()) return Fail(TEXT("关闭目录不应进入建造模式"));
        if (!View->IsMouseLook()) View->ApplyViewReply(View->MouseLook(true));
        if (!View->IsMouseLook()) return Fail(TEXT("快捷组合切换前未进入环视"));
        Key(EKeys::Eight);
        if (!View->Blueprints->Quick() || View->IsMouseLook()) return Fail(TEXT("按 8 未进入自由指针组合预览"));
        return Advance(48);
    }
    case 48:
    {
        const auto* Library = PC->FindComponentByClass<UGHBlueprintComponent>();
        if (!Library || !Library->Completed()) return false;
        if (Library->Result()!=EPlacement::Ready) return Fail(TEXT("专服未接受个人组合"));

        // 检查场景起按点，避免落点本身不可施工时掩盖双击穿透。
        const auto Gap = (Center("Hotbar8")+Center("Hotbar9"))*.5;
        auto Path = Slate.LocateWindowUnderMouse(Gap,{Window.ToSharedRef()});
        if (!Path.ContainsWidget(View->Hotbar.Get())) return Fail(TEXT("未命中快捷栏间隙"));
        const auto Before = View->PointerInput.PressPoint;
        const auto Reply = Slate.RoutePointerDoubleClickEvent(Path,
            FPointerEvent(FSlateApplication::CursorPointerIndex,Gap,Gap,{Left},Left,0,{}));
        Press(Gap,false);
        if (!Reply.IsEventHandled() || !View->PointerInput.PressPoint.Equals(Before) || View->HasMouseCapture())
            return Fail(TEXT("快捷栏间隙双击穿透到组合施工"));

        auto& Bar = View->Hotbar->Model();
        const auto Preset = GH::Pack::FBinding::Preset(0,1);
        if (!Bar.BindSlot(8,Preset,Stock.Layout)) return Fail(TEXT("绑定第二个快捷组合失败"));
        Key(EKeys::Nine);
        if (!View->Blueprints->Quick() || Bar.Selected()!=Preset) return Fail(TEXT("更换快捷组合失败"));
        Key(EKeys::Escape);
        if (!View->IsMouseLook()) return Fail(TEXT("连续更换快捷组合后未恢复环视"));
        if (View->BlueprintActive() || Rev != Revision || Available != StockBefore-Paid || View->Placements.Pending())
            return Fail(TEXT("取消组合发生误提交"));
        return Advance(21);
    }
    case 21:
        if (bGUI) { UE_LOG(LogTemp,Display,TEXT("NetworkUnifiedGUI OK player=%d rev=%d paid=%d"),Player,Rev,Paid); }
        else if (bHouse) { UE_LOG(LogTemp,Display,TEXT("NetworkStockHouse OK player=%d rev=%d parts=%d paid=%d crafted=5"),Player,Rev,Parts.Num(),Paid); }
        else { UE_LOG(LogTemp,Display,TEXT("NetworkStockUI OK case=%s rev=%d"),*Case,Rev); }
        return true;
    }
    return Fail(TEXT("未定义测试步骤"));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHUnifiedGUITest, "GalaxyHaven.Network.UnifiedGUI",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHUnifiedGUITest::RunTest(const FString&)
{
    return FGHStockUITestRun::Start(*this,TEXT("UnifiedGUI"));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHStockHouseTest, "GalaxyHaven.Network.StockHouse",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHStockHouseTest::RunTest(const FString&)
{
    return FGHStockUITestRun::Start(*this,TEXT("StockHouse"));
}
#endif
