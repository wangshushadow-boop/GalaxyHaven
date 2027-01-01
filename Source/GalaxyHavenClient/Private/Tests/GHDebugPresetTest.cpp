#include "UI/Debug/SGHDebugPanel.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "UI/Debug/GHDebugWindowSubsystem.h"
#include "UI/Debug/GHDebugRelated.h"
#include "UI/Debug/GHDebugKeys.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHDebugPresetTest,"GalaxyHaven.Network.DebugPreset",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHDebugPresetTest::RunTest(const FString&)
{
    const double Start = FPlatformTime::Seconds();
    auto Started = MakeShared<bool>(false);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,Started,Start]
    {
        using namespace GH::Debug;
        if (FPlatformTime::Seconds()-Start>65.) { AddError(TEXT("等待预设同步超时")); return true; }
        auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Service = PC ? PC->FindComponentByClass<UGHDebugComponent>() : nullptr;
        if (!Service || !Service->SessionId() || !PC->GetLocalPlayer()) return false;
        auto* Store = Service->Tuning();
        auto* Sub = PC->GetLocalPlayer()->GetSubsystem<UGHDebugWindowSubsystem>();
        if (!Sub) { AddError(TEXT("窗口子系统缺失")); return true; }
        const FString Json = TEXT("{\"schemaVersion\":1,\"name\":\"建造宽吸附\",\"groups\":[{\"domain\":\"Placement\",")
            TEXT("\"scope\":\"World\",\"values\":{\"Building.SnapEnterCm\":14,\"Building.SnapExitCm\":20}}]}");
        if (!*Started)
        {
            *Started = true;
            Sub->Open();
            auto Panel = Sub->GetPanel();
            if (!Panel) { AddError(TEXT("调参窗口未创建")); return true; }
            if (Service->CanWrite())
            {
                FConfigFile Layout;
                FGHDebugKeys Keys, Loaded;
                const FInputChord Key(EKeys::K,false,true,false,false);
                TestTrue(TEXT("绑定组合键"),Keys.Bind(1,Key));
                TestFalse(TEXT("拒绝与其他调试键重复"),Keys.Bind(2,Key));
                Keys.Save(Layout);
                Loaded.Load(Layout);
                TestTrue(TEXT("实例布局恢复组合键"),Loaded.Values[1]==Key);
                Panel->SelectPage(3);
                Panel->SelectPage(0);
                const auto Read=[Store](P Id){return Store->Get(Id);};
                for (const auto* Domain : {TEXT("Camera"),TEXT("Placement"),TEXT("Melee"),TEXT("Combat"),
                    TEXT("Movement"),TEXT("Loot"),TEXT("BuildInput"),TEXT("Presentation")})
                {
                    const auto Group=Related(Domain,Read);
                    TestTrue(TEXT("关联预览使用有效数据"),Group.Valid && Group.Keys.Num()>1);
                    for (const auto Id : Group.Keys)
                        TestTrue(TEXT("各分量能作为同一批提交"),Def(Id).SameGroup(Def(Group.Keys[0])));
                }
                TestFalse(TEXT("拾放退回步态的起止速度不可相同"),Related(TEXT("Presentation"),[&](P Id){
                    return Id==P::AnimLegFadeEnd ? Read(P::AnimLegFadeStart) : Read(Id);
                }).Valid);
                const auto Roll=Related(TEXT("Movement"),Read);
                TestTrue(TEXT("翻滚中点达到峰值"),Roll.Points.Num()==65 && Roll.Points[32].Y==1);
                TestFalse(TEXT("交叉窗口不画有效时轴"),Related(TEXT("Combat"),[&](P Id){
                    return Id==P::SecondStartMs ? 110. : Read(Id);
                }).Valid);
                TestFalse(TEXT("翻滚与疾步同优先级时近战预览无效"),Related(TEXT("Melee"),[&](P Id){
                    return Id==P::EvadePriority ? Read(P::DashPriority) : Read(Id);
                }).Valid);
                const int32 BuildRevision=Store->Revision(P::BuildPixels);
                const double OriginalPixels=Store->Get(P::BuildPixels);
                Panel->EditRelated(P::BuildPixels,7.);
                TestEqual(TEXT("关联项修改即时生效"),Store->Get(P::BuildPixels),7.);
                Panel->EditRelated(P::BuildReply,-1.);
                TestEqual(TEXT("越界项不提交"),Store->Revision(P::BuildReply),BuildRevision+1);
                Panel->EditRelated(P::BuildReply,6.);
                TestEqual(TEXT("修正后自动生效"),Store->Get(P::BuildReply),6.);
                Panel->Undo();
                Panel->Undo();
                TestEqual(TEXT("撤销回到本局配置"),Store->Get(P::BuildPixels),OriginalPixels);
                const FString LocalGroups = TEXT("{\"schemaVersion\":1,\"name\":\"本机两组\",\"groups\":[")
                    TEXT("{\"domain\":\"Camera\",\"scope\":\"Local\",\"values\":{\"Camera.BaseFovDeg\":95}},")
                    TEXT("{\"domain\":\"BuildInput\",\"scope\":\"Local\",\"values\":{\"Building.MovePixels\":7}}]}");
                TestTrue(TEXT("导入两个本机领域"),Panel->Import(LocalGroups));
                Panel->Apply();
                TestTrue(TEXT("本机回执早到仍逐组提交"),Panel->HistorySize()==2 &&
                    Store->Get(P::BaseFov)==95. && Store->Get(P::BuildPixels)==7.);
                Panel->Undo();
                TestTrue(TEXT("撤销只影响最后一组"),Store->Get(P::BaseFov)==95. && Store->Get(P::BuildPixels)==OriginalPixels);
                Panel->Undo();
                TestEqual(TEXT("撤销第一组"),Store->Get(P::BaseFov),90.);
                Panel->BeginDrag(P::BaseFov);
                for (int32 I=91; I<=100; ++I) Panel->Edit(P::BaseFov,I);
                Panel->EndDrag();
                TestEqual(TEXT("拖动一次一条历史"),Panel->HistorySize(),1);
                TestEqual(TEXT("拖动末值"),Store->Get(P::BaseFov),100.);
                Panel->Undo();
                TestEqual(TEXT("撤销整个拖动"),Store->Get(P::BaseFov),90.);
                Panel->Undo(true);
                TestEqual(TEXT("重做末值"),Store->Get(P::BaseFov),100.);
                const int32 Version = Store->Revision(P::BaseFov);
                // 用占位项构造临界长度，只检查分批，不把重复参数提交给专服。
                Presets::FGroups Batches;
                Presets::GroupFor(Batches, *Store, P::BaseFov).Changes.Init(
                    FGHDebugChange(P::BaseFov, Read(P::BaseFov)), MaxBatchChanges - 1);
                for (const P Id : {P::AimFov, P::Sensitivity, P::AimSensitivity})
                    Presets::GroupFor(Batches, *Store, Id).Changes.Emplace(Id, Read(Id));
                TestTrue(TEXT("同组预设填满后另起一批并保留领域基版"), Batches.Num() == 2 &&
                    Batches[0].Changes.Num() == MaxBatchChanges && Batches[0].Changes.Last().Id() == P::AimFov &&
                    Batches[1].Changes.Num() == 2 && Batches[1].Changes[0].Id() == P::Sensitivity &&
                    Batches[1].Changes[1].Id() == P::AimSensitivity && Batches[1].Base == Version && Version > 0);
                TestTrue(TEXT("整份预设可回读"),Panel->Import(Panel->Export(TEXT("当前"))));
                Panel->Apply();
                TestEqual(TEXT("相同内容不升版"),Store->Revision(P::BaseFov),Version);
                Service->Submit({FGHDebugChange(P::BaseFov,101.)});
                Panel->Undo();
                TestEqual(TEXT("外部变更后旧历史不能覆盖"),Store->Get(P::BaseFov),101.);
                TestTrue(TEXT("冲突可见"),Panel->Feedback().Contains(TEXT("Stale")));
                Service->Submit({FGHDebugChange(P::BaseFov,0,true)});
                Sub->Close();
                Sub->Open();
                Panel = Sub->GetPanel();
                if (!Panel) { AddError(TEXT("无法再开窗口")); return true; }
                TestEqual(TEXT("重开不继承旧草稿和历史"),Panel->HistorySize(),0);

                Presets::FFile File;
                FString Content, Error;
                const FString Name=TEXT("Fixture-")+FGuid::NewGuid().ToString();
                const FString Path=Presets::FFile::Path(Name);
                TestTrue(TEXT("路径约束"),Presets::FFile::Path(TEXT("../Other")).IsEmpty());
                TestTrue(TEXT("原子保存"),File.Save(Name,Json,Error));
                TestFalse(TEXT("自己的导出不触发监听"),File.Poll(Name,Content,Error));
                FFileHelper::SaveStringToFile(Json.Left(41),*Path,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
                TestFalse(TEXT("先等文件稳定"),File.Poll(Name,Content,Error));
                TestTrue(TEXT("读入半写文件"),File.Poll(Name,Content,Error));
                TestFalse(TEXT("拒绝半写 JSON"),Panel->Import(Content));
                FFileHelper::SaveStringToFile(Json,*Path,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
                File.Poll(Name,Content,Error);
                TestTrue(TEXT("完整写入后重新加载"),File.Poll(Name,Content,Error));
                TestFalse(TEXT("重复保存不重放"),File.Poll(Name,Content,Error));
                IFileManager::Get().Delete(*Path);
                const FString Oversized = Json.Replace(TEXT("建造宽吸附"), *FString::ChrN(90 * 1024, TEXT('宽')));
                TestFalse(TEXT("多字节预设按 UTF-8 文件大小限制"), Panel->Import(Oversized));
                TestFalse(TEXT("旧版本"),Panel->Import(Json.Replace(TEXT("Version\":1"),TEXT("Version\":0"))));
                TestFalse(TEXT("未知键"),Panel->Import(Json.Replace(TEXT("SnapEnterCm"),TEXT("NoSuchKey"))));
                TestFalse(TEXT("数字类型"),Panel->Import(Json.Replace(TEXT(":14,"),TEXT(":\"14\","))));
                TestFalse(TEXT("重复键"),Panel->Import(Json.Replace(TEXT(":14,"),TEXT(":14,\"Building.SnapEnterCm\":10,"))));
                TestFalse(TEXT("进入与退出关系非法"),Panel->Import(Json.Replace(TEXT(":14,"),TEXT(":25,"))));
                TestTrue(TEXT("导入合法预设"),Panel->Import(Json));
                TestEqual(TEXT("预检不修改进入距离"),Store->Get(P::SnapEnter),10.);
                TestEqual(TEXT("预检不修改退出距离"),Store->Get(P::SnapExit),15.);
                Panel->Apply();
            }
            else TestFalse(TEXT("观察端整组拒绝"),Panel->Import(Json));
        }
        if (Store->Get(P::SnapEnter)!=14. || Store->Get(P::SnapExit)!=20.) return false;
        if (Service->CanWrite() && Sub->GetPanel()->HistorySize()!=1) return false;
        TestEqual(TEXT("本机历史不污染其他连接"),Store->Get(P::BaseFov),90.);
        Sub->Close();
        UE_LOG(LogTemp,Display,TEXT("NetworkDebugPreset OK writer=%d"),Service->CanWrite());
        return true;
    }));
    return true;
}
#endif
