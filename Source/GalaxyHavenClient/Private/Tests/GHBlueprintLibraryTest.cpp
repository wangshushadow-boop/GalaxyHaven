#include "Building/GHBlueprintLibrary.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/SGHBlueprintPanel.h"
#include "Building/GHBlueprintComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "HAL/FileManager.h"
#include "Planet/SGHPlanetView.h"
#include "Planet/GHPlanetCharacter.h"
#include "GameFramework/PlayerController.h"
#include "Tests/AutomationCommon.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/SViewport.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"

namespace GH::Building::LibraryTest
{
    TSharedPtr<SWidget> Find(const TSharedRef<SWidget>& Root, FName Name)
    {
        if (Root->GetType() == Name || Root->GetTag() == Name) return Root;
        auto* Children = Root->GetChildren();
        for (int32 I = 0; I < Children->Num(); ++I)
            if (auto Match = Find(Children->GetChildAt(I), Name)) return Match;
        return nullptr;
    }

    bool Click(const TSharedRef<SWidget>& Root, FName Name)
    {
        const auto Button = Find(Root, Name);
        if (!Button || !Button->GetVisibility().IsVisible()) return false;
        auto& Slate = FSlateApplication::Get();
        const auto Window = Slate.FindWidgetWindow(Button.ToSharedRef());
        if (!Window) return false;
        const auto& Geo = Button->GetCachedGeometry();
        const FVector2D Center = Geo.LocalToAbsolute(Geo.GetLocalSize()*.5f);
        auto Path = Slate.LocateWindowUnderMouse(Center, {Window.ToSharedRef()});
        if (!Path.ContainsWidget(Button.Get())) return false;
        const auto Left = EKeys::LeftMouseButton;
        const auto Mouse = [&](TSet<FKey> Keys)
        {
            return FPointerEvent(FSlateApplication::CursorPointerIndex, Center, Center, Keys, Left, 0, FModifierKeysState());
        };
        Slate.RoutePointerMoveEvent(Path, Mouse({}), false);
        Slate.RoutePointerDownEvent(Path, Mouse({Left}));
        Slate.RoutePointerUpEvent(Path, Mouse({}));
        return true;
    }

