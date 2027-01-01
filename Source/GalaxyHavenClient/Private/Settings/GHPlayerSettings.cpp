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
            if (D.Initial.IsSet() != (D.Source == EGHParam::Invalid)) return false;
        return true;
    }(), "Each player option needs exactly one default source");
    TConstArrayView<FOption> Registry() { return Items; }

    TConstArrayView<FAction> HotbarActions()
    {
        static const FAction Slots[] = {
#define GH_SLOT(Key,N) {EKeys::Key,TEXT("快捷栏 " #N),TEXT("Hotbar " #N)},
            GH_SLOT(One,1) GH_SLOT(Two,2) GH_SLOT(Three,3) GH_SLOT(Four,4) GH_SLOT(Five,5)
            GH_SLOT(Six,6) GH_SLOT(Seven,7) GH_SLOT(Eight,8) GH_SLOT(Nine,9) GH_SLOT(Zero,0)
#undef GH_SLOT
        };
        return Slots;
    }

    TConstArrayView<FAction> Actions()
    {
        // 以原键作为稳定动作编号，保留战斗、建造及背包各自的上下文分派。
        static const TArray<FAction> Table = []
        {
            TArray<FAction> Rows = {
                {EKeys::W,TEXT("前进"),TEXT("Forward"),EKeys::Up},
                {EKeys::S,TEXT("后退"),TEXT("Backward"),EKeys::Down},
                {EKeys::A,TEXT("左移"),TEXT("Move left"),EKeys::Left},
                {EKeys::D,TEXT("右移"),TEXT("Move right"),EKeys::Right},
                {EKeys::SpaceBar,TEXT("跳跃 / 二段跳 / 跳爬或跳离 / 飞行上升"),TEXT("Jump / double jump / leap up or off a wall / ascend")},
                {EKeys::LeftShift,TEXT("快跑"),TEXT("Sprint"),EKeys::RightShift},
                {EKeys::LeftControl,TEXT("翻滚"),TEXT("Roll"),EKeys::RightControl},
                {EKeys::C,TEXT("蹲下 / 飞行下降"),TEXT("Crouch / descend")},
                {EKeys::LeftMouseButton,TEXT("使用 / 攻击 / 放置"),TEXT("Use / attack / place")},
                {EKeys::RightMouseButton,TEXT("瞄准 / 防御 / 建造环视"),TEXT("Aim / guard / look around while building")},
                {EKeys::R,TEXT("切换姿态 / 工具模式"),TEXT("Cycle pose / tool mode")},
                {EKeys::G,TEXT("按住调整抓取点 / 松开恢复自动吸附"),TEXT("Hold to adjust grip / release for auto snap")},
                {EKeys::LeftAlt,TEXT("复位朝向"),TEXT("Reset orientation"),EKeys::RightAlt},
                {EKeys::T,TEXT("绞盘"),TEXT("Winch")},
                {EKeys::Y,TEXT("敲击接头"),TEXT("Strike joint")},
                {EKeys::X,TEXT("收起 / 解除"),TEXT("Stow / release")},
                {EKeys::Tab,TEXT("背包"),TEXT("Backpack"),EKeys::I},
                {EKeys::B,TEXT("建造"),TEXT("Build")},
                {EKeys::Enter,TEXT("确认建造"),TEXT("Confirm build")},
                {EKeys::M,TEXT("星图"),TEXT("Star chart")},
                {EKeys::J,TEXT("营地"),TEXT("Camp")},
                {EKeys::F,TEXT("拾取"),TEXT("Pick up")},
                {EKeys::E,TEXT("交谈 / 私人箱子"),TEXT("Talk / chest")},
                {EKeys::K,TEXT("长剑"),TEXT("Sword")},
                {EKeys::U,TEXT("弓箭"),TEXT("Bow")},
                {EKeys::Q,TEXT("选择目标"),TEXT("Select target")},
                {EKeys::H,TEXT("上车 / 下车"),TEXT("Mount / dismount")},
                {EKeys::P,TEXT("开关远航背包反重力"),TEXT("Toggle anti-gravity pack")},
                {EKeys::O,TEXT("驾驶飞船 / 降落"),TEXT("Pilot / land ship")},
                {EKeys::L,TEXT("施放当前位移技能"),TEXT("Use dash skill")},
                {EKeys::Z,TEXT("切换已学位移技能"),TEXT("Cycle dash skills")},
                {EKeys::Home,TEXT("复位镜头 / 恢复跟随"),TEXT("Reset camera / follow")},
                {EKeys::V,TEXT("整星视角"),TEXT("Planet view")},
                {EKeys::F9,TEXT("战斗反馈"),TEXT("Combat feedback")},
            };
            const auto Slots = HotbarActions();
            Rows.Append(Slots.GetData(), Slots.Num());
            Rows.Add(FAction{EKeys::MiddleMouseButton,TEXT("建造取样"),TEXT("Sample building piece")});
            return Rows;
        }();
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
    // 新档使用设置页的默认界面语言，命令行明确指定语言时优先沿用启动参数。
    FString Culture;
    if (FParse::Value(FCommandLine::Get(),TEXT("culture="),Culture) && Culture.StartsWith(TEXT("en")))
        Overrides[int32(GH::Options::EId::Language)] = 1.;
    ApplyLanguage();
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
    const auto ReadNumber=[](const FString& Field,auto& Out){return Field.IsNumeric() && LexTryParseString(Out,*Field);};
    for (const auto& D : GH::Options::Registry())
    {
        double N;
        if (File.GetString(TEXT("Preferences"),D.Key,Text) && ReadNumber(Text,N) &&
            GH::Options::Valid(D,N)) Overrides[int32(D.Id)]=N;
    }
    if (const auto* Windows=File.FindSection(TEXT("Windows")))
    {
        for (const auto& Pair : *Windows)
        {
            GH::Options::FWindowLayout Layout;
            TArray<FString> Fields;
            if (!Pair.Key.IsNone() && Pair.Value.GetSavedValue().ParseIntoArray(Fields,TEXT(","),false)==3 &&
                ReadNumber(Fields[0],Layout.Position.X) && ReadNumber(Fields[1],Layout.Position.Y) &&
                ReadNumber(Fields[2],Layout.Scale) && Layout.Valid())
                WindowLayouts.Add(Pair.Key,Layout);
        }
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
    // 玩家自定义键优先于新动作的默认键。局部冲突只清空被占用的槽。
    for (int32 I=0; I<Candidate.Num(); ++I)
    {
        if (!Candidate[I].Key.IsValid()) continue;
        const int32 First = Candidate.IndexOfByKey(Candidate[I]);
        if (First != I) Candidate[Candidate[First] == Bindings[First] ? First : I] = FInputChord();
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

// 战斗反馈同时调节闪光与镜震，保留玩家单独设定的镜头震动强度。
float UGHPlayerSettings::ComfortScale() const
{
    const int32 Level = int32(Get(GH::Options::EId::CombatFeedback));
    return Level == 0 ? 1.f : Level == 1 ? .3f : 0.f;
}

FText UGHPlayerSettings::CycleComfort()
{
    constexpr auto Id = GH::Options::EId::CombatFeedback;
    const int32 Level = (int32(Get(Id)) + 1) % 3;
    if (!Set(Id, Level))
        return English() ? INVTEXT("Combat feedback changed but could not be saved") : INVTEXT("战斗反馈已调整，设置未能保存");
    if (Level == 1) return English() ? INVTEXT("Combat shake and flashes reduced") : INVTEXT("战斗镜震与闪光已减弱");
    if (Level == 2) return English() ? INVTEXT("Combat shake and flashes off") : INVTEXT("战斗镜震与闪光已关闭");
    return English() ? INVTEXT("Combat shake and flashes restored") : INVTEXT("战斗镜震与闪光已恢复");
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
    if (Page==GH::Options::EPage::HUD) WindowLayouts.Reset();
    for (const auto& D : GH::Options::Registry())
        if (D.Page==Page) Overrides[int32(D.Id)].Reset();
    if (Page==GH::Options::EPage::Game) ApplyLanguage();
    bDirty=true;
    Flush();
}

void UGHPlayerSettings::SetWindowLayout(FName Id, const GH::Options::FWindowLayout& Layout)
{
    if (Id.IsNone() || !Layout.Valid() || On(GH::Options::EId::LockWindows)) return;
    WindowLayouts.Add(Id,Layout);
    bDirty=true;
    Flush();
}

void UGHPlayerSettings::ResetWindowLayouts()
{
    WindowLayouts.Reset();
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
    for (const auto& Pair : WindowLayouts)
    {
        const auto& Layout=Pair.Value;
        File.SetString(TEXT("Windows"),*Pair.Key.ToString(),
            *FString::Printf(TEXT("%.6f,%.6f,%.6f"),Layout.Position.X,Layout.Position.Y,Layout.Scale));
    }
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

bool UGHPlayerSettings::UsesModifier(FKey Key) const
{
    const auto Modifier = EModifierKey::FromBools(
        Key == EKeys::LeftControl || Key == EKeys::RightControl,
        Key == EKeys::LeftAlt || Key == EKeys::RightAlt,
        Key == EKeys::LeftShift || Key == EKeys::RightShift,
        Key == EKeys::LeftCommand || Key == EKeys::RightCommand);
    return Bindings.ContainsByPredicate([Modifier](const FInputChord& C) { return (C.GetModifierKey() & Modifier) != 0; });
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

bool UGHPlayerSettings::ResetAction(int32 Index, bool bReplace)
{
    if (!GH::Options::Actions().IsValidIndex(Index)) return false;
    const auto& D=GH::Options::Actions()[Index];
    // 主键与备用键同时恢复，确认前不清空任何占用槽。
    const int32 Taken[]={Conflict(FInputChord(D.Key)),Conflict(FInputChord(D.Alternate))};
    for (const int32 Slot : Taken)
        if (!bReplace && Slot!=INDEX_NONE && Slot/2!=Index) return false;
    for (const int32 Slot : Taken)
        if (Slot!=INDEX_NONE) Bindings[Slot]=FInputChord();
    Bindings[Index*2]=FInputChord(D.Key);
    Bindings[Index*2+1]=FInputChord(D.Alternate);
    bDirty=true;
    return Flush();
}

FInputChord UGHPlayerSettings::MakeChord(FKey Key, const FModifierKeysState& Mods)
{
    return FInputChord(Key, Mods.IsShiftDown(), Mods.IsControlDown(), Mods.IsAltDown(), Mods.IsCommandDown());
}

FKey UGHPlayerSettings::Resolve(FKey Key,const FModifierKeysState& Mods) const
{
    if (Key==EKeys::Escape) return Key;
    int32 Slot=Conflict(MakeChord(Key,Mods));
    if (Slot==INDEX_NONE) Slot=Conflict(FInputChord(Key));
    return Slot==INDEX_NONE ? EKeys::Invalid : GH::Options::Actions()[Slot/2].Key;
}

FText UGHPlayerSettings::Label(FKey Logical) const
{
    const int32 Index=GH::Options::Actions().IndexOfByPredicate([Logical](const GH::Options::FAction& A){return A.Key==Logical;});
    if (Index==INDEX_NONE) return Logical.GetDisplayName(false);
    const auto& Primary=Bindings[2*Index];
    return ChordLabel(Primary.Key.IsValid() ? Primary : Bindings[2*Index+1]);
}

FText UGHPlayerSettings::ChordLabel(const FInputChord& C) const
{
    if (!C.Key.IsValid()) return INVTEXT("—");
    if (C.HasAnyModifierKeys()) return C.GetInputText(false);
    if (C.Key==EKeys::LeftAlt) return INVTEXT("Alt");
    if (C.Key==EKeys::LeftShift) return INVTEXT("Shift");
    if (C.Key==EKeys::LeftControl) return INVTEXT("Ctrl");
    if (C.Key==EKeys::MiddleMouseButton) return English() ? INVTEXT("MMB") : INVTEXT("中键");
    if (C.Key==EKeys::LeftMouseButton) return English() ? INVTEXT("LMB") : INVTEXT("左键");
    if (C.Key==EKeys::RightMouseButton) return English() ? INVTEXT("RMB") : INVTEXT("右键");
    return C.GetInputText(false);
}

FText UGHPlayerSettings::Hint(const FText& Text,bool bAlways) const
{
    if (!bAlways && !On(GH::Options::EId::Hints)) return FText::GetEmpty();
    FString Original=Text.ToString();
    FString Out;
    for (int32 I=0; I<Original.Len();)
    {
        const int32 Begin=I;
        const bool bMouseKey = I+1 < Original.Len() && Original[I+1]==TEXT('键');
        if (Original[I]>=TEXT('A') && Original[I]<=TEXT('Z'))
        {
            while (I<Original.Len() && FChar::IsAlpha(Original[I]) && Original[I]<128) ++I;
            const FString Token=Original.Mid(Begin,I-Begin);
            if (Token==TEXT("Alt")) Out+=Label(EKeys::LeftAlt).ToString();
            else if ((Token==TEXT("Shift") || Token==TEXT("Ctrl")) && Original.Mid(I,3)==TEXT(" + ")) Out+=Token;
            else if (Token==TEXT("Shift")) Out+=Label(EKeys::LeftShift).ToString();
            else if (Token==TEXT("Ctrl")) Out+=Label(EKeys::LeftControl).ToString();
            else if ((Token==TEXT("A") || Token==TEXT("B")) && Original.StartsWith(TEXT("接头 "))) Out+=Token;
            else if (Token==TEXT("F") && Begin>0 && FChar::IsDigit(Original[Begin-1])) Out+=Token;
            else if (Token.Len()==1 || Token==TEXT("Tab") || Token==TEXT("Home"))
            {
                const FKey Key{FName(*Token)};
                Out+=GH::Options::Actions().ContainsByPredicate([&](const GH::Options::FAction& A){return A.Key==Key;}) ? Label(Key).ToString() : Token;
            }
            else Out+=Token;
        }
        else if (bMouseKey && Original[I]==TEXT('左')) { Out+=Label(EKeys::LeftMouseButton).ToString(); I+=2; }
        else if (bMouseKey && Original[I]==TEXT('中')) { Out+=Label(EKeys::MiddleMouseButton).ToString(); I+=2; }
        else if (bMouseKey && Original[I]==TEXT('右')) { Out+=Label(EKeys::RightMouseButton).ToString(); I+=2; }
        else Out+=Original[I++];
    }
    return FText::FromString(Out);
}
