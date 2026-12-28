#include "UI/Debug/GHDebugWindowSubsystem.h"
#include "UI/Debug/GHDebugKeys.h"
#include "UI/Debug/SGHDebugPanel.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "GenericPlatform/GenericApplication.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Widgets/SWindow.h"

bool FGHDebugKeys::Bind(int32 Index,const FInputChord& Chord)
{
    if (Index<0 || Index>=UE_ARRAY_COUNT(Values) || !Chord.IsValidChord() || Chord.Key.IsMouseButton() ||
        Chord.Key==EKeys::Escape || (Chord.bAlt && Chord.Key==EKeys::F4)) return false;
    for (int32 I=0; I<UE_ARRAY_COUNT(Values); ++I) if (I!=Index && Values[I]==Chord) return false;
    Values[Index]=Chord;
    return true;
}

void FGHDebugKeys::Load(const FConfigFile& Layout)
{
    const TCHAR* Flags[]={TEXT("GHDebugKey="),TEXT("GHDebugLess="),TEXT("GHDebugMore=")};
    // 先读完整组合，避免某个新键被另一项尚未读取的默认键挡住。
    auto Proposed=*this;
    for (int32 I=0; I<UE_ARRAY_COUNT(Values); ++I)
    {
        FString Value;
        if (FParse::Value(FCommandLine::Get(),Flags[I],Value)) Proposed.Values[I]=FInputChord(FKey(FName(*Value)));
        else if (Layout.GetString(TEXT("Keys"),*FString::FromInt(I),Value))
        {
            FString Key, Mods;
            if (!Value.Split(TEXT("|"),&Key,&Mods)) continue;
            const int32 Mask=FCString::Atoi(*Mods);
            Proposed.Values[I]=FInputChord(FKey(FName(*Key)),Mask&1,Mask&2,Mask&4,Mask&8);
        }
    }
    for (int32 I=0; I<UE_ARRAY_COUNT(Values); ++I) if (!Proposed.Bind(I,Proposed.Values[I])) return;
    *this=Proposed;
}

void FGHDebugKeys::Save(FConfigFile& Layout) const
{
    for (int32 I=0; I<UE_ARRAY_COUNT(Values); ++I)
    {
        const auto& C=Values[I];
        const int32 Mods=C.bShift+2*C.bCtrl+4*C.bAlt+8*C.bCmd;
        Layout.SetString(TEXT("Keys"),*FString::FromInt(I),*(C.Key.ToString()+TEXT("|")+FString::FromInt(Mods)));
    }
}

namespace GH::Debug
{
    class FToolInput final : public IInputProcessor
    {
    public:
        FToolInput(UGHDebugWindowSubsystem* Subsystem,TSharedRef<FGHDebugKeys> Keys) : Owner(Subsystem), Bindings(Keys) {}
        void Tick(float, FSlateApplication&, TSharedRef<ICursor>) override {}
        bool HandleKeyDownEvent(FSlateApplication& Slate, const FKeyEvent& Event) override
        {
            if (!Owner.IsValid() || Bindings->bCapturing) return false;
            const FInputChord Chord(Event.GetKey(),Event.IsShiftDown(),Event.IsControlDown(),Event.IsAltDown(),Event.IsCommandDown());
            const auto& Keys=Bindings->Values;
            if (Chord!=Keys[0] && Chord!=Keys[1] && Chord!=Keys[2]) return false;
            const auto* Client = Owner->GetLocalPlayer()->ViewportClient.Get();
            const auto Active = Slate.GetActiveTopLevelWindow();
            if (!Client || !Active || (Active != Client->GetWindow() && Active != Owner->GetWindow())) return false;
            if (Chord == Keys[0])
            {
                if (!Event.IsRepeat()) Owner->Open();
                return true;
            }
            if (const auto Panel = Owner->GetPanel(); Panel && Active == Client->GetWindow())
            {
                if (!Event.IsRepeat()) Panel->Shortcut(Chord == Keys[2] ? 1 : -1);
                return true;
            }
            return false;
        }
    private:
        TWeakObjectPtr<UGHDebugWindowSubsystem> Owner;
        TSharedRef<FGHDebugKeys> Bindings;
    };

