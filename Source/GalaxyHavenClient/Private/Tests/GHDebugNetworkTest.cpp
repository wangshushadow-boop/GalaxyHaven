#include "Debug/GHDebug.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Debug/GHDebugWindowSubsystem.h"
#include "Debug/SGHDebugPanel.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "Planet/SGHPlanetView.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "EngineUtils.h"
#include "Journey/GHJourneyPlans.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHHomeTerrain.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHHomeScene.h"
#include "Building/GHBlueprintComponent.h"
#include "Tests/AutomationCommon.h"
#include "Tests/GHSlateTest.h"
#include "Widgets/SWindow.h"
#include "Widgets/Input/SButton.h"
#include "Misc/FileHelper.h"

namespace GH::DebugTests
{
    using P = EGHParam;
    static TSharedPtr<SGHPlanetView> FindSurface(const TSharedRef<SWidget>& Widget)
    {
        if (Widget->GetType()==TEXT("SGHPlanetView")) return StaticCastSharedRef<SGHPlanetView>(Widget);
        auto* Children = Widget->GetChildren();
        for (int32 I=0; I<Children->Num(); ++I)
            if (auto Surface = FindSurface(Children->GetChildAt(I))) return Surface;
        return nullptr;
    }

    static TSharedPtr<SButton> SaveButton(const TSharedRef<SWidget>& Widget)
    {
        if (Widget->GetTag() == TEXT("SaveConfig") && Widget->GetType() == TEXT("SButton"))
            return StaticCastSharedRef<SButton>(Widget);
        auto* Children = Widget->GetChildren();
        for (int32 I=0; I<Children->Num(); ++I)
            if (auto Found = SaveButton(Children->GetChildAt(I))) return Found;
        return nullptr;
    }

    // DebugSave 和 TuningRestart 共用一份隔离配置。分别验证开启和关闭调试时的真实世界。
    static bool CheckSources(FAutomationTestBase& Test, APlayerController& PC, const AGHGalaxyGameState& State)
    {
        auto* World = PC.GetWorld();
        const auto* Store = World->GetSubsystem<UGHDebugTuning>();
        const auto* Inventory = PC.FindComponentByClass<UGHInventoryComponent>();
        if (!Store || !Inventory) return false;
        if (!Store->UsesProjectFile(P::DecorTurn) || Store->UsesProjectFile(P::BuyMetalPrice) ||
            Store->PracticeEnabled()) return false;
        int32 Checked = 0;
        for (const auto& D : Debug::Definitions())
        {
            // 帧率与模拟丢包来自各进程的引擎启动参数，允许不同。
            if (!FCString::Strcmp(D.Domain, TEXT("Network"))) continue;
            const double Expected = D.Id == P::NewSeed ? double(State.GetChart().TerrainSeed) :
                Store->Configured(D.Id, Debug::Read(nullptr, D.Id));
            if (!Test.TestEqual(D.Key, Store->Baseline(D.Id), Expected)) return false;
            ++Checked;
        }
        const auto& Bag = Inventory->GetSnapshot();
        if (Bag.WoodLimit != Store->Get(P::WoodLimit) || Bag.MaterialLimit != Store->Get(P::MaterialLimit))
            return false;
        Planet::FTerrainBrush Brush(Planet::ETool::Tunnel);
        Brush.Tune(World);
        if (Brush.RadiusCm() != Store->Get(P::TerrainTunnel) || Brush.StepCm != Store->Get(P::TerrainStep))
            return false;

        // 连放阈值在普通游戏中也支持控制台。显式覆盖和撤回都要同步给 F10。
        auto* Pixels = IConsoleManager::Get().FindConsoleVariable(TEXT("gh.Build.MovePixels"));
        if (!Pixels) return false;
        const double Before = Store->Baseline(P::BuildPixels);
        const float Changed = Before == 17. ? 18.f : 17.f;
        Pixels->Set(Changed, ECVF_SetByCode);
        const bool bApplied = Store->Get(P::BuildPixels) == Changed;
        Pixels->Unset(ECVF_SetByCode);
        if (!bApplied || Store->Get(P::BuildPixels) != Before) return false;
        UE_LOG(LogTemp,Display,TEXT("DefaultSources OK debug=%d keys=%d"), Debug::Enabled(), Checked);
        return true;
    }

