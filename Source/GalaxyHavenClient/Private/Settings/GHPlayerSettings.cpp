#include "Settings/GHPlayerSettings.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Internationalization/Internationalization.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include <filesystem>

namespace GH::Options
{
    static constexpr FOption Items[] = {
#define GH_OPTION(Id,Page,CN,EN,Low,High,Step,Default,Param,...) \
        {EId::Id,EPage::Page,TEXT(#Id),TEXT(CN),TEXT(EN),Low,High,Step,Default,EGHParam::Param __VA_OPT__(, TEXT_CHOICES(__VA_ARGS__))},
#define TEXT_CHOICES(CN,EN) TEXT(CN), TEXT(EN)
#include "Settings/GHOptions.inl"
#undef TEXT_CHOICES
#undef GH_OPTION
    };
    static_assert(UE_ARRAY_COUNT(Items)==int32(EId::Count));
    static_assert([]
    {
        for (const auto& D : Items)
            if (D.Initial.IsSet() != (D.Source == EGHParam::Count)) return false;
        return true;
    }(), "Each player option needs exactly one default source");
    TConstArrayView<FOption> Registry() { return Items; }

    TConstArrayView<FAction> Actions()
    {
        // 以原键作为稳定动作编号，保留战斗、建造及背包各自的上下文分派。
        static const FAction Table[] = {
            {EKeys::W,TEXT("前进"),TEXT("Forward"),EKeys::Up},
            {EKeys::S,TEXT("后退"),TEXT("Backward"),EKeys::Down},
            {EKeys::A,TEXT("左移"),TEXT("Move left"),EKeys::Left},
            {EKeys::D,TEXT("右移"),TEXT("Move right"),EKeys::Right},
            {EKeys::SpaceBar,TEXT("跳跃"),TEXT("Jump")},
            {EKeys::LeftShift,TEXT("快跑"),TEXT("Sprint"),EKeys::RightShift},
            {EKeys::LeftControl,TEXT("翻滚"),TEXT("Roll"),EKeys::RightControl},
            {EKeys::C,TEXT("蹲下 / 切换材质"),TEXT("Crouch / material")},
            {EKeys::P,TEXT("环视 / 自由指针"),TEXT("Mouse mode")},
            {EKeys::LeftMouseButton,TEXT("使用 / 攻击 / 放置"),TEXT("Use / attack / place")},
            {EKeys::RightMouseButton,TEXT("瞄准 / 防御 / 转镜"),TEXT("Aim / guard / orbit")},
            {EKeys::B,TEXT("建造目录"),TEXT("Build menu")},
            {EKeys::R,TEXT("旋转 / 工具模式"),TEXT("Rotate / tool mode")},
            {EKeys::LeftAlt,TEXT("吸附对齐"),TEXT("Snap"),EKeys::RightAlt},
            {EKeys::G,TEXT("积木模式"),TEXT("Block mode")},
            {EKeys::T,TEXT("绞盘"),TEXT("Winch")},
            {EKeys::Y,TEXT("敲击接头"),TEXT("Strike joint")},
            {EKeys::X,TEXT("收起 / 解除"),TEXT("Stow / release")},
            {EKeys::Tab,TEXT("背包"),TEXT("Backpack"),EKeys::I},
            {EKeys::M,TEXT("星图"),TEXT("Star chart")},
            {EKeys::J,TEXT("营地"),TEXT("Camp")},
            {EKeys::F,TEXT("拾取"),TEXT("Pick up")},
            {EKeys::E,TEXT("私人箱子"),TEXT("Chest")},
            {EKeys::K,TEXT("长剑"),TEXT("Sword")},
            {EKeys::U,TEXT("弓箭"),TEXT("Bow")},
            {EKeys::Q,TEXT("选择目标"),TEXT("Select target")},
            {EKeys::H,TEXT("上车 / 下车"),TEXT("Mount / dismount")},
            {EKeys::L,TEXT("疾步"),TEXT("Dash")},
            {EKeys::Home,TEXT("复位镜头"),TEXT("Reset camera")},
            {EKeys::V,TEXT("整星视角"),TEXT("Planet view")},
            {EKeys::F9,TEXT("战斗反馈"),TEXT("Combat feedback")},
#define GH_SLOT(Key,N) {EKeys::Key,TEXT("快捷栏 " #N),TEXT("Hotbar " #N)},
            GH_SLOT(One,1) GH_SLOT(Two,2) GH_SLOT(Three,3) GH_SLOT(Four,4) GH_SLOT(Five,5)
            GH_SLOT(Six,6) GH_SLOT(Seven,7) GH_SLOT(Eight,8) GH_SLOT(Nine,9) GH_SLOT(Zero,0)
#undef GH_SLOT
        };
        return Table;
    }

    FLinearColor Swatch(int32 Index)
    {
        static const FLinearColor Colors[] = {FLinearColor::White,{.05f,.98f,1},{1,.72f,.05f},
            {.25f,1,.18f},{1,.16f,.45f},{.67f,.38f,1}};
        return Colors[FMath::Clamp(Index,0,5)];
    }

    static bool Valid(const FOption& D,double N)
    {
        return FMath::IsFinite(N) && N>=D.Min && N<=D.Max &&
            (!(D.Toggle() || D.Choices) || FMath::FloorToDouble(N)==N);
    }

    static bool Allowed(const FInputChord& C)
    {
        return C.Key.IsValid() && !C.Key.IsGamepadKey() && !C.Key.IsAxis1D() && !C.Key.IsAxis2D() &&
            C.Key!=EKeys::Escape && C.Key!=EKeys::F10 && C.Key!=EKeys::F6 && C.Key!=EKeys::F7 &&
            !(C.bAlt && C.Key==EKeys::F4);
    }

    static FString SlotName(int32 Slot)
    {
        return Actions()[Slot/2].Key.ToString() + (Slot%2 ? TEXT(".Alt") : TEXT(".Main"));
    }
}

UGHPlayerSettings* UGHPlayerSettings::For(const UWorld* World)
{
    auto* Player = World ? World->GetFirstLocalPlayerFromController() : nullptr;
    return Player ? Player->GetSubsystem<UGHPlayerSettings>() : nullptr;
}

void UGHPlayerSettings::DefaultKeys()
{
    Bindings.Reset();
    for (const auto& Row : GH::Options::Actions())
    {
        Bindings.Emplace(Row.Key);
        Bindings.Emplace(Row.Alternate);
    }
}

void UGHPlayerSettings::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    Overrides.SetNum(int32(GH::Options::EId::Count));
    DefaultKeys();
    // 本机启动器的 GameUserSettingsIni 每局都在新的日志目录，偏好需要稳定的独立档位。
    FString Name = FParse::Param(FCommandLine::Get(),TEXT("GHSecondPlayer")) ? TEXT("Client2") : TEXT("Client1");
    Path = FPaths::ProjectSavedDir()/TEXT("Config")/FPlatformProperties::IniPlatformName()/
        (TEXT("PlayerSettings-")+Name+TEXT(".ini"));
#if WITH_DEV_AUTOMATION_TESTS
    if (FApp::IsUnattended())
    {
        FString Slot;
        FGuid Id;
        Path.Reset();
        if (!FParse::Value(FCommandLine::Get(),TEXT("GHSettingsTest="),Slot) ||
            !FGuid::ParseExact(Slot,EGuidFormats::Digits,Id)) return;
        Path = FPaths::ProjectSavedDir()/TEXT("Automation")/Id.ToString()/(Name+TEXT(".ini"));
    }
#endif
    if (!FPaths::FileExists(Path)) return;
    FConfigFile File;
    File.Read(Path);
    FString Text;
    for (const auto& D : GH::Options::Registry())
    {
        double N;
        if (File.GetString(TEXT("Preferences"),D.Key,Text) && Text.IsNumeric() &&
            LexTryParseString(N,*Text) && GH::Options::Valid(D,N)) Overrides[int32(D.Id)]=N;
    }
    auto Candidate = Bindings;
    for (int32 I=0; I<Candidate.Num(); ++I)
    {
        if (!File.GetString(TEXT("Bindings"),*GH::Options::SlotName(I),Text)) continue;
        FString Key, Mask;
        if (Text == TEXT("-")) { Candidate[I]=FInputChord(); continue; }
        if (!Text.Split(TEXT("|"),&Key,&Mask) || !Mask.IsNumeric()) continue;
        const int32 M = FCString::Atoi(*Mask);
        if (M<0 || M>15) continue;
        const FInputChord C(FKey(FName(*Key)),M&1,M&2,M&4,M&8);
        if (GH::Options::Allowed(C)) Candidate[I]=C;
    }
    for (int32 I=0; I<Candidate.Num(); ++I)
        if (Candidate[I].Key.IsValid() && Candidate.IndexOfByKey(Candidate[I])!=I)
        {
            Candidate = Bindings;
            break;
        }
    Bindings = MoveTemp(Candidate);
    if (Modified(GH::Options::EId::Language)) ApplyLanguage();
}

void UGHPlayerSettings::Deinitialize()
{
    Flush();
    Super::Deinitialize();
}

double UGHPlayerSettings::Get(GH::Options::EId Id) const
{
    const auto& D = GH::Options::Registry()[int32(Id)];
    if (Overrides[int32(Id)].IsSet()) return Overrides[int32(Id)].GetValue();
    if (D.Initial.IsSet()) return D.Initial.GetValue();
    return GH::Debug::Read(GetWorld(),D.Source);
}

bool UGHPlayerSettings::Modified(GH::Options::EId Id) const
{
    return Overrides[int32(Id)].IsSet();
}

void UGHPlayerSettings::ApplyLanguage()
{
    FInternationalization::Get().SetCurrentLanguage(English() ? TEXT("en") : TEXT("zh-Hans"));
}

bool UGHPlayerSettings::Set(GH::Options::EId Id, double Value, bool bSave)
{
    if (Id>=GH::Options::EId::Count || !GH::Options::Valid(GH::Options::Registry()[int32(Id)],Value)) return false;
    Overrides[int32(Id)]=Value;
    if (Id==GH::Options::EId::Language) ApplyLanguage();
    bDirty=true;
    return !bSave || Flush();
}

void UGHPlayerSettings::Reset(GH::Options::EId Id)
{
    Overrides[int32(Id)].Reset();
    if (Id==GH::Options::EId::Language) ApplyLanguage();
    bDirty=true;
    Flush();
}

void UGHPlayerSettings::ResetPage(GH::Options::EPage Page)
{
    if (Page==GH::Options::EPage::Keys) DefaultKeys();
    for (const auto& D : GH::Options::Registry())
        if (D.Page==Page) Overrides[int32(D.Id)].Reset();
    if (Page==GH::Options::EPage::Game) ApplyLanguage();
    bDirty=true;
    Flush();
}

bool UGHPlayerSettings::Flush()
{
    if (!bDirty || Path.IsEmpty()) return true;
    FConfigFile File;
    File.SetString(TEXT("Preferences"),TEXT("Version"),TEXT("1"));
    for (const auto& D : GH::Options::Registry())
        if (Modified(D.Id)) File.SetString(TEXT("Preferences"),D.Key,*FString::SanitizeFloat(Get(D.Id),0));
    for (int32 I=0; I<Bindings.Num(); ++I)
    {
        const auto& C=Bindings[I];
        const auto& Action=GH::Options::Actions()[I/2];
        if (C==FInputChord(I%2 ? Action.Alternate : Action.Key)) continue;
        const int32 Mask=C.bShift+2*C.bCtrl+4*C.bAlt+8*C.bCmd;
        const FString Value = C.Key.IsValid() ? C.Key.ToString()+TEXT("|")+FString::FromInt(Mask) : TEXT("-");
        File.SetString(TEXT("Bindings"),*GH::Options::SlotName(I),*Value);
    }
    FString Text;
    File.WriteToString(Text);
    const FString Dest=FPaths::ConvertRelativePathToFull(Path);
    const FString Temp=Dest+TEXT(".")+FGuid::NewGuid().ToString()+TEXT(".tmp");
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(Dest),true);
    std::error_code Error;
    const bool bWritten=FFileHelper::SaveStringToFile(Text,*Temp,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    if (bWritten) std::filesystem::rename(*Temp,*Dest,Error);
    bDirty=bFailed=!bWritten || bool(Error);
    if (bFailed) IFileManager::Get().Delete(*Temp);
    return !bFailed;
}

int32 UGHPlayerSettings::Conflict(const FInputChord& Chord) const
{
    return Chord.Key.IsValid() ? Bindings.IndexOfByKey(Chord) : INDEX_NONE;
}

bool UGHPlayerSettings::Bind(int32 Slot, const FInputChord& Chord, bool bReplace)
{
    if (!Bindings.IsValidIndex(Slot) || (Chord.Key.IsValid() && !GH::Options::Allowed(Chord))) return false;
    const int32 Other=Conflict(Chord);
    if (Other!=INDEX_NONE && Other!=Slot)
    {
        if (!bReplace) return false;
        Bindings[Other]=FInputChord();
    }
    Bindings[Slot]=Chord;
    bDirty=true;
    return Flush();
}

void UGHPlayerSettings::ResetAction(int32 Index)
{
    const auto& D=GH::Options::Actions()[Index];
    for (const auto Key : {D.Key,D.Alternate})
    {
        const int32 Taken=Conflict(FInputChord(Key));
        if (Taken!=INDEX_NONE) Bindings[Taken]=FInputChord();
    }
    Bindings[Index*2]=FInputChord(D.Key);
    Bindings[Index*2+1]=FInputChord(D.Alternate);
    bDirty=true;
    Flush();
}

FKey UGHPlayerSettings::Resolve(FKey Key,const FModifierKeysState& Mods) const
{
    if (Key==EKeys::Escape) return Key;
    int32 Slot=Conflict(FInputChord(Key,Mods.IsShiftDown(),Mods.IsControlDown(),Mods.IsAltDown(),Mods.IsCommandDown()));
    if (Slot==INDEX_NONE) Slot=Conflict(FInputChord(Key));
    return Slot==INDEX_NONE ? EKeys::Invalid : GH::Options::Actions()[Slot/2].Key;
}

FText UGHPlayerSettings::Label(FKey Logical) const
{
    const int32 Index=GH::Options::Actions().IndexOfByPredicate([Logical](const GH::Options::FAction& A){return A.Key==Logical;});
    if (Index==INDEX_NONE) return Logical.GetDisplayName(false);
    const auto& Primary=Bindings[2*Index];
    const auto& C=Primary.Key.IsValid() ? Primary : Bindings[2*Index+1];
    if (!C.Key.IsValid()) return INVTEXT("—");
    if (C.Key==EKeys::LeftAlt) return INVTEXT("Alt");
    if (C.Key==EKeys::LeftShift) return INVTEXT("Shift");
    if (C.Key==EKeys::LeftControl) return INVTEXT("Ctrl");
    if (C.Key==EKeys::LeftMouseButton && !C.HasAnyModifierKeys()) return INVTEXT("左键");
    if (C.Key==EKeys::RightMouseButton && !C.HasAnyModifierKeys()) return INVTEXT("右键");
    return C.GetInputText(false);
}

FText UGHPlayerSettings::Hint(const FText& Text,bool bAlways) const
{
    if (!bAlways && !On(GH::Options::EId::Hints)) return FText::GetEmpty();
    FString Original=Text.ToString();
    if (Original.Contains(TEXT("Alt")))
    {
        const int32 Mode = int32(Get(GH::Options::EId::Snap));
        if (Mode==1)
        {
            Original.ReplaceInline(TEXT("松开 Alt"),TEXT("按下 Alt"));
            Original.ReplaceInline(TEXT("按住 Alt"),TEXT("松开 Alt"));
            Original.ReplaceInline(TEXT("Alt 边缘吸附"),TEXT("按住 Alt 关闭吸附"));
            Original.ReplaceInline(TEXT("·   Alt 吸附"),TEXT("·   松开 Alt 吸附"));
        }
        else if (Mode>=2)
        {
            Original.ReplaceInline(TEXT("松开 Alt 自由放置"),TEXT("始终吸附"));
            Original.ReplaceInline(TEXT("松开 Alt 取消吸附"),TEXT("始终吸附"));
            Original.ReplaceInline(TEXT("请按住 Alt 对齐相邻构件或已拆地基原址"),TEXT("吸附已关闭，可在建造设置中开启后对齐或原址补建"));
            Original.ReplaceInline(TEXT("按住 Alt 吸附或原址补建"),Mode==2 ? TEXT("自动吸附或原址补建") : TEXT("吸附已关闭"));
            Original.ReplaceInline(TEXT("按住 Alt "),Mode==2 ? TEXT("自动") : TEXT("已关闭"));
            Original.ReplaceInline(TEXT("Alt "),Mode==2 ? TEXT("自动") : TEXT("已关闭"));
        }
    }
    FString Out;
    for (int32 I=0; I<Original.Len();)
    {
        const int32 Begin=I;
        if (Original[I]>=TEXT('A') && Original[I]<=TEXT('Z'))
        {
            while (I<Original.Len() && FChar::IsAlpha(Original[I]) && Original[I]<128) ++I;
            const FString Token=Original.Mid(Begin,I-Begin);
            if (Token==TEXT("Alt")) Out+=Label(EKeys::LeftAlt).ToString();
            else if ((Token==TEXT("Shift") || Token==TEXT("Ctrl")) && Original.Mid(I,3)==TEXT(" + ")) Out+=Token;
            else if (Token==TEXT("Shift")) Out+=Label(EKeys::LeftShift).ToString();
            else if (Token==TEXT("Ctrl")) Out+=Label(EKeys::LeftControl).ToString();
            else if ((Token==TEXT("A") || Token==TEXT("B")) && Original.StartsWith(TEXT("接头 "))) Out+=Token;
            else if (Token.Len()==1 || Token==TEXT("Tab") || Token==TEXT("Home"))
            {
                const FKey Key{FName(*Token)};
                Out+=GH::Options::Actions().ContainsByPredicate([&](const GH::Options::FAction& A){return A.Key==Key;}) ? Label(Key).ToString() : Token;
            }
            else Out+=Token;
        }
        else if (Original[I]==TEXT('左') && Original[I+1]==TEXT('键')) { Out+=Label(EKeys::LeftMouseButton).ToString(); I+=2; }
        else if (Original[I]==TEXT('右') && Original[I+1]==TEXT('键')) { Out+=Label(EKeys::RightMouseButton).ToString(); I+=2; }
        else Out+=Original[I++];
    }
    return FText::FromString(Out);
}

int32 UGHPlayerSettings::Rotation(bool bWall,int32 ServerStep) const
{
    static const int32 Base[]={0,15,30,45,90}, Wall[]={0,90,180};
    const int32 Wanted=bWall ? Wall[int32(Get(GH::Options::EId::WallTurn))] : Base[int32(Get(GH::Options::EId::BaseTurn))];
    return Wanted && ServerStep>0 && Wanted%ServerStep==0 ? Wanted : ServerStep;
}

bool UGHPlayerSettings::Snapping(bool bHeld) const
{
    switch (int32(Get(GH::Options::EId::Snap)))
    {
    case 0: return bHeld;
    case 1: return !bHeld;
    case 2: return true;
    default: return false;
    }
}
