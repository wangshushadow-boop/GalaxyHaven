#include "Inventory/GHHotbar.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Inventory/SGHHotbar.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Debug/GHDebug.h"
#include "Inventory/GHInventoryComponent.h"
#include "Tests/GHSlateTest.h"
#include "Tests/GHPoseReady.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Misc/AutomationTest.h"

namespace GH::SlateTests
{
    static void CheckBindings(FAutomationTestBase& Test, const FGHBagLayout& Stock)
    {
        using namespace Pack;
        constexpr EEntry Allowed[] = {
            EEntry::Wood, EEntry::Stone, EEntry::Iron, EEntry::Copper,
            EEntry::Gun, EEntry::Fill, EEntry::Tunnel, EEntry::Sword, EEntry::Bow,
            EEntry(140), EEntry::Rifle, EEntry::Pistol, EEntry::LongPistol,
            EEntry::Foundation, EEntry::Wall, EEntry::Post, EEntry::Beam, EEntry::Roof,
            EEntry::Deck, EEntry::StairDeck, EEntry::Stairs, EEntry::Fence, EEntry::Decor,
            EEntry::Cut, EEntry::Patch, EEntry::Grid, EEntry::Blast, EEntry::Winch, EEntry::Block
        };
        FHotbar Bar;
        Bar.Initialize({});
        Test.TestTrue(TEXT("未取得背包时不能绑定"), !Bar.Bind(0,EEntry::Gun));
        Bar.Initialize(Stock);
        const FHotbar Initial = Bar;
        for (int32 Id = 0; Id <= MAX_uint8; ++Id)
        {
            const auto Item = EEntry(Id);
            if (MakeArrayView(Allowed).Contains(Item))
                Test.TestTrue(TEXT("积木原料、手持、成品和施工工具可绑定"), FHotbar::Accepts(Item) && FHotbar::Available(Item,Stock));
            else if (Item == EEntry::Plank || Item == EEntry::Metal || Item == EEntry::Brick)
                Test.TestTrue(TEXT("加工原料可选规格，不能当积木"), FHotbar::Accepts(Item) &&
                    Bar.Selection(Item).Spec.Shape == EGHShape::Tile1);
            else if (Item == EEntry(141))
                Test.TestTrue(TEXT("未配发的矿卫重剑可绑定但不能取出"), FHotbar::Accepts(Item) && !FHotbar::Available(Item,Stock));
            else
                Test.TestFalse(TEXT("泥土、穿戴和未知条目拒绝"), Bar.Bind(0,Item));
        }
        Test.TestTrue(TEXT("只发放一台钻机，原镐位空出"),!Stock.Has(EEntry::Dig) &&
            Bar.At(0) == EEntry::Empty && Bar.At(6) == EEntry::Tunnel);
        Test.TestFalse(TEXT("负下标拒绝"),Bar.Bind(-1,EEntry::Tunnel));
        Test.TestFalse(TEXT("越界拒绝"),Bar.Bind(10,EEntry::Tunnel));
        for (int32 I = 0; I < FHotbar::Count; ++I)
            Test.TestTrue(TEXT("拒绝不修改任意槽"),Initial.At(I) == Bar.At(I));
        Test.TestTrue(TEXT("同物幂等，移位清原格"),Bar.Bind(6,EEntry::Tunnel) && Bar.Bind(9,EEntry::Tunnel) &&
            Bar.At(9) == EEntry::Tunnel && Bar.At(6) == EEntry::Empty);
        Test.TestTrue(TEXT("覆盖保留原库存"),Bar.Bind(9,EEntry::Beam) && Stock.Has(EEntry::Tunnel));
        FGHBagLayout Missing = Stock;
        for (auto& Slot : Missing.Slots)
            if (Slot.Item() == EEntry::Gun) Slot = {};
        Bar.Initialize(Missing);
        Test.TestTrue(TEXT("刷新不重置，失去后恢复"),Bar.At(9) == EEntry::Beam &&
            Bar.At(1) == EEntry::Gun && !FHotbar::Available(Bar.At(1),Missing) && FHotbar::Available(Bar.At(1),Stock));
        FGHPartSpec Spec;
        Spec.Material = MaterialForEntry(EEntry::Wood);
        Spec.Shape = EGHShape::ShortWall;
        Test.TestTrue(TEXT("原材料可绑定短墙"),Bar.Choose(EEntry::Wood,Spec) && Bar.Bind(0,EEntry::Wood));
        Spec.Shape = EGHShape::Rod1;
        Test.TestTrue(TEXT("同种材料的杆不覆盖墙"),Bar.Choose(EEntry::Wood,Spec) && Bar.Bind(1,EEntry::Wood) &&
            Bar.Get(0).Spec.Shape == EGHShape::ShortWall && Bar.Get(1).Spec.Shape == EGHShape::Rod1);
        Spec.Finish = 1;
        Test.TestTrue(TEXT("外观独立，重设材料形状不更改旧格"),Bar.Choose(EEntry::Wood,Spec) &&
            Bar.Bind(9,EEntry::Wood) && Bar.Choose(EEntry::Wood,{}) && Bar.Get(9).Spec == Spec &&
            !Bar.Get(1).Spec.Finish && Bar.Get(0).Spec.Shape == EGHShape::ShortWall);
        Test.TestFalse(TEXT("材料不符拒绝"),Bar.Choose(EEntry::Stone,Spec));
        for (auto& Slot : Missing.Slots)
            if (Slot.Item() == EEntry::Wood) Slot = {};
        Test.TestFalse(TEXT("原料耗尽保留形状但不能取出"),Bar.Get(9).Usable(Missing));
        FHotbar NewPlayer;
        NewPlayer.Initialize(Missing);
        Test.TestTrue(TEXT("另一玩家缺枪且无绑定"),NewPlayer.At(1) == EEntry::Empty && NewPlayer.At(9) == EEntry::Empty);
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHHotbarTest, "GalaxyHaven.Network.Hotbar",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHHotbarTest::RunTest(const FString&)
{
    using namespace GH::Pack;
    using namespace GH::SlateTests;
    struct FRun
    {
        double Deadline = FPlatformTime::Seconds() + 50;
        double Next = 0;
        int32 Step = 0;
        int32 Version = 0;
        int32 Revision = 0;
        EEntry Bound = EEntry::Empty;
        TArray<int32> Totals;
        FVector2D Last = FVector2D::ZeroVector;
        GH::PoseTests::FReadyPair Pair;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,Run]
    {
        const double Now = FPlatformTime::Seconds();
        if (Now > Run->Deadline)
        {
            AddError(FString::Printf(TEXT("快捷栏联调超时，步骤 %d"),Run->Step));
            return true;
        }
        if (Now < Run->Next || FScreenshotRequest::IsScreenshotRequested()) return false;
        auto* World = GEngine->GameViewport->GetWorld();
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
        auto* Bag = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
        auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        const auto View = PlanetView();
        if (Run->Step == 14)
        {
            if (!TestTrue(TEXT("返回星图后重进地表"),!View && ClickButton("EnterHome"))) return true;
            Run->Next = Now + .3;
            ++Run->Step;
            return false;
        }
        if (!View || !View->Hotbar || !Pawn || !Bag || !State || !State->IsBuildingReady() ||
            !Pawn->GetPlayerState() || !Pawn->GetCharacterMovement()->IsMovingOnGround() ||
            !Bag->GetSnapshot().Revision) return false;
        const auto Key = [](FKey K){ SendWalkKey(K,true); SendWalkKey(K,false); };
        if (Run->Step == 15)
        {
            if (!View->bWalking || !View->HasKeyboardFocus()) return false;
            TestTrue(TEXT("星图往返保留同一玩家的绑定"),View->Hotbar->At(7) == Run->Bound &&
                View->Hotbar->At(8) == EEntry::Deck && View->Hotbar->At(9) == EEntry::Bow);
            const int32 Operation = Pawn->GetBuildReply().Operation;
            const int32 Revision = State->GetBuildRevision();
            const int32 Version = Bag->GetSnapshot().Layout.Version;
            const auto Previewing = [&](EEntry Entry)
            {
                return View->bBuilding && !View->bBagOpen && View->ActionMode == EGHBuildAction::Place &&
                    EntryFor(View->Part) == Entry && Pawn->HeldItem() == EGHHeldItem::Empty;
            };
            Key(EKeys::Eight);
            TestTrue(TEXT("按 8 直接预览本机绑定的构件"),Previewing(Run->Bound));
            Key(EKeys::Nine);
            TestTrue(TEXT("按 9 切到目录中的楼板"),Previewing(EEntry::Deck));
            Key(EKeys::Seven);
            TestTrue(TEXT("按 7 收起构件并持钻机"),!View->bBuilding && !View->BuildPreview && View->HeldEntry() == EEntry::Tunnel);
            Key(EKeys::Two);
            TestTrue(TEXT("按 2 持枪"),View->HeldEntry() == EEntry::Gun);
            Key(EKeys::Five);
            TestTrue(TEXT("按 5 持铲"),View->HeldEntry() == EEntry::Fill);
            Key(EKeys::Seven);
            TestTrue(TEXT("按 7 持钻"),View->HeldEntry() == EEntry::Tunnel);
            Key(EKeys::Three);
            Key(EKeys::R);
            Key(EKeys::Three);
            FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(EKeys::Seven,FModifierKeysState(),0,true,0,0));
            TestTrue(TEXT("持工具直切地基，重复选择与键盘自动重复均保留旋转"),
                Previewing(EEntry::Foundation) && View->Placement.Turns == 1);
            Key(EKeys::Zero);
            TestTrue(TEXT("按 0 取弓并退出预览，切换不施工、不改库存"),View->HeldEntry() == EEntry::Bow &&
                !View->bBuilding && View->IsMouseLook() && Pawn->GetBuildReply().Operation == Operation &&
                State->GetBuildRevision() == Revision && Bag->GetSnapshot().Layout.Version == Version);
            UE_LOG(LogTemp,Display,TEXT("NetworkHotbar OK slot8=%s scale=%.2f"),Run->Bound == EEntry::Beam ? TEXT("Beam") : TEXT("Roof"),
                GH::Debug::Read(World,EGHParam::HudScale));
            return true;
        }
        AGHPlanetCharacter* Peer = nullptr;
        for (auto* Other : TActorRange<AGHPlanetCharacter>(World))
            if (Other->GetLocalRole() == ROLE_SimulatedProxy) Peer = Other;
        if (!Peer || !Peer->GetPlayerState()) return false;
        const bool bFirst = Pawn->GetPlayerState()->GetPlayerId() < Peer->GetPlayerState()->GetPlayerId();
        if (!Run->Pair.Ready(*Pawn,*Peer,bFirst)) return false;

        const auto& Stock = Bag->GetSnapshot();
        const auto Bar = View->Hotbar;
        const EEntry Expected = bFirst ? EEntry::Beam : EEntry::Roof;
        auto& Slate = FSlateApplication::Get();
        const auto Window = Slate.FindWidgetWindow(View.ToSharedRef());
        if (!Window) return false;
        const auto Center = [&](FName Tag) -> FVector2D
        {
            const auto Widget = FindWidget(View.ToSharedRef(),Tag);
            if (!Widget) return FVector2D::ZeroVector;
            const auto& Geo = Widget->GetCachedGeometry();
            return Geo.LocalToAbsolute(Geo.GetLocalSize() * .5f);
        };
        const auto Path = [&](FVector2D P) { return Slate.LocateWindowUnderMouse(P,{Window.ToSharedRef()}); };
        const auto Left = EKeys::LeftMouseButton;
        const uint32 Cursor = FSlateApplication::CursorPointerIndex;
        const auto Down = [&](FName Tag)
        {
            const auto A = Center(Tag);
            Run->Last = A;
            auto From = Path(A);
            Slate.RoutePointerDownEvent(From,FPointerEvent(Cursor,A,A,{Left},Left,0,FModifierKeysState()));
            return TestTrue(*FString::Printf(TEXT("捕获 %s"),*Tag.ToString()),View->PressedEntry.IsSet() && View->HasMouseCapture());
        };
        const auto Move = [&](FVector2D P)
        {
            auto Route = Path(P);
            Slate.RoutePointerMoveEvent(Route,FPointerEvent(Cursor,P,Run->Last,{Left},EKeys::Invalid,0,FModifierKeysState()),false);
            Run->Last = P;
        };
        const auto Up = [&](FVector2D P)
        {
            auto Route = Path(P);
            Slate.RoutePointerUpEvent(Route,FPointerEvent(Cursor,P,Run->Last,{},Left,0,FModifierKeysState()));
            return TestTrue(TEXT("松手后仍在背包且已清除拖动"),View->bBagOpen && !View->PressedEntry &&
                !View->bPulling && !View->HasMouseCapture() && !Bar->IsTarget());
        };
        const auto Target = Center("Hotbar8");
        const auto& Geo = View->GetCachedGeometry();
        const auto Ground = Geo.LocalToAbsolute(FVector2D(Geo.GetLocalSize()) * FVector2D(.30,.58));
        switch (Run->Step)
        {
        case 0:
            if (GH::Debug::Enabled()) World->GetSubsystem<UGHDebugTuning>()->SetBaseline(EGHParam::HudScale,1.25);
            CheckBindings(*this,Stock.Layout);
            if (!TestTrue(TEXT("初始第八格为开洞"),Stock.bFreeTerrain && Bar->At(7) == EEntry::Cut)) return true;
            if (View->IsMouseLook()) Key(EKeys::P);
            Key(EKeys::Tab);
            break;
        case 1:
            if (!TestTrue(TEXT("开包即显示角色预览"),!Center("SSuitPreview").IsZero())) return true;
            for (int32 I = 0; I < Wearables; ++I)
            {
                const FName Tag = Cells + I == WearSlot(EEntry::Pack)
                    ? FName(TEXT("BagHand")) : FName(*FString::Printf(TEXT("WearSlot%d"),I));
                const auto Tile = FindWidget(View.ToSharedRef(),Tag);
                if (!TestTrue(TEXT("八个装备位无需展开即可操作"),Tile && Path(Center(Tag)).ContainsWidget(Tile.Get())))
                    return true;
            }
            Key(EKeys::Three);
            if (!TestTrue(TEXT("开包数字键选构件，不施工、不捕获鼠标"), View->bBagOpen &&
                View->ActiveEntry() == EEntry::Foundation && !View->HasMouseCapture() && !View->BuildPreview)) return true;
            Key(EKeys::Five);
            if (!TestTrue(TEXT("开包数字键切换手持物品，保留光标"), View->bBagOpen &&
                View->HeldEntry() == EEntry::Fill && !View->bBuilding && !View->HasMouseCapture())) return true;
            if (!TestTrue(TEXT("从背包进入建造分类"),ClickButton("BagTab4"))) return true;
            Key(EKeys::Tab);
            Key(EKeys::Seven);
            Key(EKeys::One);
            Key(EKeys::Nine);
            Key(EKeys::Zero);
            if (!TestTrue(TEXT("关包按 7 取钻机，空槽保留手中物品"),!View->bBagOpen &&
                View->HeldEntry() == EEntry::Tunnel && !View->bBuilding)) return true;
            break;
        case 2:
            if (Peer->HeldItem() != EGHHeldItem::Drill || Pawn->HeldItem() != EGHHeldItem::Drill) return false;
            GH::PoseTests::CaptureFrame(TEXT("Hotbar"),true);
            Run->Version = Stock.Layout.Version;
            Run->Revision = Stock.Revision;
            Run->Totals = Stock.Bag;
            break;
        case 3:
        {
            const auto Click = [&](FVector2D P, FKey Button)
            {
                auto Route = Path(P);
                Slate.RoutePointerDownEvent(Route,FPointerEvent(Cursor,P,P,{Button},Button,0,FModifierKeysState()));
                Slate.RoutePointerUpEvent(Route,FPointerEvent(Cursor,P,P,{},Button,0,FModifierKeysState()));
            };
            Click(Center("Hotbar3"),Left);
            if (!TestTrue(TEXT("点第三格切地基"),View->ActiveEntry() == EEntry::Foundation)) return true;
            Key(EKeys::R);
            Click(Center("Hotbar3"),Left);
            Click(Ground,EKeys::RightMouseButton);
            Key(EKeys::Nine);
            Key(EKeys::I);
            if (!TestTrue(TEXT("I 打开背包"),View->bBagOpen)) return true;
            Key(EKeys::B);
            if (!TestTrue(TEXT("B 不关包"),View->bBagOpen)) return true;
            Key(EKeys::Tab);
            if (!TestTrue(TEXT("重复点击、右键、空格与开关背包均保持旋转"),
                View->ActiveEntry() == EEntry::Foundation && View->Placement.Turns == 1 && !View->bBagOpen)) return true;
            Click(Center("Hotbar4"),Left);
            if (!TestTrue(TEXT("鼠标切墙"),View->ActiveEntry() == EEntry::Wall)) return true;
            Click(Target,Left);
            if (!TestTrue(TEXT("鼠标切开洞"),View->ActiveEntry() == EEntry::Cut)) return true;
            Key(EKeys::Three);
            Key(EKeys::Eight);
            Click(Ground,EKeys::RightMouseButton);
            if (!TestTrue(TEXT("数字键切开洞后右键仍为开洞"),View->ActiveEntry() == EEntry::Cut)) return true;
            Key(EKeys::Seven);
            Key(EKeys::Tab);
        }
            break;
        case 4:
            if (!View->PressedEntry)
            {
                const auto Sword = FindWidget(View.ToSharedRef(),"PackSword");
                if (!TestTrue(TEXT("重新开包仍在建造分类且隐藏武器、工具和原料"), !Center("Deck").IsZero() &&
                    !Sword && Center("PackTunnel").IsZero() && Center("PackResource0").IsZero())) return true;
                if (!Down("CutWall") || !Up(Center("Hotbar9")) ||
                    !TestTrue(TEXT("开洞工具拖入数字格"),Bar->At(7) == EEntry::Empty && Bar->At(8) == EEntry::Cut) ||
                    !Down("CutWall") || !Up(Target) || !TestTrue(TEXT("开洞移回第八格"),Bar->At(7) == EEntry::Cut))
                    return true;
                UE_LOG(LogTemp,Display,TEXT("Hotbar mouse switch, sticky selection and wall opening binding OK"));
                if (!Down(bFirst ? "Beam" : "Roof")) return true;
                Move(Ground);
                Run->Next = Now + .18;
                return false;
            }
            Key(EKeys::Two);
            if (!TestTrue(TEXT("拖到场景预览时数字键不能换装"),View->bPulling && View->PressedEntry == Expected &&
                View->HeldEntry() == EEntry::Tunnel)) return true;
            Move(Target);
            if (!TestTrue(TEXT("回栏时清理场景预览"),Bar->CanDropHere() && !View->bPulling && !View->BuildPreview)) return true;
            {
                // 只测 Slate 命中和移动事件分派，绘制与 GPU 时间不计入。
                constexpr int32 Samples = 200;
                const double Start = FPlatformTime::Seconds();
                for (int32 I = 0; I < Samples; ++I) Move(Target + FVector2D(I % 2 ? 1 : -1,0));
                const double Us = (FPlatformTime::Seconds()-Start) * 1.e6 / Samples;
                UE_LOG(LogTemp,Display,TEXT("Hotbar Slate drag %d samples %.2f us/event"),Samples,Us);
            }
            GH::PoseTests::CaptureFrame(TEXT("HotbarHover"),true);
            break;
        case 5:
            if (!TestTrue(TEXT("缩放界面后拖动图标中心仍跟随鼠标"),
                FVector2D::Distance(Center("BagDragIcon"),Run->Last) < 2.)) return true;
            if (!Up(Target) || !TestTrue(TEXT("写入第八格"),Bar->At(7) == Expected)) return true;
            GH::PoseTests::CaptureFrame(TEXT("HotbarBound"),true);
            if (!TestTrue(TEXT("返回全部物品后拖动材料"),ClickButton("BagTab0"))) return true;
            break;
        case 6:
            if (!Down("PackResource1")) return true;
            Move(Ground);
            Move(Target);
            if (!TestTrue(TEXT("泥土禁止绑定"),Bar->IsTarget() && !Bar->CanDropHere())) return true;
            GH::PoseTests::CaptureFrame(TEXT("HotbarDenied"),true);
            break;
        case 7:
        {
            if (!Up(Target) || !TestTrue(TEXT("拒绝不覆盖"),Bar->At(7) == Expected)) return true;
            // 不发移动消息，模拟同帧快速拖动和改绑。
            if (!Down("PackSword") || !Up(Center("Hotbar0")) || Bar->At(9) != EEntry::Sword)
            {
                AddError(TEXT("手持物快速绑定失败"));
                return true;
            }
            if (!Down("PackBow") || !Up(Center("Hotbar0"))) return true;
            TestTrue(TEXT("长弓替换剑"),Bar->At(9) == EEntry::Bow);
            if (!Down("PackGun")) return true;
            Move(Target);
            Key(EKeys::Escape);
            TestTrue(TEXT("取消不换装"),!Bar->IsTarget() && !View->HasMouseCapture() && !View->PressedEntry);
            if (!Down("Foundation")) return true;
            Move(Ground);
            if (!Up((Target + Center("Hotbar9")) * .5)) return true;
            TestTrue(TEXT("间隙不绑定也不施工"),Bar->At(8) == EEntry::Empty && Bar->At(2) == EEntry::Foundation);

            // 四个独立数字格，避免同一种材质重复选中掩盖切换失败。
            struct FMaterialSlot { EEntry Item; uint8 Material; int32 Number; FKey Digit; };
            const FMaterialSlot Materials[] = {
                {EEntry::Wood, GH::Building::Block::Wood, 1, EKeys::One},
                {EEntry::Stone, GH::Building::Block::Stone, 4, EKeys::Four},
                {EEntry::Iron, GH::Building::Block::Iron, 6, EKeys::Six},
                {EEntry::Copper, GH::Building::Block::Copper, 9, EKeys::Nine}
            };
            const int32 Operation = Pawn->GetBuildReply().Operation;
            for (const auto& M : Materials)
            {
                if (!Down(FName(*FString::Printf(TEXT("PackResource%d"), int32(MaterialIndex(M.Item)))))) return true;
                const auto Cell = Center(FName(*FString::Printf(TEXT("Hotbar%d"), M.Number)));
                Move(Cell);
                if (!TestTrue(TEXT("积木原料允许拖入"),Bar->CanDropHere()) || !Up(Cell) ||
                    !TestTrue(TEXT("快捷栏记录原料"),Bar->At(M.Number - 1) == M.Item)) return true;
            }
            const auto CheckMaterials = [&](bool bOpen)
            {
                for (const auto& M : Materials)
                {
                    Key(M.Digit);
                    if (!TestTrue(*FString::Printf(TEXT("%s包按 %d 只切换积木材质"), bOpen ? TEXT("开") : TEXT("关"), M.Number),
                        View->bBagOpen == bOpen && View->bBuilding && View->ActionMode == EGHBuildAction::Block &&
                        View->BlockTool == GH::Building::Block::ETool::Place && View->BlockMaterial == M.Material &&
                        View->ActiveEntry() == M.Item && (!bOpen || (!View->HasMouseCapture() && !View->BuildPreview)) &&
                        Pawn->GetBuildReply().Operation == Operation && !State->GetBuildRevision() &&
                        !State->GetTerrainRevision() && Stock.Revision == Run->Revision &&
                        Stock.Layout.Version == Run->Version && Stock.Bag == Run->Totals)) return false;
                }
                return true;
            };
            if (!CheckMaterials(true)) return true;
            Key(EKeys::Tab);
            if (!CheckMaterials(false)) return true;
            Key(EKeys::Tab);
            break;
        }
        case 8:
        {
            // 重新开包后等 Slate 发布最新命中网格，再从材料格拖同材异形。
            FGHPartSpec Spec;
            Spec.Material = GH::Building::Block::Wood;
            Spec.Shape = EGHShape::ShortWall;
            if (!TestTrue(TEXT("选择短墙"),Bar->Choose(EEntry::Wood,Spec)) || !Down("PackResource0") || !Up(Center("Hotbar1"))) return true;
            Spec.Shape = EGHShape::Rod1;
            if (!TestTrue(TEXT("选择竖杆"),Bar->Choose(EEntry::Wood,Spec)) || !Down("PackResource0") || !Up(Center("Hotbar4"))) return true;
            Bar->Choose(EEntry::Wood,{});
            const auto ShapeSelected = [&](EGHShape Shape,bool bOpen)
            {
                return View->Part == GH::Building::EPart::Module && View->PartSpec.Shape == Shape &&
                    View->PartSpec.Material == GH::Building::Block::Wood && View->bBagOpen == bOpen &&
                    View->ActionMode == EGHBuildAction::Place && !View->Placements.Pending() &&
                    !State->GetBuildRevision() && Stock.Bag == Run->Totals;
            };
            Key(EKeys::One);
            if (!TestTrue(TEXT("开包选木墙不会施工"),ShapeSelected(EGHShape::ShortWall,true))) return true;
            Key(EKeys::Four);
            if (!TestTrue(TEXT("选同材竖杆不复用木墙"),ShapeSelected(EGHShape::Rod1,true))) return true;
            Key(EKeys::Tab);
            const auto Rotate = [&]
            {
                View->OnMouseWheel(Geo,FPointerEvent(Cursor,Ground,Ground,{},EKeys::MouseScrollUp,1,{}));
            };
            const auto Price = GH::Building::Module::Cost(View->PartSpec);
            Rotate();
            if (!TestTrue(TEXT("滚轮竖杆转横杆，长度和费用不变"),ShapeSelected(EGHShape::Bar1,false) &&
                !View->Placement.Turns && Price == GH::Building::Module::Cost(View->PartSpec))) return true;
            Rotate();
            if (!TestTrue(TEXT("横杆换轴"),ShapeSelected(EGHShape::Bar1,false) && View->Placement.Turns == 1)) return true;
            Rotate();
            if (!TestTrue(TEXT("三次滚轮回竖杆，快捷格保留原始选择"),ShapeSelected(EGHShape::Rod1,false) &&
                !View->Placement.Turns && Bar->Get(3).Spec.Shape == EGHShape::Rod1)) return true;
            Key(EKeys::One);
            if (!TestTrue(TEXT("关包切回木墙"),ShapeSelected(EGHShape::ShortWall,false))) return true;
            View->RotatePart();
            if (!TestTrue(TEXT("组合零件滚轮旋转一档不改材料"), View->Placement.Turns == 1 &&
                ShapeSelected(EGHShape::ShortWall,false))) return true;
            Key(EKeys::Seven);
            Key(EKeys::Tab);
            break;
        }
        case 9:
            if (!TestTrue(TEXT("打开构件目录"),ClickButton("BagTab4"))) return true;
            break;
        case 10:
            if (!Down("Deck") || !Up(Center("Hotbar9"))) return true;
            TestTrue(TEXT("目录项直接绑定"),Bar->At(8) == EEntry::Deck);
            if (!TestTrue(TEXT("回到全部"),ClickButton("BagTab0"))) return true;
            break;
        case 11:
            if (!TestTrue(TEXT("绑定前后库存和版本不变"),Stock.Revision == Run->Revision &&
                Stock.Layout.Version == Run->Version && Stock.Bag == Run->Totals)) return true;
            if (!Down("Wall")) return true;
            Move(Ground);
            // 真实服务端整理让布局失效，隐藏中的背包不会执行自身 Tick。
            Bag->ServerSort(Run->Version);
            break;
        case 12:
            if (Stock.Layout.Version == Run->Version || View->PressedEntry) return false;
            if (!TestTrue(TEXT("排序中止过期拖动"),View->bBagOpen && !View->bPulling && !View->HasMouseCapture())) return true;
            if (!Up(Target)) return true;
            Key(EKeys::Tab);
            break;
        case 13:
            if (!TestTrue(TEXT("两端绑定隔离，未误操作场景或角色"),!View->bBagOpen &&
                Bar->At(7) == Expected && Bar->At(9) == EEntry::Bow && Bar->At(8) == EEntry::Deck &&
                Stock.Bag == Run->Totals && !State->GetBuildRevision() && !State->GetTerrainRevision() &&
                Pawn->HeldItem() == EGHHeldItem::Drill && Peer->HeldItem() == EGHHeldItem::Drill)) return true;
            Run->Bound = Expected;
            Key(EKeys::M);
            break;
        }
        Run->Next = Now + .24;
        ++Run->Step;
        return false;
    }));
    return true;
}
#endif