    struct FRun
    {
        FAutomationTestBase& Test;
        FString Case;
        double Started = FPlatformTime::Seconds();
        int32 Phase = 0, Build = 0, Terrain = 0, Request = 0;
        uint32 Surface = 0;
        int32 Registration = 0;
        int32 Submission = 0;
        FGHBuildRequest BeforeEdit;
        TWeakObjectPtr<AGHHomeScene> Scene;
        FRun(FAutomationTestBase& InTest, FString InCase) : Test(InTest), Case(MoveTemp(InCase)) {}

        bool Fail(const TCHAR* Reason)
        {
            Test.AddError(FString::Printf(TEXT("%s 阶段 %d 失败 %s"),*Case,Phase,Reason));
            return true;
        }

        bool Tick()
        {
            if (FPlatformTime::Seconds() - Started > 80.) return Fail(TEXT("等待调参或场景同步超时"));
            auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            auto* PC = World ? World->GetFirstPlayerController() : nullptr;
            auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
            auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
            if (!Pawn || !State || !State->IsBuildingReady() || !State->GetHomeScene() ||
                !State->GetHomeScene()->IsReady()) return false;
            auto* Service = PC->FindComponentByClass<UGHDebugComponent>();
            if (Case == TEXT("TuningRestart"))
            {
                using namespace Building;
                auto* Camera = Cast<ACameraActor>(PC->GetViewTarget());
                if (!Camera) return false;
                if (Debug::Enabled() || (Service && Service->SessionId())) return Fail(TEXT("重启时仍启用调参"));
                if (Debug::Read(World,P::BuyMetalPrice)!=Debug::Read(nullptr,P::BuyMetalPrice))
                    return Fail(TEXT("重启后金属买价没有采用业务表默认值"));
                const auto Settings = Tuning(*World);
                if (TurnDegrees(*World,EPart::Foundation)!=45 || TurnDegrees(*World,EPart::Decor)!=60 ||
                    Settings.SnapEnterCm!=18 || Settings.SnapExitCm!=22 || State->GetChart().Home.DiameterM!=210 ||
                    Debug::Read(World,P::BuildPixels)!=7.) return Fail(TEXT("重启后未读取保存的本机和专服配置"));
                if (Camera->GetCameraComponent()->FieldOfView != 103.f) return false;
                if (!CheckSources(Test,*PC,*State)) return Fail(TEXT("关闭调试后基线与玩法不一致"));
                UE_LOG(LogTemp,Display,TEXT("NetworkTuningRestart OK turn=45 snap=18/22 diameter=210 fov=103"));
                return true;
            }
            if (!Service || !Service->SessionId()) return false;
            auto* Store = Service->Tuning();
            const bool bWriter = Service->CanWrite();
            FString Instance;
            FParse::Value(FCommandLine::Get(),TEXT("GHDebugInstance="),Instance);
            if (bWriter != (Instance==TEXT("Client1"))) return Fail(TEXT("授权与实例不符"));
            bool bPeer = false;
            for (auto* Other : TActorRange<AGHPlanetCharacter>(World))
                if (Other->GetLocalRole() == ROLE_SimulatedProxy) bPeer = true;
            const bool bLate = Case == TEXT("DebugLateJoin");
            if (!bPeer && !(bLate && bWriter)) return false;

            if (!Phase)
            {
                Scene = State->GetHomeScene();
                Surface = Scene->GetSurfaceCRC();
                Build = State->GetBuildRevision();
                Terrain = State->GetTerrainRevision();
            }
            if (Scene.Get() != State->GetHomeScene() || Scene->GetSurfaceCRC() != Surface ||
                State->GetBuildRevision() != Build || State->GetTerrainRevision() != Terrain)
                return Fail(TEXT("调参污染了建筑或地形状态"));

            if (Case == TEXT("DebugSave"))
            {
                FString TestId;
                FGuid Slot;
                if (!FApp::IsUnattended() || !FParse::Value(FCommandLine::Get(),TEXT("GHTestTuning="),TestId) ||
                    !FGuid::ParseExact(TestId,EGuidFormats::Digits,Slot)) return Fail(TEXT("测试需要独立配置"));
                const FString Path = FPaths::ProjectSavedDir()/TEXT("Automation")/Slot.ToString()/TEXT("DefaultTuning.ini");
                auto* Sub = PC->GetLocalPlayer()->GetSubsystem<UGHDebugWindowSubsystem>();
                if (!Phase)
                {
                    if (!CheckSources(Test,*PC,*State)) return Fail(TEXT("开启调试后基线与玩法不一致"));
                    if (!Sub || Sub->GetWindow() || !GEngine->GameViewport->GetWindow())
                        return Fail(TEXT("启动时应隐藏调参窗口"));
                    auto& Slate = FSlateApplication::Get();
                    Slate.ProcessWindowActivatedEvent(FWindowActivateEvent(FWindowActivateEvent::EA_Activate,
                        GEngine->GameViewport->GetWindow().ToSharedRef()));
                    Slate.ProcessKeyDownEvent(FKeyEvent(EKeys::F10,FModifierKeysState(),0,false,0,0));
                    if (!Sub->GetPanel()) return Fail(TEXT("按 F10 未打开调参窗口"));
                    const auto Info = [&Sub](P Id) { return Sub->GetPanel()->ParameterInfo(Id).ToString(); };
                    if (!Info(P::DecorTurn).Contains(TEXT("项目设置 INI")) ||
                        !Info(P::BuyMetalPrice).Contains(TEXT("业务 CSV")) ||
                        !Info(P::BaseFov).Contains(TEXT("本机")) ||
                        !Info(P::MoveWalk).Contains(TEXT("全服 · 角色")) ||
                        !Info(P::NewDiameter).Contains(TEXT("下次开服")) ||
                        !Info(P::ArmorDefense).Contains(TEXT("仅练习（本服未开启）")) ||
                        !Info(P::Power).Contains(TEXT("仅练习")) ||
                        Info(P::GuardCost).Contains(TEXT("仅练习")))
                        return Fail(TEXT("F10 的来源、作用域、练习限制或生效时机不符"));
                    UE_LOG(LogTemp,Display,TEXT("DebugSave F10 opened writer=%d"),bWriter);
                    ++Phase;
                }
                const auto Panel = Sub->GetPanel();
                const auto Save = Panel ? SaveButton(Panel.ToSharedRef()) : nullptr;
                if (!Save || (Phase==1 && Save->IsEnabled()!=bWriter)) return Fail(TEXT("保存按钮权限不符"));
                // 选取可变的 CSV 价格，避免测试固化具体的业务默认值。
                const auto& Price = Debug::Def(P::BuyMetalPrice);
                const double Original = Debug::Read(nullptr,Price.Id);
                const double NewPrice = Original < Price.Max ? Original + 1 : Original - 1;
                if (!Price.Business() || Debug::Persistent(Price.Id) || Store->Baseline(Price.Id)!=Original ||
                    Store->SavedDefault(Price.Id)!=Original) return Fail(TEXT("CSV 价格基线被项目设置覆盖"));
                if (!bWriter)
                {
                    if (Service->SaveDefaults().IsEmpty()) return Fail(TEXT("观察端可以写入仓库"));
                    if (Store->Get(P::NewDiameter)!=210 || Store->Revision(Price.Id)<2) return false;
                    if (Store->Get(P::BaseFov)!=90) return Fail(TEXT("本局本机值污染观察端"));
                }
                else if (Phase==1)
                {
                    Panel->Edit(P::BaseFov,103);
                    Panel->EditRelated(P::BuildPixels,7.);
                    Panel->Edit(P::InspectShot,1);
                    if (Store->Get(P::BaseFov)!=103 || Store->Get(P::BuildPixels)!=7.)
                        return Fail(TEXT("本地参数没有即时生效"));
                    Panel->BeginDrag(P::FoundationTurn);
                    for (int32 N : {30,60,90,45}) Panel->Edit(P::FoundationTurn,N);
                    Panel->EndDrag();
                    ++Phase;
                    return false;
                }
                else if (Phase==2)
                {
                    if (Store->Get(P::FoundationTurn)!=45) return false;
                    Panel->Edit(P::SnapEnter,18);
                    ++Phase;
                    return false;
                }
                else if (Phase==3)
                {
                    if (Service->Last().Status!=TEXT("Invalid")) return false;
                    Save->SimulateClick();
                    FString Text;
                    if (Store->Get(P::SnapEnter)!=10 || !FFileHelper::LoadFileToString(Text,*Path) ||
                        Text.Contains(TEXT("FoundationTurn"))) return Fail(TEXT("无效草稿被保存或改变了生效值"));
                    Panel->Edit(P::SnapExit,22);
                    ++Phase;
                    return false;
                }
                else if (Phase==4)
                {
                    if (Store->Get(P::SnapEnter)!=18) return false;
                    Panel->Edit(Price.Id,NewPrice);
                    ++Phase;
                    return false;
                }
                else if (Phase==5)
                {
                    if (Store->Get(Price.Id)!=NewPrice) return false;
                    if (!Panel->ParameterInfo(Price.Id).ToString().Contains(TEXT("本局覆盖")))
                        return Fail(TEXT("F10 未显示当前业务参数的临时覆盖"));
                    const auto Quote = Journey::Price(EGHAction::BuyMetal,World);
                    if (!Quote || Quote->Coins!=-int32(NewPrice)) return false;
                    Panel->Edit(P::NewDiameter,210);
                    Save->SimulateClick();
                    ++Phase;
                    return false;
                }
                else if (Phase==6)
                {
                    if (Store->Get(P::NewDiameter)!=210) return false;
                    if (!Panel->Feedback().Contains(TEXT("已保存")) || !Panel->Feedback().Contains(TEXT("CSV")))
                        return Fail(*Panel->Feedback());
                    FString Config;
                    if (!FFileHelper::LoadFileToString(Config,*Path) || Config.Contains(Price.Key) ||
                        Store->Get(Price.Id)!=NewPrice) return Fail(TEXT("保存项目设置时写入或丢失了本局 CSV 调参"));
                    Panel->Edit(Price.Id,0,true);
                    ++Phase;
                    return false;
                }
                else
                {
                    if (Store->Revision(Price.Id)<2) return false;
                    Panel->Edit(P::BaseFov,96);
                    Panel->Edit(P::BaseFov,0,true);
                    if (Store->Get(P::BaseFov)!=103) return Fail(TEXT("恢复未采用刚保存的默认值"));
                    // 模拟另一进程先改配置。本次保存必须拒绝，并保留对方的文件。
                    FString SavedText, After;
                    if (!FFileHelper::LoadFileToString(SavedText,*Path)) return Fail(TEXT("配置没有落盘"));
                    const auto External = SavedText + TEXT("\n");
                    const auto Utf8 = FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM;
                    if (!FFileHelper::SaveStringToFile(External,*Path,Utf8)) return Fail(TEXT("无法准备配置冲突"));
                    Panel->Edit(P::BaseFov,95);
                    Save->SimulateClick();
                    if (!Panel->Feedback().Contains(TEXT("外部修改")) || !FFileHelper::LoadFileToString(After,*Path) ||
                        After != External) return Fail(TEXT("覆盖了外部修改"));
                    if (!FFileHelper::SaveStringToFile(SavedText,*Path,Utf8)) return Fail(TEXT("无法还原隔离配置"));
                }
                if (Store->Get(Price.Id)!=Original || Store->HasOverride(Price.Id))
                    return Fail(TEXT("恢复后未同步 CSV 原值或仍残留覆盖标记"));
                UE_LOG(LogTemp,Display,TEXT("DebugSave CSV key=%s default=%.0f reset=1 writer=%d"), Price.Key, Original, bWriter);
                if (Building::TurnDegrees(*World,Building::EPart::Foundation)!=45 ||
                    Building::Tuning(*World).SnapEnterCm!=18 || Building::Tuning(*World).SnapExitCm!=22 ||
                    State->GetChart().Home.DiameterM!=Store->Baseline(P::NewDiameter)) return Fail(TEXT("本次选位或下局参数生效时机错误"));
                Sub->Close();
            }
            else if (Case == TEXT("DebugLocal"))
            {
                auto* Camera = Cast<ACameraActor>(PC->GetViewTarget());
                if (!Camera) return false;
                const float Actual = Camera->GetCameraComponent()->FieldOfView;
                if (bWriter)
                {
                    auto* Sub = PC->GetLocalPlayer()->GetSubsystem<UGHDebugWindowSubsystem>();
                    if (!Sub) return Fail(TEXT("缺少窗口子系统"));
                    if (!Phase)
                    {
                        Sub->Open();
                        const auto First = Sub->GetWindow();
                        Sub->Open();
                        auto Panel = Sub->GetPanel();
                        if (!First || First!=Sub->GetWindow() || !Panel) return Fail(TEXT("独立窗口创建或去重失败"));
                        Panel->Edit(P::BaseFov,100.);
                        ++Phase;
                        return false;
                    }
                    if (Phase<=2) { ++Phase; return false; }
                    const auto View = FindSurface(FSlateApplication::Get().GetGameViewport().ToSharedRef());
                    if (!View) return Fail(TEXT("缺少地表视图"));
                    const auto Point = View->GetCachedGeometry().GetAbsolutePositionAtCoordinates(FVector2D(.5,.5));
                    const auto Right = EKeys::RightMouseButton;
                    if (Phase<=6)
                    {
                        if (Actual!=100.f) return Fail(TEXT("实测地表相机视角未保持 100 度"));
                        if (++Phase==7)
                        {
                            // 仅远程武器支持瞄准。调参窗口夺走焦点后，必须实际应用右键返回的捕获请求。
                            Pawn->Equip(EGHHeldItem::BlockGun);
                            if (Pawn->HeldItem()!=EGHHeldItem::BlockGun) return Fail(TEXT("未能装备试射枪"));
                            auto& Slate = FSlateApplication::Get();
                            FWidgetPath Path;
                            if (!Slate.GeneratePathToWidgetUnchecked(View.ToSharedRef(),Path)) return Fail(TEXT("地表视图无法接收输入"));
                            const FReply Reply = View->OnMouseButtonDown(View->GetCachedGeometry(),
                                FPointerEvent(0,Point,Point,{Right},Right,0,FModifierKeysState()));
                            Slate.ProcessReply(Path,Reply,nullptr,nullptr);
                            if (!View->IsMouseLook()) return Fail(TEXT("右键未恢复环视"));
                        }
                        return false;
                    }
                    if (Phase==7)
                    {
                        if (!FMath::IsNearlyEqual(Actual,76.f,.01f)) return false;
                        UE_LOG(LogTemp,Display,TEXT("DebugLocal camera=100 aim=%.3f"), Actual);
                        View->OnMouseButtonUp(View->GetCachedGeometry(),
                            FPointerEvent(0,Point,Point,{},Right,0,FModifierKeysState()));
                        auto Panel = Sub->GetPanel();
                        if (!Panel) return Fail(TEXT("窗口已提前关闭"));
                        Panel->Edit(P::BaseFov,0,true);
                        Sub->Close();
                        ++Phase;
                        return false;
                    }
                    if (!FMath::IsNearlyEqual(Actual,90.f,.01f)) return false;
                    auto& Console = IConsoleManager::Get();
                    Console.ProcessUserConsoleInput(TEXT("gh.Debug.Set Camera.BaseFovDeg=100"),*GLog,World);
                    if (Store->Get(P::BaseFov)!=100.) return Fail(TEXT("控制台未应用"));
                    Console.ProcessUserConsoleInput(TEXT("gh.Debug.Set Camera.BaseFovDeg=999"),*GLog,World);
                    if (Store->Get(P::BaseFov)!=100. || Service->Last().Status!=TEXT("Invalid"))
                        return Fail(TEXT("控制台越界未拒绝"));
                    Console.ProcessUserConsoleInput(TEXT("gh.Debug.Set Camera.BaseFovDeg=reset"),*GLog,World);
                }
                else if (Actual!=90.f) return Fail(TEXT("观察端相机受到影响"));
                else if (Phase++<90) return false;
                if (Store->Get(P::BaseFov)!=90.) return Fail(TEXT("本地视角基线错误"));
            }
            else if (Case == TEXT("DebugAuthority") && !bWriter)
            {
                if (Phase==0)
                {
                    FGHDebugBatch Batch;
                    Batch.Request = 33;
                    Batch.Session = Service->SessionId();
                    Batch.Changes = {{P::SnapEnter,11}};
                    Service->ServerApply(Batch);
                    ++Phase;
                    return false;
                }
                if (Service->Last().Request!=33) return false;
                if (Service->Last().Status!=TEXT("Denied")) return Fail(TEXT("观察者请求未拒绝"));
            }
            else
            {
                P Id = P::SnapEnter;
                double Expected = 14;
                TArray<FGHDebugChange> Edits{{P::SnapEnter,14},{P::SnapExit,20}};
                if (Case == TEXT("DebugPlacement"))
                    Edits.Append({{P::StoneWallCost,3},{P::ShellRadiusCm,60},{P::ShellDamage,22},{P::ShellInterval,.75},
                        {P::BlueprintMaxParts,3},{P::BlueprintMaxRoots,3},{P::BlueprintRounds,4},
                        {P::FoundationTurn,30},{P::WallTurn,180},{P::DecorTurn,45},{P::FenceTurn,60},
                        {P::PlateTurn,180},{P::PostTurn,180}});
                if (Case == TEXT("DebugDomains")) { Id=P::BuyMetalPrice; Expected=18; Edits={{Id,Expected}}; }
                if (Case == TEXT("DebugCombat"))
                {
                    if (!Store->PracticeEnabled()) return Fail(TEXT("未同步专服开启的练习模式"));
                    Id=P::Power; Expected=25; Edits={{Id,Expected}};
                }
                if (Case == TEXT("DebugMovement")) { Id=P::Sprint; Expected=760; Edits={{Id,Expected}}; }
                if (bWriter)
                {
                    if (!Phase)
                    {
                        if (Case == TEXT("DebugPlacement"))
                        {
                            // 先拿到真实的四件报价。改上限后即使只篡改选位版本也不能施工。
                            auto* Book = PC->FindComponentByClass<UGHBlueprintComponent>();
                            if (!Book) return Fail(TEXT("缺失蓝图组件"));
                            if (!Registration)
                            {
                                Registration = Book->Register(Building::BlueprintPreset(0));
                                return false;
                            }
                            if (Book->Completed() != Registration) return false;
                            if (!Book->Handle().IsValid()) return Fail(TEXT("无法登记双柱平台"));
                            const FVector Up = Pawn->GetActorUpVector();
                            for (int32 I = 0; I < 24; ++I)
                            {
                                const FVector Eye = Pawn->GetActorLocation() + Up*150. +
                                    Pawn->GetActorForwardVector().RotateAngleAxis(15.*I, Up)*480.;
                                Building::FConstructionPlan Plan;
                                if (Book->Preview(Eye, -Up, 0, false, true, 0, {}, Plan, BeforeEdit) ==
                                    Building::EPlacement::Ready) break;
                                if (I == 23) return Fail(TEXT("调参前没有可用蓝图落点"));
                            }
                        }
                        Request = Service->Submit(Edits);
                        if (!Request) return Fail(TEXT("未提交"));
                        ++Phase;
                        return false;
                    }
                    if (Service->Last().Request != Request) return false;
                    if (Phase==1)
                    {
                        if (Service->Last().Status!=TEXT("Applied")) return Fail(*Service->Last().Status);
                        ++Phase;
                        if (bLate) UE_LOG(LogTemp,Display,TEXT("NetworkDebugLateJoin ready"));
                        if (Case == TEXT("DebugPlacement"))
                        {
                            Request = Service->Submit({{P::SnapEnter,21},{P::SnapExit,18},{P::ShellDamage,99},{P::BlueprintMaxParts,1}});
                            return false;
                        }
                    }
                    if (Case == TEXT("DebugPlacement") && Service->Last().Status!=TEXT("Invalid"))
                        return Fail(TEXT("反向阈值未整批拒绝"));
                    if (bLate && !bPeer) return false;
                }
                if (Store->Revision(Id)<1) return false;
                if (Store->Revision(Id)!=1 || Store->Get(Id)!=Expected)
                    return Fail(TEXT("生效值或版本错误"));
                if (Id==P::BuyMetalPrice)
                {
                    if (State->GetJourneyCatalog().TradeRevision < Store->Revision(Id)) return false;
                    const auto Quote = Journey::Price(EGHAction::BuyMetal,World);
                    if (!Quote || Quote->Coins!=-18) return Fail(TEXT("金属报价没有切换"));
                    // 只留一份木材，验证非默认费用下的真实背包点击和专服扣料。
                    auto* Bag = PC->FindComponentByClass<UGHInventoryComponent>();
                    if (!Bag || !Bag->GetSnapshot().Revision || !Pawn->GetPlayerState()) return false;
                    const auto& Stock = Bag->GetSnapshot();
                    const int32 Wood = Stock.Quantity(Inventory::Wood);
                    if (bWriter)
                    {
                        if (!Service->Last().Ok()) return Fail(*Service->Last().Detail);
                        if (Phase==2)
                        {
                            ++Phase;
                            if (Wood!=1)
                            {
                                Request = Service->Command(TEXT("GiveWood"),Pawn->GetPlayerState()->GetPlayerId(),
                                    Pawn->Actions().Life(),1-Wood);
                                return false;
                            }
                        }
                        if (Phase==3)
                        {
                            if (Wood!=1) return false;
                            Request = Service->Submit({{P::ChestCost,1}});
                            ++Phase;
                            return false;
                        }
                        if (Phase==4)
                        {
                            if (Bag->ChestCost()!=1) return Fail(TEXT("箱子没有采用一份木材的新报价"));
                            Bag->ServerBuildChest(Stock.Revision,3);
                            ++Phase;
                            return false;
                        }
                        if (Phase==5)
                        {
                            if (Bag->GetTransferFeedback().IsEmpty() || !SlateTests::PlanetView()) return false;
                            if (Bag->HasChest() || Wood!=1) return Fail(TEXT("过期报价不应建箱或扣料"));
                            SlateTests::SendWalkKey(EKeys::I,true);
                            SlateTests::SendWalkKey(EKeys::I,false);
                            ++Phase;
                            return false;
                        }
                        if (Phase==6)
                        {
                            if (!SlateTests::UsePackItem(TEXT("PackChest"))) return false;
                            ++Phase;
                            return false;
                        }
                        if (Phase==7)
                        {
                            if (!Bag->HasChest() || Wood) return false;
                            Request = Service->Submit({{P::ChestCost,3}});
                            ++Phase;
                            return false;
                        }
                    }
                    if (!Store->Revision(P::ChestCost) || Bag->ChestCost()!=3) return false;
                    if (Bag->HasChest()!=bWriter) return Fail(TEXT("私人箱子归属错误"));
                    UE_LOG(LogTemp,Display,TEXT("DebugDomains chest cost=%d built=%d wood=%d"),Bag->ChestCost(),bWriter,Wood);
                }
                if (Id==P::SnapEnter)
                {
                    const auto Settings = Building::Tuning(*World);
                    if (Settings.SnapEnterCm!=14 || Settings.SnapExitCm!=20)
                        return Fail(TEXT("实际选位参数未切换"));
                    if (Case == TEXT("DebugPlacement") && (Store->Get(P::StoneWallCost)!=3 ||
                        Store->Get(P::BlueprintMaxParts)!=3 || Store->Get(P::BlueprintMaxRoots)!=3 || Store->Get(P::BlueprintRounds)!=4 ||
                        Store->Get(P::ShellRadiusCm)!=60 || Store->Get(P::ShellDamage)!=22 ||
                        Store->Get(P::ShellInterval)!=.75 || Store->Revision(P::ShellDamage)!=1))
                        return Fail(TEXT("改建、蓝图或炮击参数未整批同步"));
                    if (Case == TEXT("DebugPlacement"))
                    {
                        using namespace Building;
                        if (TurnDegrees(*World,EPart::Foundation)!=30 || TurnDegrees(*World,EPart::Wall)!=180 ||
                            TurnDegrees(*World,EPart::Post)!=180 || TurnDegrees(*World,EPart::Fence)!=60 ||
                            TurnDegrees(*World,EPart::Decor)!=45 || TurnDegrees(*World,EPart::Deck)!=180)
                            return Fail(TEXT("旋转步长未整批同步"));
                    }
                    if (Case == TEXT("DebugPlacement") && bWriter)
                    {
                        if (Phase == 2)
                        {
                            Submission = Pawn->SubmitBuild(BeforeEdit);
                            ++Phase;
                            return false;
                        }
                        if (Pawn->GetBuildReply().Operation != Submission) return false;
                        if (Phase == 3)
                        {
                            if (Pawn->GetBuildReply().Result != Building::EPlacement::Stale)
                                return Fail(TEXT("旧蓝图报价未过期"));
                            BeforeEdit.PlacementRevision = Building::PlacementVersion(*World);
                            Submission = Pawn->SubmitBuild(BeforeEdit);
                            ++Phase;
                            return false;
                        }
                        if (Pawn->GetBuildReply().Result != Building::EPlacement::Limit)
                            return Fail(TEXT("超出新上限的四件蓝图未拒绝"));
                    }
                }
            }
            UE_LOG(LogTemp,Display,TEXT("Network%s OK writer=%d scene_crc=%08x"),*Case,bWriter,Surface);
            return true;
        }
    };
}

#define GH_DEBUG_NETWORK_TEST(Name) \
    IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGH##Name##NetworkTest, "GalaxyHaven.Network." #Name, \
        EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter) \
    bool FGH##Name##NetworkTest::RunTest(const FString&) \
    { \
        const auto Run = MakeShared<GH::DebugTests::FRun>(*this,FString(TEXT(#Name))); \
        ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run] { return Run->Tick(); })); \
        return true; \
    }

GH_DEBUG_NETWORK_TEST(DebugSave)
GH_DEBUG_NETWORK_TEST(TuningRestart)
GH_DEBUG_NETWORK_TEST(DebugLocal)
GH_DEBUG_NETWORK_TEST(DebugAuthority)
GH_DEBUG_NETWORK_TEST(DebugPlacement)
GH_DEBUG_NETWORK_TEST(DebugLateJoin)
GH_DEBUG_NETWORK_TEST(DebugCombat)
GH_DEBUG_NETWORK_TEST(DebugMovement)
GH_DEBUG_NETWORK_TEST(DebugDomains)
#undef GH_DEBUG_NETWORK_TEST
#endif
