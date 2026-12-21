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
    GH::Planet::FPointerCapture Pointer;
    TestTrue(TEXT("环视以 Slate 捕获为准"), Pointer.IsLook(true) && !Pointer.IsLook(false));
    Pointer.Press();
    Pointer.Move(16.);
    TestTrue(TEXT("按下并移动四像素仍可单击"), !Pointer.IsLook(true) && Pointer.CanClick(16.) && !Pointer.CanClick(17.));
    Pointer.Move(17.);
    Pointer.Move(0.);
    TestTrue(TEXT("拖出容差再回来仍是拖动"), Pointer.IsDragging() && !Pointer.CanClick(0.));
    Pointer.Reset();
    Pointer.Orbit();
    TestTrue(TEXT("临时转镜不算环视或左键按压"), Pointer.IsOrbiting() && !Pointer.IsLook(true) && !Pointer.IsPressed());
    Pointer.Reset();
    TestTrue(TEXT("归还捕获不残留转镜和拖动"), !Pointer.IsOrbiting() && !Pointer.IsDragging() && Pointer.IsLook(true));

    using GH::Planet::EInputLoss;
    using GH::Planet::FAttackInput;
    const FAttackInput Held{true, true, false};
    const FAttackInput Released{false, false, true};
    TestTrue(TEXT("开包只取消仍按住的攻击"), Held.CancelMelee(EInputLoss::OpenBag) && Held.CancelBow(EInputLoss::OpenBag) &&
        !Released.CancelMelee(EInputLoss::OpenBag) && !Released.CancelBow(EInputLoss::OpenBag));
    TestTrue(TEXT("背包归还捕获不清攻击"), !Held.CancelMelee(EInputLoss::BagCapture) && !Held.CancelBow(EInputLoss::BagCapture));
    TestTrue(TEXT("场景归还捕获只保留自由光标已松手的箭"), Released.CancelMelee(EInputLoss::WorldCapture) &&
        !Released.CancelBow(EInputLoss::WorldCapture) && Held.CancelBow(EInputLoss::WorldCapture) &&
        FAttackInput{}.CancelBow(EInputLoss::WorldCapture));
    TestTrue(TEXT("失焦清空所有攻击"), Released.CancelMelee(EInputLoss::Focus) && Released.CancelBow(EInputLoss::Focus));

    GH::Planet::FMeleeInput Melee;
    Melee.Press([] { return 0; });
    TestTrue(TEXT("未取得请求号仍接收一次物理松键，不补发攻击"), Melee.IsHeld() && !Melee.HasRequest() &&
        Melee.Release() && !Melee.Release() && !Melee.PendingRelease() && !Melee.QueueDash());
    Melee.Press([] { return 17; });
    TestTrue(TEXT("请求失效时撤掉疾步，保留物理按住直到松键"), Melee.QueueDash() && !Melee.Reconcile(18, 20) &&
        Melee.IsHeld() && !Melee.HasRequest() && Melee.Release() && !Melee.PendingRelease());

    // 按发送顺序记录，0 表示疾步，正数表示松键时使用的按压编号。
    TArray<int32> Sent;
    const auto Flush = [&]
    {
        Melee.Flush([&] { Sent.Add(0); }, [&](int32 Id) { Sent.Add(Id); });
    };
    Melee.Press([] { return 19; });
    TestTrue(TEXT("松键后等待移动裁决，开包保留这次松键"), Melee.Release() && Melee.PendingRelease() &&
        !FAttackInput{Melee.IsHeld(), false, false}.CancelMelee(EInputLoss::OpenBag) && Melee.Reconcile(19, 0));
    Flush();
    TestTrue(TEXT("旧请求的疾步不会跟随下一次松键"), Sent == TArray<int32>{19});
    Sent.Reset();
    Melee.Press([] { return 20; });
    TestTrue(TEXT("同帧先松手再按疾步，仍按同一编号等待"), Melee.Release() && Melee.QueueDash() &&
        Melee.Reconcile(20, 200) && Melee.PendingRelease());
    Flush();
    Flush();
    TestTrue(TEXT("疾步先于攻击，各自只发送一次"), Sent == TArray<int32>{0, 20} && !Melee.HasRequest());
    Melee.Press([] { return 21; });
    Melee.QueueDash();
    Melee.Reset();
    Flush();
    TestTrue(TEXT("取消后不保留按压、疾步或松键"), !Melee.IsHeld() && !Melee.Release() &&
        !Melee.HasRequest() && Sent.Num() == 2);
    Sent.Reset();
    Melee.Press([] { return 22; });
    Melee.QueueDash();
    Flush();
    TestTrue(TEXT("先发疾步仍保留按压，动作已结束时不补发迟到松键"), Melee.IsHeld() && Melee.HasRequest() &&
        Melee.Release() && !Melee.Reconcile(22, -1) && !Melee.PendingRelease());
    Flush();
    TestTrue(TEXT("疾步没有重复发送"), Sent == TArray<int32>{0});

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
        const FKey Forward = Run->bSecond ? EKeys::N : EKeys::NumPadOne;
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
            TestTrue(TEXT("背包默认使用 Tab 和 I，B 未绑定"),Settings->Resolve(EKeys::Tab,{})==EKeys::Tab &&
                Settings->Resolve(EKeys::I,{})==EKeys::Tab && !Settings->Resolve(EKeys::B,{}).IsValid());
            Tap(EKeys::B);
            TestTrue(TEXT("B 不打开建造目录或改变视角"),!View->bBagOpen && View->IsMouseLook()==Run->bLook);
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
            Tap(EKeys::Tab);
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
            TestTrue(TEXT("中键为取样，另绑鼠标侧键"),Settings->Resolve(EKeys::MiddleMouseButton,{}) == EKeys::MiddleMouseButton);
            const auto MouseKey = EKeys::ThumbMouseButton;
            const FPointerEvent Button(0,FVector2D::ZeroVector,FVector2D::ZeroVector,{MouseKey},MouseKey,0,{});
            View->Menu->OnPreviewMouseButtonDown(View->Menu->GetCachedGeometry(),Button);
            TestTrue(TEXT("鼠标也能绑定"),Settings->Resolve(MouseKey,{})==EKeys::W);
            GH::Planet::FInputBindings Bindings;
            Bindings.Resolve(*Settings, MouseKey, {}, true, false);
            Bindings.Resolve(*Settings, Forward, {}, true, false);
            int32 Releases = 0;
            const auto Release = [&](FKey Key) { if (Key == EKeys::W) ++Releases; };
            Bindings.ReleasePointer(Release);
            TestEqual(TEXT("开包不释放仍由键盘按住的移动"), Releases, 0);
            const auto LastKey = Bindings.Resolve(*Settings, Forward, {}, false, false);
            TestTrue(TEXT("释放最后一个别名才结束移动"), LastKey && !LastKey->bDown && LastKey->Key == EKeys::W);
            Bindings.Resolve(*Settings, MouseKey, {}, true, false);
            Bindings.ReleasePointer(Release);
            Bindings.ReleasePointer(Release);
            TestEqual(TEXT("鼠标独占的移动只释放一次"), Releases, 1);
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
            TestTrue(TEXT("新档默认吸附，按住临时关闭"), Settings->Snapping(false) && !Settings->Snapping(true));
            Settings->Set(EId::Snap,0);
            TestTrue(TEXT("按住开启模式仍可选"), !Settings->Snapping(false) && Settings->Snapping(true));
            Settings->Set(EId::Snap,2);
            TestTrue(TEXT("始终吸附"),Settings->Snapping(false) && Settings->Snapping(true));
            Settings->Set(EId::Snap,3);
            TestFalse(TEXT("禁止吸附"),Settings->Snapping(false) || Settings->Snapping(true));
            Settings->Set(EId::Snap,1);
            Settings->Set(EId::BaseTurn,3);
            Settings->Set(EId::WallTurn,2);
            Settings->Set(EId::Opacity,.5);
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
            SendWalkKey(Forward,true);
            Slate.ProcessKeyDownEvent(FKeyEvent(EKeys::O,{},0,true,0,0));
            SendWalkKey(Forward,false);
            TestTrue(TEXT("修饰键松开后，重复事件仍沿用按下时的移动绑定"),View->HeldKeys.Contains(EKeys::W));
            SendWalkKey(EKeys::O,false);
            TestTrue(TEXT("先松 Ctrl 也能停止移动"),View->HeldKeys.IsEmpty());
            SendWalkKey(EKeys::RightAlt,true);
            TestFalse(TEXT("按住备用吸附键关闭"),View->SnapHeld());
            SendWalkKey(EKeys::RightAlt,false);
            TestTrue(TEXT("松开重新吸附"),View->SnapHeld());
            SendWalkKey(Forward,true);
            SendWalkKey(EKeys::LeftShift,true);
            Slate.ProcessKeyDownEvent(FKeyEvent(EKeys::LeftControl,Ctrl,0,false,0,0));
            View->ClearWalkInput();
            TestTrue(TEXT("清理地表输入后，无残留移动和冲刺"),View->HeldKeys.IsEmpty() &&
                !View->bSprintLocked && !View->bRunLocked && View->LastForward < 0.);
            SendWalkKey(EKeys::LeftControl,false);
            SendWalkKey(EKeys::LeftShift,false);
            SendWalkKey(Forward,false);
            TestFalse(TEXT("清理前按下的 Ctrl 在恢复后松开不会触发翻滚"),View->Walker->HasPendingRoll());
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
