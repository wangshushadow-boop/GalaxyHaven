#include "Settings/GHPlayerSettings.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Settings/SGHSettingsMenu.h"
#include "Tests/GHSlateTest.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/DynamicMeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Planet/GHPlanetCharacter.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHSettingsTest, "GalaxyHaven.Network.PlayerSettings",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHSettingsTest::RunTest(const FString&)
{
    using namespace GH::Options;
    using namespace GH::SlateTests;
    struct FRun
    {
        double Deadline = FPlatformTime::Seconds()+45;
        double Next = 0;
        int32 Step = 0;
        bool bLook = false;
        bool bSecond = FParse::Param(FCommandLine::Get(),TEXT("GHSecondPlayer"));
        bool bReload = FParse::Param(FCommandLine::Get(),TEXT("GHReloadSettings"));
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,Run]
    {
        const double Now = FPlatformTime::Seconds();
        if (Now > Run->Deadline)
        {
            AddError(FString::Printf(TEXT("玩家设置测试超时，步骤 %d"),Run->Step));
            return true;
        }
        if (Now < Run->Next || FScreenshotRequest::IsScreenshotRequested()) return false;
        const auto View = PlanetView();
        auto* World = GEngine->GameViewport->GetWorld();
        if (!View || !View->bWalking || !View->Walker.IsValid() || !View->Camera.IsValid() ||
            !World || !World->GetGameState() || World->GetGameState()->PlayerArray.Num()<2) return false;
        auto* Settings = View->Preferences;
        auto& Slate = FSlateApplication::Get();
        const auto Tap = [](FKey Key) { SendWalkKey(Key,true); SendWalkKey(Key,false); };
        const auto Page = [](int32 Index) { return ClickButton(FName(*FString::Printf(TEXT("SettingsPage%d"),Index))); };
        const FKey Forward = Run->bSecond ? EKeys::N : EKeys::Z;
        const int32 Fov = Run->bSecond ? 106 : 83;
        const FModifierKeysState Ctrl(false,false,true,false,false,false,false,false,false);
        const auto CheckValues = [&] {
            TestEqual(TEXT("各客户端的视野独立"),Settings->Get(EId::Fov),double(Fov));
            TestTrue(TEXT("主键"),Settings->Resolve(Forward,{})==EKeys::W && !Settings->Resolve(EKeys::W,{}).IsValid());
            TestTrue(TEXT("备用键"),Settings->Resolve(EKeys::O,Ctrl)==EKeys::W);
            TestTrue(TEXT("动态提示"),Settings->Hint(INVTEXT("W 前进")).ToString().StartsWith(Settings->Label(EKeys::W).ToString()));
            TestTrue(TEXT("独立 HUD 偏好"),Settings->On(EId::FPS)==Run->bSecond);
            TestTrue(TEXT("建造偏好"),Settings->Snapping(false) && !Settings->Snapping(true) &&
                Settings->Rotation(true,90)==180 && Settings->Rotation(false,15)==45 && Settings->Rotation(false,30)==30);
            TestFalse(TEXT("个人配置写入成功"),Settings->Failed());
        };
        switch (Run->Step)
        {
        case 0:
            if (!View->HasKeyboardFocus()) return false;
            Run->bLook = View->IsMouseLook();
            if (Run->bReload)
            {
                CheckValues();
                Run->Step=11;
                return false;
            }
            for (const auto& D : Registry())
            {
                TestTrue(TEXT("新玩家无覆盖"),!Settings->Modified(D.Id));
                TestTrue(TEXT("注册项默认值有效"),D.Min<=Settings->Get(D.Id) && Settings->Get(D.Id)<=D.Max);
                if (D.Source!=EGHParam::Count)
                    TestTrue(TEXT("绑定的偏好仅继承本机调参值"),!D.Initial.IsSet() &&
                        GH::Debug::Def(D.Source).Local() && Settings->Get(D.Id)==GH::Debug::Read(World,D.Source));
                TestFalse(TEXT("拒绝越界值"),Settings->Set(D.Id,D.Max+D.Step));
            }
            if (View->IsMouseLook())
            {
                Tap(EKeys::Escape);
                TestTrue(TEXT("首次 Esc 退出环视，不打开菜单"),!View->IsMouseLook() &&
                    !View->HasMouseCapture() && !View->Menu->Active());
                Run->bLook = false;
            }
            SendWalkKey(EKeys::W,true);
            Tap(EKeys::Escape);
            SendWalkKey(EKeys::W,false);
            TestTrue(TEXT("Esc 中断本地移动，释放光标"),View->Menu->Active() && View->HeldKeys.IsEmpty() && !View->HasMouseCapture());
            Tap(EKeys::B);
            TestFalse(TEXT("菜单不穿透"),View->bBagOpen);
            break;
        case 1:
            if (!ClickButton("Settings")) return false;
            break;
        case 2:
        {
            if (!FindWidget(View.ToSharedRef(),"Fov")) return false;
            if (!Run->bSecond)
            {
                const FString Screenshot = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/TEXT("Automation/PlayerSettings.png"));
                FScreenshotRequest::RequestScreenshot(Screenshot,true,false);
            }
            const double DefaultFov = Settings->Get(EId::Fov);
            if (!TestTrue(TEXT("滑块捕获鼠标并自动保存"),ClickButton("Fov") && Settings->Modified(EId::Fov) &&
                Settings->Get(EId::Fov)!=DefaultFov && !Settings->Failed())) return true;
            if (!TestTrue(TEXT("单项恢复"),ClickButton("ResetFov") && !Settings->Modified(EId::Fov) &&
                Settings->Get(EId::Fov)==DefaultFov)) return true;
            Settings->Set(EId::Fov,Fov);
            if (!Page(1)) return false;
            break;
        }
        case 3:
            if (!TestTrue(TEXT("操作页即时切换"),ClickButton("InvertX") && Settings->On(EId::InvertX))) return true;
            if (!TestTrue(TEXT("整页恢复不影响视野"),ClickButton("ResetPage") && !Settings->Modified(EId::InvertX) &&
                Settings->Get(EId::Fov)==Fov)) return true;
            break;
        case 4:
            if (!Page(2)) return false;
            break;
        case 5:
            if (!ClickButton("Bind0")) return false;
            Tap(EKeys::S);
            TestTrue(TEXT("冲突尚未写入"),Settings->Resolve(EKeys::S,{})==EKeys::S);
            break;
        case 6:
            if (!ClickButton("CancelBinding")) return false;
            TestTrue(TEXT("取消冲突保留原键"),Settings->Resolve(EKeys::W,{})==EKeys::W);
            if (!ClickButton("Bind0")) return false;
            Tap(EKeys::S);
            break;
        case 7:
            if (!ClickButton("ReplaceBinding")) return false;
            TestTrue(TEXT("替换冲突解除旧绑定"),Settings->Resolve(EKeys::S,{})==EKeys::W && !Settings->Binding(2).Key.IsValid());
            if (!ClickButton("ResetPage")) return false;
            break;
        case 8:
        {
            if (!ClickButton("Bind0")) return false;
            Tap(Forward);
            if (!ClickButton("Bind1")) return false;
            const auto MouseKey = EKeys::MiddleMouseButton;
            const FPointerEvent Button(0,FVector2D::ZeroVector,FVector2D::ZeroVector,{MouseKey},MouseKey,0,{});
            View->Menu->OnPreviewMouseButtonDown(View->Menu->GetCachedGeometry(),Button);
            TestTrue(TEXT("鼠标也能绑定"),Settings->Resolve(MouseKey,{})==EKeys::W);
            if (!ClickButton("Bind1")) return false;
            const FKeyEvent Chord(EKeys::O,Ctrl,0,false,0,0);
            Slate.ProcessKeyDownEvent(Chord);
            Slate.ProcessKeyUpEvent(Chord);
            TestTrue(TEXT("恢复按键页后可录入新组合键"),Settings->Resolve(EKeys::S,{})==EKeys::S &&
                Settings->Resolve(EKeys::O,Ctrl)==EKeys::W);
            TestFalse(TEXT("保留调试键"),Settings->Bind(1,FInputChord(EKeys::F10)));
            if (!Page(3)) return false;
            break;
        }
        case 9:
            if (!TestTrue(TEXT("建造控件"),FindWidget(View.ToSharedRef(),"Snap").IsValid())) return true;
            Settings->Set(EId::Snap,2);
            TestTrue(TEXT("始终吸附"),Settings->Snapping(false) && Settings->Snapping(true));
            Settings->Set(EId::Snap,3);
            TestFalse(TEXT("禁止吸附"),Settings->Snapping(false) || Settings->Snapping(true));
            Settings->Set(EId::Snap,1);
            Settings->Set(EId::BaseTurn,3);
            Settings->Set(EId::WallTurn,2);
            Settings->Set(EId::Opacity,.5);
            Settings->Set(EId::Confirm,1);
            if (!Page(4)) return false;
            break;
        case 10:
            if (!TestTrue(TEXT("HUD 颜色选择"),ClickButton("Tint2") && Settings->Get(EId::Tint)==2)) return true;
            Settings->Set(EId::FPS,Run->bSecond);
            CheckValues();
            if (!ClickButton("Done")) return false;
            break;
        case 11:
        {
            TestTrue(TEXT("回到原鼠标模式"),!View->Menu->Active() && View->IsMouseLook()==Run->bLook);
            TestEqual(TEXT("相机实际视野"),View->Camera->GetCameraComponent()->FieldOfView,float(Fov));
            SendWalkKey(Forward,true);
            TestTrue(TEXT("改绑后驱动角色"),View->HeldKeys.Contains(EKeys::W));
            SendWalkKey(Forward,false);
            Slate.ProcessKeyDownEvent(FKeyEvent(EKeys::LeftControl,Ctrl,0,false,0,0));
            Slate.ProcessKeyDownEvent(FKeyEvent(EKeys::O,Ctrl,0,false,0,0));
            TestTrue(TEXT("备用键也驱动角色"),View->HeldKeys.Contains(EKeys::W));
            SendWalkKey(EKeys::LeftControl,false);
            TestFalse(TEXT("组合键不触发单独的 Ctrl 翻滚"),View->Walker->HasPendingRoll());
            SendWalkKey(EKeys::O,false);
            TestTrue(TEXT("先松 Ctrl 也能停止移动"),View->HeldKeys.IsEmpty());
            SendWalkKey(EKeys::RightAlt,true);
            TestFalse(TEXT("按住备用吸附键关闭"),View->SnapHeld());
            SendWalkKey(EKeys::RightAlt,false);
            TestTrue(TEXT("松开重新吸附"),View->SnapHeld());
            // 对实际预览组件验材质、网格和缓存失效，避免只验证配置文件。
            auto Show = [&] {
                View->Buildings.ShowPreview(*View->Camera.Get(),View->TerrainMaterial.Get(),{},GH::Building::EOutline::Ready);
            };
            Show();
            auto* Mesh = View->Camera->FindComponentByTag<UDynamicMeshComponent>(TEXT("HomeBuildingPreview"));
            auto* Material = Mesh ? Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(0)) : nullptr;
            if (!TestTrue(TEXT("半透明材质生效"),Material && Material->K2_GetScalarParameterValue("PreviewOpacity")==.5f)) return true;
            const int32 WithGrid=Mesh->GetMesh()->TriangleCount();
            Settings->Set(EId::Grid,0);
            Settings->Reset(EId::Opacity);
            Show();
            TestTrue(TEXT("关闭地基网格并还原材质"),Mesh->GetMesh()->TriangleCount()<WithGrid &&
                Mesh->GetMaterial(0)==View->TerrainMaterial.Get());
            Settings->Reset(EId::Grid);
            Settings->Set(EId::Opacity,.5);
            View->Buildings.HidePreview();
            View->Placement.Turns=0;
            Settings->Set(EId::Reverse,1);
            View->AdjustPlacement(GH::Building::EPart::Foundation,1,false,false);
            TestEqual(TEXT("按个人步长反向转动实际地基"),int32(View->Placement.Turns),
                (24-View->TurnStep(GH::Building::EPart::Foundation)/15)%24);
            Settings->Reset(EId::Reverse);
            FGHBuildRequest Request;
            Request.TargetId=9;
            TestFalse(TEXT("第一次拆除待确认"),View->ConfirmRemoval(Request));
            Request.TargetId=10;
            TestFalse(TEXT("换目标后重新确认"),View->ConfirmRemoval(Request));
            TestTrue(TEXT("第二次同目标允许提交"),View->ConfirmRemoval(Request));
            if (View->IsMouseLook()) Tap(EKeys::Escape);
            Tap(EKeys::Escape);
            break;
        }
        case 12:
            Tap(EKeys::Escape);
            TestFalse(TEXT("Esc 返回游戏"),View->Menu->Active());
            UE_LOG(LogTemp,Display,TEXT("NetworkPlayerSettings OK fov=%d reload=%d"),Fov,Run->bReload);
            return true;
        }
        ++Run->Step;
        Run->Next=Now+.18;
        return false;
    }));
    return true;
}
#endif