    // 保存屏幕物理像素。拔掉副屏后回到可见工作区，负坐标同样有效。
    static FSlateRect VisibleRect(const FDisplayMetrics& Metrics, FSlateRect Old)
    {
        FPlatformRect Area = Metrics.PrimaryDisplayWorkAreaRect;
        bool Found = false;
        for (const auto& Screen : Metrics.MonitorInfo)
        {
            const auto& Work = Screen.WorkArea;
            if (!Screen.bIsPrimary) Area = Work;
            if (Old.Right > Old.Left && Old.Left >= Work.Left && Old.Left < Work.Right &&
                Old.Top >= Work.Top && Old.Top < Work.Bottom)
            {
                Area = Work;
                Found = true;
                break;
            }
        }
        const float W = FMath::Min(float(FMath::Max(640, Area.Right-Area.Left)),
            FMath::Max(640.f, Old.Right > Old.Left ? Old.Right-Old.Left : 940.f));
        const float H = FMath::Min(float(FMath::Max(380, Area.Bottom-Area.Top)),
            FMath::Max(380.f, Old.Bottom > Old.Top ? Old.Bottom-Old.Top : 680.f));
        const float X = FMath::Max(float(Area.Left), FMath::Min(Found ? Old.Left : Area.Right-W-12.f, Area.Right-W));
        const float Y = FMath::Max(float(Area.Top), FMath::Min(Found ? Old.Top : Area.Top+32.f, Area.Bottom-H));
        return FSlateRect(X,Y,X+W,Y+H);
    }
}

void UGHDebugWindowSubsystem::PlayerControllerChanged(APlayerController* NewController)
{
    if (NewController && Controller == NewController) return;
    const bool bReopen = Window.IsValid();
    Shutdown();
    if (!NewController || !GH::Debug::Enabled() || !FSlateApplication::IsInitialized() ||
        IsRunningDedicatedServer() || !FApp::CanEverRender() || !GetLocalPlayer()->ViewportClient) return;
    Controller = NewController;
    Instance = TEXT("Client");
    FParse::Value(FCommandLine::Get(), TEXT("GHDebugInstance="), Instance);
    Instance = FPaths::MakeValidFileName(Instance.Left(40));
    auto& Slate = FSlateApplication::Get();
    LayoutPath.Reset();
    if (!FApp::IsUnattended() && !Slate.IsRenderingOffScreen())
        LayoutPath = FPaths::ProjectSavedDir()/TEXT("DebugTools")/(TEXT("Layout-")+Instance+TEXT(".ini"));
    FConfigFile Layout;
    if (!LayoutPath.IsEmpty() && FPaths::FileExists(LayoutPath)) Layout.Read(LayoutPath);
    Keys=MakeShared<FGHDebugKeys>();
    Keys->Load(Layout);
    Input = MakeShared<GH::Debug::FToolInput>(this,Keys.ToSharedRef());
    Slate.RegisterInputPreProcessor(Input);
    if ((bReopen || FParse::Param(FCommandLine::Get(),TEXT("GHDebugWindow"))) &&
        !FApp::IsUnattended() && !Slate.IsRenderingOffScreen()) Open(false);
}