    void Press(FKey Key)
    {
        const FKeyEvent Event(Key, FModifierKeysState(), 0, false, 0, 0);
        FSlateApplication::Get().ProcessKeyDownEvent(Event);
        FSlateApplication::Get().ProcessKeyUpEvent(Event);
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBlueprintLibraryTest, "GalaxyHaven.Network.BlueprintLibrary",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FGHBlueprintLibraryTest::RunTest(const FString&)
{
    using namespace GH::Building;
    {
        auto Panel = SNew(SBlueprintPanel, nullptr);
        FGHBuildRequest Request;
        Request.Action = EGHBuildAction::Blueprint;
        Request.BlueprintId = FGuid::NewGuid();
        Panel->Candidate = Request;
        TestFalse(TEXT("不可施工预览不能直接确认"), Panel->MatchesPreview(Request));
        Panel->bCandidateReady = true;
        TestTrue(TEXT("相同施工预览可确认"), Panel->MatchesPreview(Request));
        auto Changed = Request;
        Changed.Turns++;
        TestFalse(TEXT("旋转后重新确认"), Panel->MatchesPreview(Changed));
        Changed = Request;
        Changed.bMirror = true;
        TestFalse(TEXT("镜像后重新确认"), Panel->MatchesPreview(Changed));
        Changed = Request;
        Changed.TargetId = 7;
        TestFalse(TEXT("切换吸附构件后重新确认"), Panel->MatchesPreview(Changed));
        Changed = Request;
        Changed.ExpectedFloor.X += 2.;
        TestFalse(TEXT("落点改变重新确认"), Panel->MatchesPreview(Changed));
        Changed = Request;
        Changed.PartitionDigest++;
        TestFalse(TEXT("分区变化须重新确认"), Panel->MatchesPreview(Changed));
        Changed = Request;
        Changed.InventoryRevision++;
        TestFalse(TEXT("库存改变重新确认"), Panel->MatchesPreview(Changed));

        Panel->Locked = Request;
        auto Repeated = Request;
        Repeated.EndOffset = FIntPoint(-2,0);
        ++Repeated.PartitionDigest;
        TestFalse(TEXT("单组预览不能直接放出三组"),Panel->MatchesPreview(Repeated));
        Panel->Candidate = Repeated;
        TestTrue(TEXT("首组基准未变，反向拖动可确认最后预览的三组"),Panel->MatchesPreview(Repeated));
        Changed = Repeated;
        Changed.EndOffset.X = 2;
        TestFalse(TEXT("相同组数但方向相反须重新确认"),Panel->MatchesPreview(Changed));
        Changed = Repeated;
        Changed.InventoryRevision++;
        Panel->Candidate = Changed;
        TestFalse(TEXT("握住期间库存变动，即使末帧报价一致也须重新按下"),Panel->MatchesPreview(Changed));
        Changed = Repeated;
        Changed.Revision++;
        Panel->Candidate = Changed;
        TestFalse(TEXT("他人抢先施工不能改用新版本"),Panel->MatchesPreview(Changed));
        Changed = Repeated;
        Changed.HostId++;
        Panel->Candidate = Changed;
        TestFalse(TEXT("起点被抢占时不能跳到旁边的宿主"),Panel->MatchesPreview(Changed));
        Panel->CancelPress();
        Panel->Candidate = Request;
        TestTrue(TEXT("取消后可重新单击确认一组"),!Panel->Locked && Panel->MatchesPreview(Request));

        // 无根模板没有可供现场采集的地基和宿主。编辑的完整副本须直接保留局部坐标和分组。
        Panel->Source = BlueprintPreset(2);
        Panel->Source.Groups = {{0,{1}}, {1,{2}}};
        Panel->Selected.Ids = {1,2};
        Panel->Selected.Base = 1;
        FBlueprintDesign Copy;
        if (!TestTrue(TEXT("无根模板可完整进入编辑"), Panel->ReadDraft(Copy) == EPlacement::Ready &&
            Copy.Groups == Panel->Source.Groups && Copy.Parts.Num() == 2 &&
            Copy.Parts[1].LocalCm == Panel->Source.Parts[1].LocalCm)) return false;
        Copy.Groups.Reset();
        TestEqual(TEXT("修改副本不污染模板"),Panel->Source.Groups.Num(),2);
        Panel->Source = {};
        auto& Bridge = Panel->Source.Parts.AddDefaulted_GetRef();
        Bridge.Kind = EPart::Deck;
        Bridge.Id = Bridge.Slot = 1;
        Panel->Source.Sockets = {{1,1,false,FIntVector::ZeroValue},{1,2,true,FIntVector(0,40,0)}};
        Panel->Selected.Ids = {1};
        if (!TestTrue(TEXT("无根桥面编辑保留两端与柱距"),Panel->ReadDraft(Copy) == EPlacement::Ready &&
            Copy.Sockets == Panel->Source.Sockets)) return false;
        Panel->TrackPorts(Copy);
        TestTrue(TEXT("桥面识别近柱主端"),Panel->bBridgeSeat && Panel->PlacementPorts == 2);
        Panel->RefitSerial = 17;
        Panel->Adjust(1,false);
        Panel->Adjust(1,true);
        TestTrue(TEXT("原位改造禁止旋转抬高"), !Panel->Turns && !Panel->Lift);
        Panel->RefitSerial = 0;

        TArray<FBuildSite> Records;
        Records.SetNum(2);
        for (auto& Record : Records)
        {
            Record.Id = FGuid::NewGuid();
            Record.Built.AddDefaulted_GetRef().Id = 7;
        }
        TestTrue(TEXT("首次收到原址列表"), Panel->UpdateSiteVersions(Records));
        TestFalse(TEXT("列表相同不刷新"), Panel->UpdateSiteVersions(Records));
        Records[0].Revision++;
        TestTrue(TEXT("同数量版本改变刷新"), Panel->UpdateSiteVersions(Records));
        Records[1].Id = FGuid::NewGuid();
        TestTrue(TEXT("同数量替换原址刷新"), Panel->UpdateSiteVersions(Records));
        Panel->MatchSites(Records, 7);
        TestTrue(TEXT("多个原址优先最新"), Panel->TargetSite == Records[1].Id);
        Panel->CycleSite();
        Panel->MatchSites(Records, 7);
        TestTrue(TEXT("持续瞄准保留手选原址"), Panel->TargetSite == Records[0].Id);
        Panel->CycleSite();
        TestTrue(TEXT("原址轮转"), Panel->TargetSite == Records[1].Id);
        Panel->MatchSites(Records, 8);
        TestFalse(TEXT("非原址目标清空候选"), Panel->TargetSite.IsValid());
    }
    const FString Profile = FGuid::NewGuid().ToString();
    const FString Root = FPaths::ProjectSavedDir() / TEXT("Building/Blueprints") / Profile;
    auto& Files = IFileManager::Get();
    ON_SCOPE_EXIT { Files.DeleteDirectory(*Root, false, true); };

    const FBlueprintDesign Platform = BlueprintPreset(0);
    FBlueprintLibrary Library(Profile);
    FBlueprintEntry A, B;
    FString Error;
    TestFalse(TEXT("非法档位"), FBlueprintLibrary(TEXT("../bad")).Save(A, TEXT("测试"), Platform, Error));
    TestFalse(TEXT("空名称"), Library.Save(A, TEXT(" "), Platform, Error));
    TestFalse(TEXT("控制字符"), Library.Save(A, TEXT("前\n哨"), Platform, Error));
    TestFalse(TEXT("名称上限"), Library.Save(A, FString::ChrN(33, TEXT('屋')), Platform, Error));
    TestFalse(TEXT("空设计"), Library.Save(A, TEXT("前哨"), {}, Error));
    if (!TestTrue(TEXT("保存中文名"), Library.Save(A, TEXT("前哨"), Platform, Error))) return false;
    if (!TestTrue(TEXT("同名另存"), Library.Save(B, A.Name, A.Design, Error))) return false;
    TestTrue(TEXT("独立身份和一致内容"), A.Id != B.Id && A.Digest == B.Digest);
    FBlueprintEntry Loaded;
    TestTrue(TEXT("快捷栏按身份、修订、摘要读取组合"), Library.Read(A.Id,A.Revision,A.Digest,Loaded) &&
        Loaded.Name == A.Name && Loaded.Design.Parts.Num() == A.Design.Parts.Num());
    TestFalse(TEXT("摘要不符拒绝"), Library.Read(A.Id,A.Revision,A.Digest ^ 1u,Loaded));
    const auto Stale = A;
    TestTrue(TEXT("改名"), Library.Save(A, TEXT("前哨二号"), A.Design, Error));
    TestTrue(TEXT("名称不影响摘要"), A.Id == Stale.Id && Stale.Digest == A.Digest);
    TestTrue(TEXT("只改名保留快捷格，加载最新名称"), Library.Read(Stale.Id,Stale.Revision,Stale.Digest,Loaded) && Loaded.Name == A.Name);
    auto Other = Stale;
    TestFalse(TEXT("旧窗口写入"), Library.Save(Other, TEXT("冲突"), Platform, Error));
    TestFalse(TEXT("旧窗口删除"), Library.Remove(Other, Error));
    TestTrue(TEXT("替换设计"), Library.Save(A, A.Name, BlueprintPreset(1), Error));
    TestFalse(TEXT("覆盖设计使旧快捷格失效"), Library.Read(Stale.Id,Stale.Revision,Stale.Digest,Loaded));
    TestTrue(TEXT("覆盖更新修订"), A.Id == Stale.Id && A.Digest != B.Digest && A.Revision > Stale.Revision);
    TestTrue(TEXT("独立档位"), FBlueprintLibrary(FGuid::NewGuid().ToString()).List().IsEmpty());

    const FString Filename = Root / (A.Id.ToString() + TEXT(".json"));
    const FString Temp = Filename + TEXT(".tmp");
    FString Json;
    if (!TestTrue(TEXT("读取磁盘"), FFileHelper::LoadFileToString(Json, *Filename))) return false;
    const auto Write = [](const FString& Path, const FString& Text)
    {
        return FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    };
    TestTrue(TEXT("未完成临时文件"), Write(Temp, Json.Left(8)));
    TestEqual(TEXT("忽略临时文件"), FBlueprintLibrary(Profile).List().Num(), 2);
    const int32 Revision = A.Revision;
    if (TestTrue(TEXT("设置为只读"), FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*Filename, true)))
    {
        TestFalse(TEXT("只读旧文件"), Library.Save(A, TEXT("写入失败"), Platform, Error));
        FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*Filename, false);
        FString Previous;
        TestTrue(TEXT("失败不改旧内容和草稿"), A.Revision == Revision &&
            FFileHelper::LoadFileToString(Previous, *Filename) && Previous == Json);
    }

