#include "Building/GHBlueprintLibrary.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBlueprintSelection.h"
#include "Building/GHBlueprintSession.h"
#include "Building/GHBlueprintComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "HAL/FileManager.h"
#include "UI/Surface/SGHPlanetView.h"
#include "Planet/GHPlanetCharacter.h"
#include "GameFramework/PlayerController.h"
#include "Tests/AutomationCommon.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/SViewport.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Base64.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBlueprintLibraryTest, "GalaxyHaven.Network.BlueprintLibrary",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FGHBlueprintLibraryTest::RunTest(const FString&)
{
    using namespace GH::Building;
    FBlueprintDesign Platform;
    for (int32 I = 0; I < 2; ++I)
    {
        auto& Rod = Platform.Parts.AddDefaulted_GetRef();
        Rod.Kind = EPart::Module;
        Rod.Id = I+1;
        Rod.Spec.Shape = EGHShape::Rod1;
        Rod.Spec.Material = 1;
        Rod.LocalCm = FIntVector(I*20,0,50);
    }
    {
        FBlueprintSelection Selection;
        FGHBuildRequest Request;
        Request.Action = EGHBuildAction::Blueprint;
        Request.BlueprintId = FGuid::NewGuid();
        FBlueprintSession Session;
        Session.Show(Request, EPlacement::Invalid);
        TestFalse(TEXT("不可施工预览不能直接确认"), Session.MatchesPreview(Request));
        Session.Show(Request, EPlacement::Ready);
        TestTrue(TEXT("相同施工预览可确认"), Session.MatchesPreview(Request));
        auto Changed = Request;
        Changed.Turns++;
        TestFalse(TEXT("旋转后重新确认"), Session.MatchesPreview(Changed));
        Changed = Request;
        Changed.Grip.bManual = true;
        Changed.Grip.Local.X = -1.;
        TestFalse(TEXT("组合改用端部抓取后必须重新确认"), Session.MatchesPreview(Changed));
        Changed = Request;
        Changed.bMirror = true;
        TestFalse(TEXT("镜像后重新确认"), Session.MatchesPreview(Changed));
        Changed = Request;
        Changed.TargetId = 7;
        TestFalse(TEXT("切换吸附构件后重新确认"), Session.MatchesPreview(Changed));
        Changed = Request;
        Changed.ExpectedFloor.X += 2.;
        TestFalse(TEXT("落点改变重新确认"), Session.MatchesPreview(Changed));
        Changed = Request;
        Changed.PartitionDigest++;
        TestFalse(TEXT("分区变化须重新确认"), Session.MatchesPreview(Changed));
        Changed = Request;
        Changed.InventoryRevision++;
        TestFalse(TEXT("库存改变重新确认"), Session.MatchesPreview(Changed));

        Session.Lock(Request);
        auto Repeated = Request;
        Repeated.EndOffset = FIntPoint(-2,0);
        ++Repeated.PartitionDigest;
        TestFalse(TEXT("单组预览不能直接放出三组"),Session.MatchesPreview(Repeated));
        Session.Show(Repeated, EPlacement::Ready);
        TestTrue(TEXT("首组基准未变，反向拖动可确认最后预览的三组"),Session.MatchesPreview(Repeated));
        Changed = Repeated;
        Changed.EndOffset.X = 2;
        TestFalse(TEXT("相同组数但方向相反须重新确认"),Session.MatchesPreview(Changed));
        Changed = Repeated;
        Changed.InventoryRevision++;
        Session.Show(Changed, EPlacement::Ready);
        TestFalse(TEXT("握住期间库存变动，即使末帧报价一致也须重新按下"),Session.MatchesPreview(Changed));
        Changed = Repeated;
        Changed.Revision++;
        Session.Show(Changed, EPlacement::Ready);
        TestFalse(TEXT("他人抢先施工不能改用新版本"),Session.MatchesPreview(Changed));
        Changed = Repeated;
        Changed.HostId++;
        Session.Show(Changed, EPlacement::Ready);
        TestFalse(TEXT("起点被抢占时不能跳到旁边的宿主"),Session.MatchesPreview(Changed));
        Session.CancelPress();
        Session.Show(Request, EPlacement::Ready);
        TestTrue(TEXT("取消后可重新单击确认一组"),!Session.Locked() && Session.MatchesPreview(Request));

        Selection.Source = Platform;
        Selection.Source.Groups = {{0,{1}}, {1,{2}}};
        Selection.Ids = {1,2};
        Selection.Base = 1;
        FBlueprintDesign Copy;
        TestTrue(TEXT("保留分组与独立数据"),Selection.Read(Copy, nullptr) == EPlacement::Ready && Copy.Groups == Selection.Source.Groups);
        Copy.Groups.Reset();
        TestEqual(TEXT("编辑副本不影响原设计"),Selection.Source.Groups.Num(),2);
    }
    const FString Profile = FGuid::NewGuid().ToString();
    const FString Root = FPaths::ProjectSavedDir() / TEXT("Building/Blueprints") / Profile;
    auto& Files = IFileManager::Get();
    ON_SCOPE_EXIT { Files.DeleteDirectory(*Root, false, true); };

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
    A = Stale.OverwriteTarget();
    TestTrue(TEXT("仅凭覆盖目标改名"), A.Design.Parts.IsEmpty() && Library.Save(A, TEXT("前哨二号"), Stale.Design, Error));
    TestTrue(TEXT("名称不影响摘要和修订"), A.Id == Stale.Id && Stale.Digest == A.Digest && A.Revision == Stale.Revision);
    TestTrue(TEXT("只改名保留快捷格，加载最新名称"), Library.Read(Stale.Id,Stale.Revision,Stale.Digest,Loaded) && Loaded.Name == A.Name);
    auto Other = Stale;
    TestFalse(TEXT("旧窗口写入"), Library.Save(Other, TEXT("冲突"), Platform, Error));
    TestFalse(TEXT("旧窗口删除"), Library.Remove(Other, Error));
    auto Revised = Platform;
    Revised.Parts[0].Spec.Material = 2;
    TestTrue(TEXT("替换设计"), Library.Save(A, A.Name, Revised, Error));
    TestTrue(TEXT("覆盖设计使旧快捷格失效，拒绝时保留手中副本"),
        !Library.Read(Stale.Id,Stale.Revision,Stale.Digest,Loaded) && Loaded.Id == Stale.Id &&
        Loaded.Revision == Stale.Revision && Loaded.Digest == Stale.Digest &&
        Loaded.Design.Parts.Num() == Platform.Parts.Num());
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

    const auto ReadOnlyEntry = [&](const FString& Data, uint32 Digest = 0)
    {
        TArray<uint8> Before, After;
        if (!Write(Filename, Data) || !FFileHelper::LoadFileToArray(Before,*Filename)) return false;
        const auto Items = FBlueprintLibrary(Profile).List();
        if (Items.Num() != 1 || Items[0].Id != B.Id || Items[0].Digest != B.Digest) return false;
        auto Previous = A;
        auto Draft = B;
        return !Library.Read(A.Id,A.Revision,Digest,Draft) && Draft.Id == B.Id && Draft.Digest == B.Digest &&
            !Library.Save(Previous,TEXT("过期窗口覆盖"),Platform,Error) && !Error.IsEmpty() &&
            !Library.Remove(Previous,Error) && !Error.IsEmpty() &&
            FFileHelper::LoadFileToArray(After,*Filename) && After == Before;
    };
    TestTrue(TEXT("半截文件不进入构件列表"), ReadOnlyEntry(Json.Left(Json.Len() / 2)));
    TestTrue(TEXT("超限文件"), ReadOnlyEntry(FString::ChrN((MaxDesignBytes+2)/3*4+1025, TEXT('x'))));
    TestTrue(TEXT("重复键"), ReadOnlyEntry(TEXT("{\"version\":1,") + Json.Mid(1)));
    FString Future = Json;
    const int32 VersionPos = Future.Find(TEXT("1"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Future.Find(TEXT("\"version\"")));
    if (TestTrue(TEXT("有版本字段"), VersionPos >= 0))
    {
        Future[VersionPos] = TEXT('9');
        TestTrue(TEXT("未知外壳版本只读"), ReadOnlyEntry(Future));
    }
    // 外壳和摘要正确，只改变二进制版本号。
    const auto Unsupported = [&](const TArray<uint8>& Bytes)
    {
        TSharedPtr<FJsonObject> Object;
        if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Object)) return false;
        const uint32 Digest = FCrc::MemCrc32(Bytes.GetData(),Bytes.Num());
        Object->SetNumberField(TEXT("digest"),Digest);
        Object->SetStringField(TEXT("design"),FBase64::Encode(Bytes));
        FString Repacked;
        return FJsonSerializer::Serialize(Object.ToSharedRef(),TJsonWriterFactory<>::Create(&Repacked)) &&
            ReadOnlyEntry(Repacked,Digest);
    };
    TArray<uint8> Bytes;
    if (!TestTrue(TEXT("编码最新设计"),EncodeBlueprint(Platform,Bytes) && Bytes.Num() > 8)) return false;
    FMemory::Memzero(Bytes.GetData(),sizeof(uint16));
    TestTrue(TEXT("含过期格式的设计不能覆盖或删除"),Unsupported(Bytes));
    auto Mixed = Platform;
    Mixed.Parts.Last().Spec.Shape = EGHShape::None;
    FBlueprintEntry Invalid;
    TestFalse(TEXT("拒绝无规格的成员"),Library.Save(Invalid,TEXT("错误"),Mixed,Error));
    // 恢复本用例自行生成的有效文件后才检查显式删除。整个测试只使用随机隔离档位。
    if (!TestTrue(TEXT("再次读取有效文件"),Write(Filename,Json) && Library.Read(A.Id,A.Revision,A.Digest,Loaded)))
        return false;
    // 失效项排在最前，不能挤掉排序末尾的有效构件。
    const FString Broken = Root / (FGuid(0,0,0,1).ToString() + TEXT(".json"));
    if (!TestTrue(TEXT("创建失效文件"),Write(Broken,TEXT("{")))) return false;
    for (int32 I = 2; I < 32; ++I)
    {
        FBlueprintEntry Extra;
        if (!TestTrue(TEXT("失效文件不占自定义构件名额"),Library.Save(Extra,TEXT("平台"),Platform,Error)))
            return false;
    }
    TestEqual(TEXT("列表完整显示有效构件"),Library.List().Num(),32);
    FBlueprintEntry Overflow;
    TestTrue(TEXT("满额拒绝新增且不改草稿"),!Library.Save(Overflow,TEXT("超限"),Platform,Error) &&
        !Overflow.Id.IsValid() && Overflow.Revision == 0 && !Error.IsEmpty());
    TestTrue(TEXT("满额仍可改名"),Library.Save(A,TEXT("前哨三号"),A.Design,Error));
    for (const auto& Item : Library.List())
        TestTrue(TEXT("逐一移除，不影响其他条目"), Library.Remove(Item, Error));
    FString Untouched;
    TestTrue(TEXT("删除有效构件后保留失效文件"),Library.List().IsEmpty() &&
        FFileHelper::LoadFileToString(Untouched,*Broken) && Untouched == TEXT("{"));
    TestFalse(TEXT("删除后快捷格不能继续取出"), Library.Read(B.Id,B.Revision,B.Digest,Loaded));
    UE_LOG(LogTemp,Display,TEXT("NetworkBlueprintLibrary OK"));
    return true;
}
#endif
