#include "Debug/SGHDebugPanel.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Debug/GHDebugWindowSubsystem.h"
#include "Debug/GHDebugRelated.h"
#include "Debug/GHDebugKeys.h"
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
                TestFalse(TEXT("拒绝与其他调试键重复"),Keys.Bind(3,Key));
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
                        TestTrue(TEXT("各分量能作为同一批提交"),Presets::SameGroup(Id,Group.Keys[0]));
                }
                TestFalse(TEXT("拾放退回步态的起止速度不可相同"),Related(TEXT("Presentation"),[&](P Id){
                    return Id==P::AnimLegFadeEnd ? Read(P::AnimLegFadeStart) : Read(Id);
                }).Valid);
                const auto Roll=Related(TEXT("Movement"),Read);
                TestTrue(TEXT("翻滚中点达到峰值"),Roll.Points.Num()==65 && Roll.Points[32].Y==1);
                TestFalse(TEXT("交叉窗口不画有效时轴"),Related(TEXT("Combat"),[&](P Id){
                    return Id==P::SecondStartMs ? 110. : Read(Id);
                }).Valid);
                const int32 BuildRevision=Store->Revision(P::BuildRepeat);
                const double OriginalRepeat=Store->Get(P::BuildRepeat);
                Panel->EditRelated(P::BuildRepeat,.35);
                Panel->EditRelated(P::BuildReply,-1.);
                Panel->Apply();
                TestEqual(TEXT("一项越界时其他分量也不提交"),Store->Get(P::BuildRepeat),OriginalRepeat);
                Panel->EditRelated(P::BuildReply,6.);
                TestEqual(TEXT("编辑连放组不提前生效"),Store->Get(P::BuildRepeat),OriginalRepeat);
                Panel->Apply();
                TestEqual(TEXT("两项同组只升一个版本"),Store->Revision(P::BuildReply),BuildRevision+1);
                TestEqual(TEXT("同组更新间隔"),Store->Get(P::BuildRepeat),.35);
                TestEqual(TEXT("同组更新超时"),Store->Get(P::BuildReply),6.);
                Panel->Undo();
                TestEqual(TEXT("同组撤销回到本局配置"),Store->Get(P::BuildRepeat),OriginalRepeat);
                Panel->SaveSlot(false);
                Panel->BeginDrag(P::BaseFov);
                for (int32 I=91; I<=100; ++I) Panel->Edit(P::BaseFov,I);
                Panel->EndDrag();
                TestEqual(TEXT("拖动一次一条历史"),Panel->HistorySize(),1);
                TestEqual(TEXT("拖动末值"),Store->Get(P::BaseFov),100.);
                Panel->Undo();
                TestEqual(TEXT("撤销整个拖动"),Store->Get(P::BaseFov),90.);
                Panel->Undo(true);
                TestEqual(TEXT("重做末值"),Store->Get(P::BaseFov),100.);
                Panel->SaveSlot(true);
                Panel->SwitchSlot();
                TestEqual(TEXT("切回 A"),Store->Get(P::BaseFov),90.);
                Panel->SwitchSlot();
                TestEqual(TEXT("切回 B"),Store->Get(P::BaseFov),100.);
                const int32 Version = Store->Revision(P::BaseFov);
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
