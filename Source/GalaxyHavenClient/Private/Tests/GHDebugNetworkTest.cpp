#include "UI/GHResultText.h"
#include "Debug/GHDebug.h"
#include "Economy/GHTradePlans.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "UI/Debug/GHDebugWindowSubsystem.h"
#include "UI/Debug/SGHDebugPanel.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "UI/Surface/SGHPlanetView.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "EngineUtils.h"
#include "Data/GHOfferCatalog.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHStock.h"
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
    static bool CheckSources(FAutomationTestBase& Test, APlayerController& PC, const AGHGalaxyGameState& State, bool bReloaded)
    {
        const auto* BuyMetalPrice = GH::Debug::Find(TEXT("Economy.BuyMetalPrice"));
        if (!BuyMetalPrice) return false;
        auto* World = PC.GetWorld();
        const auto* Store = World->GetSubsystem<UGHDebugTuning>();
        const auto* Inventory = PC.FindComponentByClass<UGHInventoryComponent>();
        if (!Store || !Inventory) return false;
        if (!Store->UsesProjectFile(P::FreeDepth) || Store->UsesProjectFile(BuyMetalPrice->Id) ||
            Store->PracticeEnabled()) return false;
        int32 Checked = 0;
        for (const auto& D : Debug::Definitions())
        {
            // 帧率与模拟丢包来自各进程的引擎启动参数，允许不同。
            if (!FCString::Strcmp(D.Domain, TEXT("Network"))) continue;
            const double Expected = D.Id == P::NewSeed ? double(State.GetChart().Generation.TerrainSeed) :
                D.Id == P::NewDiameter ? double(State.GetChart().Generation.DiameterM) :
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
        const bool bConfigured = Store->UsesProjectFile(P::BuildPixels);
        if (!Test.TestEqual(TEXT("移动阈值来自已重载的配置"), bConfigured, bReloaded)) return false;
        const auto CheckOverride = [&](float Changed)
        {
            Pixels->Set(Changed, ECVF_SetByCode);
            const bool bApplied = Test.TestEqual(TEXT("控制台覆盖移动阈值"), Store->Get(P::BuildPixels), double(Changed), 0.) &&
                Test.TestEqual(TEXT("控制台覆盖基线"), Store->Baseline(P::BuildPixels), double(Changed), 0.) &&
                Test.TestFalse(TEXT("覆盖后不再使用 INI 阈值"), Store->UsesProjectFile(P::BuildPixels));
            Pixels->Unset(ECVF_SetByCode);
            return Test.TestEqual(TEXT("撤回后恢复移动阈值"), Store->Get(P::BuildPixels), Before, 0.) &&
                Test.TestEqual(TEXT("撤回后恢复基线"), Store->Baseline(P::BuildPixels), Before, 0.) &&
                Test.TestEqual(TEXT("撤回后恢复阈值来源"), Store->UsesProjectFile(P::BuildPixels), bConfigured) && bApplied;
        };
        if (!CheckOverride(Before == 17. ? 18.f : 17.f)) return false;
        // 重启后项目值为 7，显式设为引擎注册时的 4 也必须覆盖项目值。
        const double Initial = Debug::Read(nullptr, P::BuildPixels);
        if (Before != Initial && !CheckOverride(float(Initial))) return false;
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
        FGHInventorySnapshot BeforeInventory;
        TWeakObjectPtr<AGHHomeScene> Scene;
        FRun(FAutomationTestBase& InTest, FString InCase) : Test(InTest), Case(MoveTemp(InCase)) {}

        bool Fail(const TCHAR* Reason)
        {
            Test.AddError(FString::Printf(TEXT("%s 阶段 %d 失败 %s"),*Case,Phase,Reason));
            return true;
        }

        bool Tick()
        {
            const auto* BuyMetalPrice = GH::Debug::Find(TEXT("Economy.BuyMetalPrice"));
            if (!BuyMetalPrice) return Fail(TEXT("未找到测试所需的报价参数"));
            if (FPlatformTime::Seconds() - Started > 80.) return Fail(TEXT("等待调参或场景同步超时"));
            auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            auto* PC = World ? World->GetFirstPlayerController() : nullptr;
            auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
            auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
            if (!Pawn || !State || !State->Planet().Structures().IsReady() || !State->Planet().Scene() ||
                !State->Planet().Scene()->IsReady()) return false;
            auto* Service = PC->FindComponentByClass<UGHDebugComponent>();
            if (Case == TEXT("TuningRestart"))
            {
                using namespace Building;
                auto* Camera = Cast<ACameraActor>(PC->GetViewTarget());
                if (!Camera) return false;
                if (Debug::Enabled() || (Service && Service->SessionId())) return Fail(TEXT("重启时仍启用调参"));
                if (Debug::Read(World,BuyMetalPrice->Id)!=Debug::Read(nullptr,BuyMetalPrice->Id))
                    return Fail(TEXT("重启后金属买价没有采用业务表默认值"));
                const auto Settings = Tuning(*World);
                if (Settings.SnapDepthCm!=450 || Settings.FreeDepthCm!=260 ||
                    Settings.SnapEnterCm!=18 || Settings.SnapExitCm!=22 || State->GetChart().Generation.DiameterM!=210 ||
                    Debug::Read(World,P::BuildPixels)!=7.) return Fail(TEXT("重启后未读取保存的本机和专服配置"));
                if (Camera->GetCameraComponent()->FieldOfView != 103.f) return false;
                if (!CheckSources(Test,*PC,*State,true)) return Fail(TEXT("关闭调试后基线与玩法不一致"));
                UE_LOG(LogTemp,Display,TEXT("NetworkTuningRestart OK depth=260/450 snap=18/22 diameter=210 fov=103"));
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
                Scene = State->Planet().Scene();
                Surface = Scene->PlateauCRC();
                Build = State->Planet().Structures().Revision();
                Terrain = State->Planet().Revision();
            }
            if (Scene.Get() != State->Planet().Scene() || Scene->PlateauCRC() != Surface ||
                State->Planet().Structures().Revision() != Build || State->Planet().Revision() != Terrain)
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
                    if (!CheckSources(Test,*PC,*State,false)) return Fail(TEXT("开启调试后基线与玩法不一致"));
                    if (!Sub || Sub->GetWindow() || !GEngine->GameViewport->GetWindow())
                        return Fail(TEXT("启动时应隐藏调参窗口"));
                    auto& Slate = FSlateApplication::Get();
                    Slate.ProcessWindowActivatedEvent(FWindowActivateEvent(FWindowActivateEvent::EA_Activate,
                        GEngine->GameViewport->GetWindow().ToSharedRef()));
                    Slate.ProcessKeyDownEvent(FKeyEvent(EKeys::F10,FModifierKeysState(),0,false,0,0));
                    if (!Sub->GetPanel()) return Fail(TEXT("按 F10 未打开调参窗口"));
                    const auto Info = [&Sub](P Id) { return Sub->GetPanel()->ParameterInfo(Id).ToString(); };
                    if (!Info(P::FreeDepth).Contains(TEXT("项目设置 INI")) ||
                        !Info(BuyMetalPrice->Id).Contains(TEXT("业务 CSV")) ||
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
                const auto& Price = Debug::Def(BuyMetalPrice->Id);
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
                    Panel->BeginDrag(P::SnapDepth);
                    for (int32 N : {380,420,500,450}) Panel->Edit(P::SnapDepth,N);
                    Panel->EndDrag();
                    ++Phase;
                    return false;
                }
                else if (Phase==2)
                {
                    if (Store->Get(P::SnapDepth)!=450) return false;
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
                        Text.Contains(TEXT("Building.SnapDepthCm="))) return Fail(TEXT("无效草稿被保存或改变了生效值"));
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
                    const auto Quote = GH::Economy::Price(State->Catalogs().Offers().Shops.Find(1004), World);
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
                if (Building::Tuning(*World).SnapDepthCm!=450 || Building::Tuning(*World).FreeDepthCm!=260 ||
                    Building::Tuning(*World).SnapEnterCm!=18 || Building::Tuning(*World).SnapExitCm!=22 ||
                    State->GetChart().Generation.DiameterM!=Store->Baseline(P::NewDiameter)) return Fail(TEXT("本次选位或下局参数生效时机错误"));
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
                            Pawn->Hands().EquipEntry(GH::Pack::EEntry::Gun);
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
                    Edits.Append({{P::ShellRadiusCm,60},{P::ShellDamage,22},{P::ShellInterval,.75},
                        {P::FreeDepth,250},{P::SnapDepth,425},{P::Skin,.75},{P::Reach,1180}});
                if (Case == TEXT("DebugDomains")) { Id=BuyMetalPrice->Id; Expected=18; Edits={{Id,Expected}}; }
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
                            // 先拿到真实报价，分别验证旧版本和伪造摘要都不能施工。
                            auto* Book = PC->FindComponentByClass<UGHBlueprintComponent>();
                            const auto* Bag = PC->FindComponentByClass<UGHInventoryComponent>();
                            if (!Book || !Bag) return Fail(TEXT("缺失蓝图或背包组件"));
                            if (!Bag->GetSnapshot().Revision) return false;
                            if (!Registration)
                            {
                                Building::FBlueprintDesign Design;
                                for (int32 N = 0; N < 4; ++N)
                                {
                                    auto& P = Design.Parts.AddDefaulted_GetRef();
                                    P.Id = N+1;
                                    P.Kind = Building::EPart::Module;
                                    P.Spec.Shape = EGHShape::Cube;
                                    P.Spec.Material = 1;
                                    P.LocalCm = FIntVector((N%2)*20,(N/2)*20,10);
                                }
                                Registration = Book->Register(Design);
                                if (!Registration) return Fail(TEXT("未能发起组合登记"));
                                return false;
                            }
                            if (Book->Completed() != Registration) return false;
                            if (!Book->Handle().IsValid()) return Fail(TEXT("无法登记四块木方"));
                            const FVector Up = Pawn->GetActorUpVector();
                            for (int32 I = 0; I < 24; ++I)
                            {
                                const FVector Eye = Pawn->GetActorLocation() + Up*150. +
                                    Pawn->GetActorForwardVector().RotateAngleAxis(15.*I, Up)*480.;
                                Building::FConstructionPlan Plan;
                                if (Book->Preview(Eye, -Up, 0, false, Plan, BeforeEdit) ==
                                    Building::EPlacement::Ready)
                                {
                                    if (!Plan.BlueprintDraft.IsEmpty() || Plan.Added.Num() != 4 || Plan.SkippedCount ||
                                        Plan.Cost.Required(Stock::Index(1,EGHShape::Cube)) != 4 || !BeforeEdit.PartitionDigest ||
                                        BeforeEdit.InventoryRevision != Bag->GetSnapshot().Revision ||
                                        !State->Planet().Structures().Pieces().IsEmpty())
                                        return Fail(TEXT("调参前应一次报价四块木方，现场不变"));
                                    BeforeInventory = Bag->GetSnapshot();
                                    break;
                                }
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
                            Request = Service->Submit({{P::SnapEnter,21},{P::SnapExit,18},{P::ShellDamage,99}});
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
                if (Id==BuyMetalPrice->Id)
                {
                    if (State->Catalogs().Offers().Shops.Revision < Store->Revision(Id)) return false;
                    const auto Quote = GH::Economy::Price(State->Catalogs().Offers().Shops.Find(1004), World);
                    if (!Quote || Quote->Coins!=-18) return Fail(TEXT("金属报价没有切换"));
                    // 只留一份木材，验证非默认费用下的真实背包点击和专服扣料。
                    auto* Bag = PC->FindComponentByClass<UGHInventoryComponent>();
                    if (!Bag || !Bag->GetSnapshot().Revision || !Pawn->GetPlayerState() || !Pawn->CanSendInput()) return false;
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
                                    FGHActorIntent(*Pawn),1-Wood);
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
                            if (!SlateTests::PlanetView()) return false;
                            SlateTests::SendWalkKey(EKeys::I,true);
                            SlateTests::SendWalkKey(EKeys::I,false);
                            Bag->ServerBuildChest(FGHActorIntent::From(Bag->GetOwner()), Stock.Revision,3);
                            ++Phase;
                            return false;
                        }
                        if (Phase==5 || Phase==7)
                        {
                            const auto Stale = UI::ResultText(GH::Interaction::EVerb::OpenChest, EGHResult::Stale);
                            if (!SlateTests::BagNotice().EqualTo(Stale)) return false;
                            if (Bag->HasChest() || Wood!=1) return Fail(TEXT("过期报价不应建箱或扣料"));
                            ++Phase;
                            return false;
                        }
                        if (Phase==6)
                        {
                            // 提示消失后再收到相同拒绝，也必须在背包页重新显示。
                            if (!SlateTests::BagNotice().IsEmpty()) return false;
                            Bag->ServerBuildChest(FGHActorIntent::From(Bag->GetOwner()), Stock.Revision,3);
                            ++Phase;
                            return false;
                        }
                        if (Phase==8)
                        {
                            if (!SlateTests::UsePackItem(TEXT("PackChest"))) return false;
                            ++Phase;
                            return false;
                        }
                        if (Phase==9)
                        {
                            if (!Bag->HasChest() || Wood ||
                                !SlateTests::BagNotice().EqualTo(INVTEXT("箱子已建好，靠近后按 E 打开"))) return false;
                            Bag->ServerBuildChest(FGHActorIntent::From(Bag->GetOwner()), Stock.Revision, Bag->ChestCost());
                            ++Phase;
                            return false;
                        }
                        if (Phase==10)
                        {
                            const auto Already = UI::ResultText(GH::Interaction::EVerb::OpenChest, EGHResult::Already);
                            if (!SlateTests::BagNotice().EqualTo(Already)) return false;
                            if (!Bag->HasChest() || Wood) return Fail(TEXT("重复建箱改变了库存或箱子归属"));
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
                    if (Case == TEXT("DebugPlacement") && (Store->Get(P::ShellRadiusCm)!=60 || Store->Get(P::ShellDamage)!=22 ||
                        Store->Get(P::ShellInterval)!=.75 || Store->Revision(P::ShellDamage)!=1))
                        return Fail(TEXT("炮击参数未整批同步"));
                    if (Case == TEXT("DebugPlacement") && (Settings.FreeDepthCm!=250 || Settings.SnapDepthCm!=425 ||
                        Settings.ContactSkinCm!=.75 ||
                        Debug::Read(World,P::Reach)!=1180))
                        return Fail(TEXT("探深、接触容差、坡度或施工射程未整批同步"));
                    if (Case == TEXT("DebugPlacement") && bWriter)
                    {
                        const auto* Book = PC->FindComponentByClass<UGHBlueprintComponent>();
                        const auto* Bag = PC->FindComponentByClass<UGHInventoryComponent>();
                        if (!Book || !Bag || Book->Handle() != BeforeEdit.BlueprintId ||
                            !State->Planet().Structures().Pieces().IsEmpty() ||
                            !FGHInventorySnapshot::StaticStruct()->CompareScriptStruct(&BeforeInventory,&Bag->GetSnapshot(),0))
                            return Fail(TEXT("调参或过期请求改变了登记、现场或库存"));
                        if (Phase == 2)
                        {
                            if (BeforeEdit.PlacementRevision == Building::PlacementVersion(*World))
                                return Fail(TEXT("调参没有使原选位版本过期"));
                            Submission = Pawn->Construction().SubmitBuild(BeforeEdit);
                            if (Submission != 1) return Fail(TEXT("首笔未按原报价提交"));
                            ++Phase;
                            return false;
                        }
                        const auto& Reply = Pawn->Construction().GetBuildReply();
                        if (Reply.Operation != Submission) return false;
                        if (Reply.Action != EGHBuildAction::Blueprint || Reply.Result != Building::EPlacement::Stale ||
                            Reply.PieceId || Reply.bReplay || Reply.Revision != Build ||
                            Reply.InventoryRevision != BeforeEdit.InventoryRevision)
                            return Fail(TEXT("过期组合必须拒绝且不生成构件或费用"));
                        if (Phase == 3)
                        {
                            Building::FConstructionPlan Plan;
                            FGHBuildRequest Fresh;
                            const auto Result = Book->Preview(BeforeEdit.Eye, BeforeEdit.Aim, BeforeEdit.Turns,
                                BeforeEdit.bMirror, Plan, Fresh);
                            if (Result != Building::EPlacement::Ready || !Plan.BlueprintDraft.IsEmpty() ||
                                Plan.Added.Num() != 4 || Plan.SkippedCount || Plan.Shortage ||
                                Plan.Cost.Required(Stock::Index(1,EGHShape::Cube)) != 4 ||
                                Plan.Added.ContainsByPredicate([](const Building::FPiece& Member)
                                    { return !Member.GroundModule() || Member.Spec.Material != 1 ||
                                        Member.Spec.Shape != EGHShape::Cube; }) || !Fresh.PartitionDigest)
                                return Fail(TEXT("同一落点应按新选位规则完整报价四块木方"));
                            BeforeEdit.PlacementRevision = Building::PlacementVersion(*World);
                            if (!FGHBuildRequest::StaticStruct()->CompareScriptStruct(&BeforeEdit, &Fresh, 0))
                                return Fail(TEXT("重新报价除选位版本外应完全一致"));
                            BeforeEdit.PartitionDigest ^= 1u;
                            Submission = Pawn->Construction().SubmitBuild(BeforeEdit);
                            if (Submission != 2) return Fail(TEXT("第二笔未按伪造摘要提交"));
                            UE_LOG(LogTemp,Display,TEXT("DebugPlacement quoted added=%d cubes=%d digest=%08x"),
                                Plan.Added.Num(),Plan.Cost.Required(Stock::Index(1,EGHShape::Cube)),Fresh.PartitionDigest);
                            ++Phase;
                            return false;
                        }
                        UE_LOG(LogTemp,Display,TEXT("DebugPlacement stale=2 parts=0 rev=%d inventory=%d"),
                            Reply.Revision,Reply.InventoryRevision);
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