    const auto Damaged = [&](const FString& Data)
    {
        if (!Write(Filename, Data)) return false;
        const auto Items = FBlueprintLibrary(Profile).List();
        const auto* Bad = Items.FindByPredicate([&](const FBlueprintEntry& Item){ return Item.Id == A.Id; });
        const auto* Good = Items.FindByPredicate([&](const FBlueprintEntry& Item){ return Item.Id == B.Id; });
        return Bad && !Bad->Error.IsEmpty() && Good && Good->Error.IsEmpty() && Good->Digest == B.Digest;
    };
    TestTrue(TEXT("半截文件独立标记"), Damaged(Json.Left(Json.Len() / 2)));
    TestTrue(TEXT("超限文件"), Damaged(FString::ChrN(256*1024+1, TEXT('x'))));
    TestTrue(TEXT("重复键"), Damaged(TEXT("{\"version\":1,") + Json.Mid(1)));
    FString Future = Json;
    const int32 VersionPos = Future.Find(TEXT("1"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Future.Find(TEXT("\"version\"")));
    if (TestTrue(TEXT("有版本字段"), VersionPos >= 0))
    {
        Future[VersionPos] = TEXT('9');
        TestTrue(TEXT("未知版本"), Damaged(Future));
    }
    for (const auto& Item : Library.List())
        TestTrue(TEXT("逐一移除，不影响其他条目"), Library.Remove(Item, Error));
    TestTrue(TEXT("所有条目已移除"), Library.List().IsEmpty());
    TestFalse(TEXT("删除后快捷格不能继续取出"), Library.Read(B.Id,B.Revision,B.Digest,Loaded));
    // 联机脚本提供独立的测试档位。直接运行文件测试时不触碰玩家的本机蓝图库。
    if (!FParse::Param(FCommandLine::Get(), TEXT("GHBlueprintWriter"))) return true;
    FString Slot;
    FGuid Id;
    if (!TestTrue(TEXT("测试使用专属档位"), FParse::Value(FCommandLine::Get(), TEXT("GHBlueprintProfile="), Slot) &&
        FGuid::ParseExact(Slot, EGuidFormats::Digits, Id) && Id.IsValid() && FBlueprintLibrary().List().IsEmpty())) return false;
    struct FInput
    {
        int32 Step = 0;
        int32 Revision = 0;
        double Begin = FPlatformTime::Seconds();
        double Next = 0;
    };
    auto Run = MakeShared<FInput>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run]
    {
        const double Now = FPlatformTime::Seconds();
        if (Now - Run->Begin > 45.)
        {
            AddError(FString::Printf(TEXT("蓝图界面输入超时，步骤 %d"), Run->Step));
            return true;
        }
        if (Now < Run->Next) return false;
        auto& Slate = FSlateApplication::Get();
        if (!Slate.GetGameViewport() || !GEngine->GameViewport) return false;
        const auto RootWidget = Slate.GetGameViewport().ToSharedRef();
        const auto View = StaticCastSharedPtr<SGHPlanetView>(LibraryTest::Find(RootWidget, "SGHPlanetView"));
        const auto Panel = StaticCastSharedPtr<SBlueprintPanel>(LibraryTest::Find(RootWidget, "BlueprintPanel"));
        const auto* Scene = GEngine->GameViewport->GetWorld()->GetGameState<AGHGalaxyGameState>();
        if (!View || !Panel || !Panel->Service() || !Scene || !Scene->IsBuildingReady()) return false;
        using EMode = SBlueprintPanel::EMode;
        switch (Run->Step)
        {
        case 0:
            if (!View->HasKeyboardFocus()) return false;
            if (!View->IsMouseLook()) LibraryTest::Press(EKeys::P);
            if (!View->IsMouseLook()) return false;
            Run->Revision = Scene->GetBuildRevision();
            LibraryTest::Press(EKeys::Tab);
            break;
        case 1:
            if (!LibraryTest::Click(RootWidget, "BagTab4")) return false;
            break;
        case 2:
            if (!LibraryTest::Click(RootWidget, "BlueprintOpen")) return false;
            if (!TestTrue(TEXT("蓝图入口释放光标"), Panel->Mode == EMode::Browse && !View->IsMouseLook())) return true;
            break;
        case 3:
            if (!LibraryTest::Click(RootWidget, "BlueprintCustomize")) return false;
            if (!TestTrue(TEXT("预设定制"), Panel->Mode == EMode::Edit && Panel->Selected.Ids.Num() == 4)) return true;
            break;
        case 4:
            if (!LibraryTest::Click(RootWidget, "AssemblyEdit")) return false;
            if (!TestTrue(TEXT("复制成独立草稿"), Panel->AssemblyDraft.IsSet())) return true;
            break;
        case 5:
            if (!LibraryTest::Click(RootWidget, "AssemblyPart2")) return false;
            break;
        case 6:
            if (!LibraryTest::Click(RootWidget, "AssemblyPart3")) return false;
            break;
        case 7:
            if (!LibraryTest::Click(RootWidget, "AssemblyGroup")) return false;
            if (!TestTrue(TEXT("两根支柱合为一个子组"), Panel->AssemblyDraft->Design.Groups.Num() == 1 &&
                Panel->AssemblyDraft->Marked.Num() == 2)) return true;
            break;
        case 8:
            if (!LibraryTest::Click(RootWidget, "AssemblyPart4")) return false;
            break;
        case 9:
            if (!LibraryTest::Click(RootWidget, "AssemblyGroup")) return false;
            if (!TestTrue(TEXT("子组与其他件嵌套不改来源"), Panel->AssemblyDraft->Design.Groups.Num() == 2 &&
                Panel->AssemblyDraft->Design.Groups[1].Parent == 1 && Panel->Source.Groups.IsEmpty())) return true;
            break;
        case 10:
            if (!LibraryTest::Click(RootWidget, "AssemblyUngroup")) return false;
            if (!TestTrue(TEXT("解散父组保留子组"), Panel->AssemblyDraft->Design.Groups.Num() == 1)) return true;
            break;
        case 11:
            if (!LibraryTest::Click(RootWidget, "AssemblyUndo")) return false;
            if (!TestTrue(TEXT("撤销恢复嵌套和原零件"), Panel->AssemblyDraft->Design.Groups.Num() == 2 &&
                Panel->AssemblyDraft->Design.Parts.Num() == 4 && Scene->GetBuildRevision() == Run->Revision)) return true;
            break;
        case 12:
            if (!LibraryTest::Click(RootWidget, "BlueprintName")) return false;
            LibraryTest::Press(EKeys::I);
            LibraryTest::Press(EKeys::R);
            if (!TestTrue(TEXT("命名框不触发退出或旋转"), Panel->Mode == EMode::Edit && !Panel->Turns)) return true;
            Panel->TitleBox->SetText(INVTEXT("联机面板测试"));
            break;
        case 13:
            if (!LibraryTest::Click(RootWidget, "BlueprintSave")) return false;
            if (!TestTrue(TEXT("实际保存并回到我的蓝图"), Panel->Mode == EMode::Browse &&
                Panel->Entries.Num() == 1 && Panel->Entries[0].Name == TEXT("联机面板测试") &&
                Panel->Entries[0].Design.Groups.Num() == 2 && Panel->Entries[0].Design.Groups[1].Parent == 1)) return true;
            break;
        case 14:
            if (!LibraryTest::Click(RootWidget, "BlueprintPlace")) return false;
            if (!TestTrue(TEXT("预设副本进入整体预览"), Panel->Mode == EMode::Place)) return true;
            break;
        case 15:
            if (Panel->Registering) return false;
            if (!TestTrue(TEXT("登记设计并捕获准星"), Panel->Service()->Handle().IsValid() && View->IsMouseLook())) return true;
            LibraryTest::Press(EKeys::R);
            LibraryTest::Press(EKeys::P);
            if (!TestTrue(TEXT("单次旋转和释放光标"), Panel->Turns == 1 && !View->IsMouseLook())) return true;
            break;
        case 16:
            if (!LibraryTest::Click(RootWidget, "BlueprintMirror")) return false;
            if (!TestTrue(TEXT("镜像按钮"), Panel->bMirror)) return true;
            break;
        case 17:
        {
            // 只模拟已查询过的超时，测试不向服务端发送虚构的施工号。
            auto* PC = Cast<APlayerController>(Panel->Service()->GetOwner());
            auto* Pawn = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
            if (!Pawn) return false;
            Panel->SubmittedBy = Pawn;
            Panel->Operation = MAX_int32;
            Panel->bRetried = true;
            Panel->Deadline = 0;
            Panel->Poll();
            TestTrue(TEXT("同步超时解除施工锁并清除预览"), !Panel->Operation && !Panel->Candidate &&
                Panel->Notice.Contains(TEXT("超时")));
            Panel->Operation = MAX_int32;
            Panel->bRetried = false;
            Panel->Poll();
            TestTrue(TEXT("原角色失效不重放旧请求"), !Panel->Operation && !Panel->bRetried);
            LibraryTest::Press(EKeys::B);
            if (!TestTrue(TEXT("B 不退出蓝图预览"), Panel->Mode == EMode::Place)) return true;
            LibraryTest::Press(EKeys::Escape);
            if (!TestTrue(TEXT("取消预览回到蓝图库"), Panel->Mode == EMode::Browse && !Panel->Candidate)) return true;
            LibraryTest::Press(EKeys::Escape);
            if (!TestTrue(TEXT("从蓝图库返回背包"), !Panel->Active() && !View->IsMouseLook())) return true;
            LibraryTest::Press(EKeys::Tab);
            if (!TestTrue(TEXT("退出释放预览，恢复进入前视角，不改变建筑"), !Panel->Active() &&
                View->IsMouseLook() && Scene->GetBuildRevision() == Run->Revision && !Panel->Operation)) return true;
            LibraryTest::Press(EKeys::Tab);
            break;
        }
        case 18:
            if (!LibraryTest::Click(RootWidget, "BagTab4")) return false;
            break;
        case 19:
            if (!LibraryTest::Click(RootWidget, "MyDesigns")) return false;
            break;
        case 20:
        {
            const auto Window = Slate.FindWidgetWindow(View.ToSharedRef());
            const auto Source = LibraryTest::Find(RootWidget,"BagDesign0");
            const auto SlotButton = LibraryTest::Find(RootWidget,"Hotbar1");
            if (!Window || !Source || !SlotButton) return false;
            const auto Center = [](const FGeometry& Geo)
            { return FVector2D(Geo.LocalToAbsolute(Geo.GetLocalSize()*.5f)); };
            const auto From = Center(Source->GetCachedGeometry()), To = Center(SlotButton->GetCachedGeometry());
            const auto Left = EKeys::LeftMouseButton;
            const auto Cursor = FSlateApplication::CursorPointerIndex;
            auto Path = Slate.LocateWindowUnderMouse(From,{Window.ToSharedRef()});
            if (!Path.ContainsWidget(Source.Get())) return false;
            Slate.RoutePointerDownEvent(Path,FPointerEvent(Cursor,From,From,{Left},Left,0,{}));
            if (!TestTrue(TEXT("从背包拖动组合"),View->HasMouseCapture())) return true;
            auto Target = Slate.LocateWindowUnderMouse(To,{Window.ToSharedRef()});
            Slate.RoutePointerMoveEvent(Target,FPointerEvent(Cursor,To,From,{Left},EKeys::Invalid,0,{}),false);
            Slate.RoutePointerUpEvent(Target,FPointerEvent(Cursor,To,To,{},Left,0,{}));
            if (!TestTrue(TEXT("拖到快捷格不登记、不施工"),!View->HasMouseCapture() && !Panel->Registering &&
                !Panel->Active() && !Panel->Operation && Scene->GetBuildRevision() == Run->Revision)) return true;
            LibraryTest::Press(EKeys::One);
            if (!TestTrue(TEXT("开包选中不施工"), !Panel->Registering && !Panel->Active())) return true;
            LibraryTest::Press(EKeys::Tab);
            break;
        }
        case 21:
            if (Panel->Registering) return false;
            if (!TestTrue(TEXT("合上背包后加载快捷组合"),Panel->Quick() && Panel->Service()->Handle().IsValid() &&
                Panel->Service()->Sites().IsEmpty() && Scene->GetBuildRevision() == Run->Revision)) return true;
            LibraryTest::Press(EKeys::Three);
            TestTrue(TEXT("数字格切走，私人组合不新增原址"),!Panel->Active() && !Panel->Operation &&
                Panel->Service()->Sites().IsEmpty() && Scene->GetBuildRevision() == Run->Revision);
            return true;
        }
        ++Run->Step;
        Run->Next = Now + .15;
        return false;
    }));
    return true;
}
#endif