void UGHDebugWindowSubsystem::Open(bool bManual)
{
    if (!Controller.IsValid() || !FSlateApplication::IsInitialized() || !GH::Debug::Enabled()) return;
    auto& Slate = FSlateApplication::Get();
    if (const auto Existing = Window.Pin())
    {
        if (Existing->IsWindowMinimized()) Existing->Restore();
        if (bManual) Existing->BringToFront(true);
        return;
    }
    auto* Service = Controller->FindComponentByClass<UGHDebugComponent>();
    if (!Service || !Service->Tuning()) return;
    FConfigFile Layout;
    if (!LayoutPath.IsEmpty() && FPaths::FileExists(LayoutPath)) Layout.Read(LayoutPath);
    FString Stored;
    FVector4 Rect(0,0,0,0);
    if (Layout.GetString(TEXT("Window"), TEXT("Rect"), Stored)) Rect.InitFromString(Stored);
    FDisplayMetrics Metrics;
    Slate.GetDisplayMetrics(Metrics);
    auto Shape = GH::Debug::VisibleRect(Metrics, FSlateRect(float(Rect.X),float(Rect.Y),float(Rect.Z),float(Rect.W)));
    const auto Content = SNew(SGHDebugPanel, Service, Instance, Layout, Keys.ToSharedRef());
    const auto Tool = SNew(SWindow)
        .Title(FText::FromString(TEXT("GalaxyHaven  •  运行时调试    ")+Instance))
        .AutoCenter(EAutoCenter::None).AdjustInitialSizeAndPositionForDPIScale(false)
        .ScreenPosition(Shape.GetTopLeft()).ClientSize(Shape.GetSize())
        .MinWidth(640).MinHeight(380).SupportsMaximize(true).SupportsMinimize(true)
        .IsTopmostWindow(FParse::Param(FCommandLine::Get(), TEXT("GHDebugTopmost")))
        .FocusWhenFirstShown(bManual)
        .ActivationPolicy(bManual ? EWindowActivationPolicy::Always : EWindowActivationPolicy::Never)
        [Content];
    Window = Tool;
    Panel = Content;
    // 鼠标激活另一扇原生窗口时，Slate 不保证主动切换到子控件。
    // 让原游戏视图收到正常的 OnFocusLost，复用松键、取消蓄力与解锁逻辑。
    Tool->GetOnWindowActivatedEvent().AddLambda([Weak=Content.ToWeakPtr()]
    {
        if (const auto Target=Weak.Pin(); Target && !Target->HasKeyboardFocus() && !Target->HasFocusedDescendants())
            FSlateApplication::Get().SetKeyboardFocus(Target,EFocusCause::WindowActivate);
    });
    Tool->SetOnWindowClosed(FOnWindowClosed::CreateUObject(this,&ThisClass::Closed));
    DisplayHandle = Slate.GetPlatformApplication()->OnDisplayMetricsChanged().AddUObject(this,&ThisClass::Fit);
    Slate.AddWindow(Tool);
    Tool->ReshapeWindow(Shape);
}

void UGHDebugWindowSubsystem::Fit(const FDisplayMetrics& Metrics)
{
    if (const auto Tool = Window.Pin(); Tool && !Tool->IsWindowMinimized() && !Tool->IsWindowMaximized())
        Tool->ReshapeWindow(GH::Debug::VisibleRect(Metrics,Tool->GetRectInScreen()));
}

void UGHDebugWindowSubsystem::Closed(const TSharedRef<SWindow>& Closing)
{
    if (Window.Pin() != Closing.ToSharedPtr()) return;
    FConfigFile Layout;
    if (!LayoutPath.IsEmpty() && FPaths::FileExists(LayoutPath)) Layout.Read(LayoutPath);
    if (!Closing->IsWindowMinimized() && !Closing->IsWindowMaximized())
    {
        const auto R = Closing->GetRectInScreen();
        Layout.SetString(TEXT("Window"),TEXT("Rect"),*FVector4(R.Left,R.Top,R.Right,R.Bottom).ToString());
    }
    if (const auto Content = Panel.Pin())
    {
        Content->SaveLayout(Layout);
        Content->Disconnect();
    }
    Keys->bCapturing=false;
    if (!LayoutPath.IsEmpty())
    {
        IFileManager::Get().MakeDirectory(*FPaths::GetPath(LayoutPath),true);
        Keys->Save(Layout);
        Layout.Write(LayoutPath,false);
    }
    if (FSlateApplication::IsInitialized())
        FSlateApplication::Get().GetPlatformApplication()->OnDisplayMetricsChanged().Remove(DisplayHandle);
    Panel.Reset();
    Window.Reset();
}

void UGHDebugWindowSubsystem::Close()
{
    if (const auto Tool = Window.Pin())
    {
        Closed(Tool.ToSharedRef());
        if (FSlateApplication::IsInitialized()) Tool->RequestDestroyWindow();
    }
}

void UGHDebugWindowSubsystem::Shutdown()
{
    Close();
    if (Input && FSlateApplication::IsInitialized())
        FSlateApplication::Get().UnregisterInputPreProcessor(Input);
    Input.Reset();
    Controller.Reset();
}

void UGHDebugWindowSubsystem::Deinitialize()
{
    Shutdown();
    Super::Deinitialize();
}
