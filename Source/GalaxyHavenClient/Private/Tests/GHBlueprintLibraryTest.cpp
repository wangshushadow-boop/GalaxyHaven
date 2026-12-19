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
        Changed.InventoryRevision++;
        TestFalse(TEXT("库存改变重新确认"), Panel->MatchesPreview(Changed));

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
    const auto Stale = A;
    TestTrue(TEXT("改名"), Library.Save(A, TEXT("前哨二号"), A.Design, Error));
    TestTrue(TEXT("名称不影响摘要"), A.Id == Stale.Id && Stale.Digest == A.Digest);
    auto Other = Stale;
    TestFalse(TEXT("旧窗口写入"), Library.Save(Other, TEXT("冲突"), Platform, Error));
    TestFalse(TEXT("旧窗口删除"), Library.Remove(Other, Error));
    TestTrue(TEXT("替换设计"), Library.Save(A, A.Name, BlueprintPreset(1), Error));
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
    TestTrue(TEXT("超限文件"), Damaged(FString::ChrN(65537, TEXT('x'))));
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
            if (!View->IsMouseLook()) LibraryTest::Press(EKeys::Escape);
            if (!View->IsMouseLook()) return false;
            Run->Revision = Scene->GetBuildRevision();
            LibraryTest::Press(EKeys::B);
            break;
        case 1:
            if (!LibraryTest::Click(RootWidget, "BlueprintOpen")) return false;
            if (!TestTrue(TEXT("蓝图入口释放光标"), Panel->Mode == EMode::Browse && !View->IsMouseLook())) return true;
            break;
        case 2:
            if (!LibraryTest::Click(RootWidget, "BlueprintCustomize")) return false;
            if (!TestTrue(TEXT("预设定制"), Panel->Mode == EMode::Edit && Panel->Selected.Ids.Num() == 4)) return true;
            break;
        case 3:
            if (!LibraryTest::Click(RootWidget, "BlueprintName")) return false;
            LibraryTest::Press(EKeys::B);
            LibraryTest::Press(EKeys::R);
            if (!TestTrue(TEXT("命名框不触发退出或旋转"), Panel->Mode == EMode::Edit && !Panel->Turns)) return true;
            Panel->TitleBox->SetText(INVTEXT("联机面板测试"));
            break;
        case 4:
            if (!LibraryTest::Click(RootWidget, "BlueprintSave")) return false;
            if (!TestTrue(TEXT("实际保存并回到我的蓝图"), Panel->Mode == EMode::Browse &&
                Panel->Entries.Num() == 1 && Panel->Entries[0].Name == TEXT("联机面板测试"))) return true;
            break;
        case 5:
            if (!LibraryTest::Click(RootWidget, "BlueprintPlace")) return false;
            if (!TestTrue(TEXT("预设副本进入整体预览"), Panel->Mode == EMode::Place)) return true;
            break;
        case 6:
            if (Panel->Registering) return false;
            if (!TestTrue(TEXT("登记设计并捕获准星"), Panel->Service()->Handle().IsValid() && View->IsMouseLook())) return true;
            LibraryTest::Press(EKeys::R);
            LibraryTest::Press(EKeys::Escape);
            if (!TestTrue(TEXT("单次旋转和释放光标"), Panel->Turns == 1 && !View->IsMouseLook())) return true;
            break;
        case 7:
            if (!LibraryTest::Click(RootWidget, "BlueprintMirror")) return false;
            if (!TestTrue(TEXT("镜像按钮"), Panel->bMirror)) return true;
            break;
        case 8:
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
            TestTrue(TEXT("退出释放预览，恢复进入前视角，不改变建筑"), !Panel->Active() &&
                View->IsMouseLook() && Scene->GetBuildRevision() == Run->Revision && !Panel->Operation);
            return true;
        }
        }
        ++Run->Step;
        Run->Next = Now + .15;
        return false;
    }));
    return true;
}
#endif
