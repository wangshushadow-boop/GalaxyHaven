#include "Debug/SGHDebugPanel.h"
#include "Debug/GHDebugKeys.h"
#include "Debug/GHDebugRelated.h"
#include "Debug/Inspect/SGHDebugInspect.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Misc/ConfigCacheIni.h"
#include "Planet/GHPlanetCharacter.h"
#include "Settings/GHPlayerSettings.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSlider.h"
#include "Widgets/Input/SInputKeySelector.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace GH::Debug
{
    static const FLinearColor Cyan(.18f,.86f,.93f);
    static const FLinearColor Muted(.62f,.7f,.8f);

    static TSharedRef<STextBlock> Label(const FString& Name, int32 Size = 10, FLinearColor Tint = Muted)
    {
        return SNew(STextBlock).Text(FText::FromString(Name)).ColorAndOpacity(Tint)
            .Font(FCoreStyle::GetDefaultFontStyle("Regular", Size));
    }

    static FString GroupLabel(const FString& Domain)
    {
        static const TMap<FString,FString> Groups = {
            {TEXT("Camera"),TEXT("相机")}, {TEXT("Placement"),TEXT("选位吸附")},
            {TEXT("Combat"),TEXT("战斗")}, {TEXT("Movement"),TEXT("移动")},
            {TEXT("Building"),TEXT("建造")}, {TEXT("Action"),TEXT("动作")},
            {TEXT("Mount"),TEXT("骑乘")}, {TEXT("Terrain"),TEXT("地形")},
            {TEXT("Economy"),TEXT("经济")}, {TEXT("Network"),TEXT("本机性能与网络")},
            {TEXT("Presentation"),TEXT("动画与界面")},
            {TEXT("World"),TEXT("下次开服")}, {TEXT("Wildlife"),TEXT("野兽")},
            {TEXT("Inventory"),TEXT("背包")}, {TEXT("Journey"),TEXT("营地")},
            {TEXT("Resources"),TEXT("资源")}, {TEXT("TerrainTool"),TEXT("地形工具")},
            {TEXT("TerrainUI"),TEXT("施工反馈")}, {TEXT("Audio"),TEXT("音量")},
            {TEXT("BuildInput"),TEXT("施工手势")}, {TEXT("Crafting"),TEXT("生产")},
            {TEXT("Dash"),TEXT("疾步")}, {TEXT("Harvest"),TEXT("采集")},
            {TEXT("Loot"),TEXT("掉落")}, {TEXT("Melee"),TEXT("近战")}, {TEXT("Archery"),TEXT("弓箭")},
            {TEXT("Firearms"),TEXT("枪械")},
            {TEXT("Physics"),TEXT("物理")}, {TEXT("Quest"),TEXT("任务")},
            {TEXT("Training"),TEXT("训练兽")}, {TEXT("Vitals"),TEXT("角色属性")}
        };
        if (const auto* Name = Groups.Find(Domain)) return *Name;
        return Domain;
    }

    static FString Number(double Value)
    {
        return FString::Printf(TEXT("%.10g"),Value);
    }

    static const TCHAR* SourceLabel(const FDef& D, const UGHDebugTuning& Store)
    {
        if (D.Business()) return TEXT("业务 CSV");
        if (Store.UsesProjectFile(D.Id)) return TEXT("项目设置 INI");
        if (!FCString::Strcmp(D.Policy,TEXT("新世界"))) return TEXT("开服星图");
        if (!FCString::Strcmp(D.Domain,TEXT("Network"))) return TEXT("引擎启动值");
        if (D.Local() && Store.Baseline(D.Id) != D.Setting.GetValue()) return TEXT("本机控制台");
        return TEXT("UE 配置");
    }

    static bool PracticeOnly(const FDef& D)
    {
        // 持剑格挡也读取 Guard 的时长、角度、减免等，不能将整个战斗域列为练习专用。
        return D.Id == P::ArmorDefense || D.Id == P::InitialPoise || D.Id == P::PoiseDamage ||
               FStringView(D.Key).StartsWith(TEXT("Combat.MultiHit."));
    }

    static FString ScopeAndTiming(const FDef& D, const UGHDebugTuning& Store)
    {
        if (D.Local()) return TEXT("本机 · 下次使用");
        const TCHAR* Scope = TEXT("全服");
        const TCHAR* Timing = D.Policy;
        if (PracticeOnly(D))
        {
            Scope = Store.PracticeEnabled() ? TEXT("全服 · 仅练习（已开启）") : TEXT("仅练习（本服未开启）");
            if (D.Id == P::ArmorDefense) Timing = TEXT("穿护甲时 · 下次训练兽反击预警");
        }
        else if (D.Id == P::TrainingRangeCm || D.Id == P::CounterPower || !FCString::Strcmp(D.Domain,TEXT("Training")))
            Scope = TEXT("全服 · 训练兽");
        else if (!FCString::Strcmp(D.Domain,TEXT("Wildlife"))) Scope = TEXT("全服 · 野兽");
        else if (!FCString::Strcmp(D.Domain,TEXT("Vitals")) || !FCString::Strcmp(D.Domain,TEXT("Movement")))
            Scope = TEXT("全服 · 角色");
        else if (D.Id == P::Reach) Timing = TEXT("同步后生效");
        else if (D.Id == P::StoneMaxHP || D.Id == P::WoodMaxHP) Scope = TEXT("全服 · 仅积木");
        else if (!FCString::Strcmp(D.Policy,TEXT("新世界"))) Timing = TEXT("保存后下次开服");
        return FString::Printf(TEXT("%s · %s"), Scope, Timing);
    }

    // 个人选项与单角色指令叠加在调参值上。只能提示其实际值，不能把它写回参数。
    static FString IndividualValue(const FDef& D, const UGHDebugComponent* Service)
    {
        if (!Service) return {};
        if (D.Id == P::Sprint)
        {
            const auto* PC = Cast<APlayerController>(Service->GetOwner());
            const auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
            if (Pawn && Pawn->DebugSprint() > 0.f)
                return TEXT("   当前角色指令优先 ") + Number(Pawn->DebugSprint());
        }
        if (D.Local())
            if (const auto* Settings = UGHPlayerSettings::For(Service->GetWorld()))
                for (const auto& Option : Options::Registry())
                    if (Option.Source == D.Id && Settings->Modified(Option.Id))
                        return TEXT("   个人偏好优先 ") + Number(Settings->Get(Option.Id));
        return {};
    }
}

void SGHDebugPanel::Construct(const FArguments&, UGHDebugComponent* Service, const FString& InstanceName,
    const FConfigFile& Layout, TSharedRef<FGHDebugKeys> Bindings)
{
    using namespace GH::Debug;
    Keys=Bindings;
    Instance = InstanceName;
    Component = Service;
    Tuning = Service->Tuning();
    Service->Receipt.AddSP(this,&SGHDebugPanel::Received);
    Layout.GetArray(TEXT("Panel"),TEXT("Favorite"),Favorites);
    Layout.GetString(TEXT("Panel"),TEXT("Search"),Search);
    if (!Layout.GetString(TEXT("Panel"),TEXT("Category"),Category)) Category=TEXT("Camera");
    Layout.GetBool(TEXT("Panel"),TEXT("Changed"),bChangedOnly);
    TArray<FString> Groups{TEXT(""),TEXT("★"),TEXT("最近修改")};
    for (const auto& D : Definitions()) Groups.AddUnique(D.Domain);
    if (!Groups.Contains(Category)) Category.Empty();

    const auto Menu = SNew(SVerticalBox);
    for (const auto& Group : Groups)
    {
        Menu->AddSlot().AutoHeight().Padding(0,1)
        [
            SNew(SButton).ContentPadding(FMargin(9,7))
            .ButtonColorAndOpacity_Lambda([this,Group]
            { return FSlateColor(Group == Category ? FLinearColor(.07f,.39f,.51f) : FLinearColor(.09f,.13f,.19f)); })
            .OnClicked_Lambda([this,Group]{ Category = Group; RefreshRows(); return FReply::Handled(); })
            [ Label(Group.IsEmpty() ? TEXT("全部参数") : Group == TEXT("★") ? TEXT("★ 收藏") : GroupLabel(Group),
                10, FLinearColor::White) ]
        ];
    }
    Message = TEXT("参数按各行标注的条件生效。首端可保存项目设置。业务 CSV 调参只在本局有效。");
    Parameters =
        SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
        .BorderBackgroundColor(FLinearColor(.018f,.027f,.042f)).Padding(13)
        [
            SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight().Padding(0,0,0,10)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().FillWidth(1)
                [
                    SNew(SEditableTextBox).HintText(INVTEXT("搜索名称、稳定键、来源、适用模式或生效时机"))
                    .Text(FText::FromString(Search))
                    .OnTextChanged_Lambda([this](const FText& Text){
                        Search = Text.ToString();
                        if (!Search.IsEmpty()) Category.Reset();
                        RefreshRows();
                    })
                ]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10,0)
                [
                    SNew(SCheckBox).IsChecked(bChangedOnly ? ECheckBoxState::Checked : ECheckBoxState::Unchecked)
                    .OnCheckStateChanged_Lambda([this](ECheckBoxState State)
                    { bChangedOnly = State == ECheckBoxState::Checked; })
                    [Label(TEXT("仅看已改"))]
                ]
                + SHorizontalBox::Slot().AutoWidth()
                [
                    SNew(SButton).Text(INVTEXT("放弃无效修改"))
                    .Visibility_Lambda([this]{
                        return !Request && (!Draft.IsEmpty() || !InvalidInputs.IsEmpty()) ? EVisibility::Visible : EVisibility::Collapsed;
                    })
                    .OnClicked_Lambda([this]{ Discard(); Message = TEXT("已放弃无效修改"); return FReply::Handled(); })
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(6,0,0,0)
                [
                    SNew(SButton).Tag(TEXT("SaveConfig")).Text(INVTEXT("保存配置"))
                    .ToolTipText(INVTEXT("首端将已确认的项目设置写入 Config/DefaultTuning.ini。\n业务 CSV、网络模拟、帧率限制及命中回看仅本局有效。"))
                    .ButtonColorAndOpacity(FLinearColor(.07f,.39f,.51f))
                    .IsEnabled_Lambda([this]{ return Component.IsValid() && Component->CanWrite() && !bSavePending; })
                    .OnClicked_Lambda([this]{ SaveConfig(); return FReply::Handled(); })
                ]
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(0,0,0,6)[ HistoryBar() ]
            + SVerticalBox::Slot().FillHeight(1)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().Padding(0,0,10,0)
                [ SNew(SBox).WidthOverride(105)[ SNew(SScrollBox) + SScrollBox::Slot()[Menu] ] ]
                + SHorizontalBox::Slot().FillWidth(1)
                [ SNew(SScrollBox) + SScrollBox::Slot()[ SAssignNew(Rows,SVerticalBox) ] ]
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(0,4)
            [
                SNew(SBox).MaxDesiredHeight(125)
                .Visibility_Lambda([this]{ return Preview.IsEmpty() && Report.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
                [ SNew(SScrollBox) + SScrollBox::Slot()
                    [ SNew(STextBlock).ColorAndOpacity(Muted).Text_Lambda([this]{ return FText::FromString(Report+Preview); }) ] ]
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(0,9,0,0)
            [
                SNew(STextBlock).AutoWrapText(true)
                .Text_Lambda([this]{ return FText::FromString(Error.IsEmpty() ? Message : Error); })
                .ColorAndOpacity_Lambda([this]{ return FSlateColor(Error.IsEmpty() ? Cyan : FLinearColor(1,.5f,.25f)); })
            ]
        ];
    const auto Tabs = SNew(SHorizontalBox);
    const TCHAR* Names[] = {TEXT("参数"),TEXT("指令"),TEXT("监控"),TEXT("快捷键")};
    for (int32 Index=0; Index<4; ++Index)
    {
        Tabs->AddSlot().AutoWidth().Padding(0,0,5,0)
        [
            SNew(SButton).Text(FText::FromString(Names[Index])).ContentPadding(FMargin(15,6))
            .ButtonColorAndOpacity_Lambda([this,Index]{
                return FSlateColor(Page==Index ? FLinearColor(.07f,.39f,.51f) : FLinearColor(.11f,.16f,.21f));
            })
            .OnClicked_Lambda([this,Index]{ SelectPage(Index); return FReply::Handled(); })
        ];
    }
    Tabs->AddSlot().FillWidth(1).VAlign(VAlign_Center).HAlign(HAlign_Right)
    [ SNew(STextBlock).Text(this,&SGHDebugPanel::Status).ColorAndOpacity(Cyan) ];
    ChildSlot
    [
        SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
        .BorderBackgroundColor(FLinearColor(.018f,.027f,.042f)).Padding(0)
        [
            SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight().Padding(12,10,12,2)[Tabs]
            + SVerticalBox::Slot().FillHeight(1)[SAssignNew(Body,SBox)[Parameters.ToSharedRef()]]
        ]
    ];
    RefreshRows();
}

void SGHDebugPanel::SelectPage(int32 Index)
{
    if (Page==Index || Index<0 || Index>3 || !Component.IsValid()) return;
    Keys->bCapturing=false;
    if (Inspector) Inspector->Stop();
    Inspector.Reset();
    Page=Index;
    if (!Index) Body->SetContent(Parameters.ToSharedRef());
    else if (Index==3) Body->SetContent(ShortcutBar());
    else
    {
        Inspector=SNew(SGHDebugInspect,Component.Get(),Index==1);
        Body->SetContent(Inspector.ToSharedRef());
    }
}

TSharedRef<SWidget> SGHDebugPanel::ShortcutBar()
{
    auto Box=SNew(SVerticalBox);
    Box->AddSlot().AutoHeight().Padding(0,4,0,14)
        [GH::Debug::Label(TEXT("选择按键后按新组合键。按 Esc 取消。优先使用功能键，避免冲突。"))];
    const TCHAR* Captions[]={TEXT("打开或唤回工具窗口"),TEXT("收藏首项减一档"),TEXT("收藏首项加一档")};
    for (int32 I=0; I<UE_ARRAY_COUNT(Captions); ++I)
    {
        Box->AddSlot().AutoHeight().Padding(0,5)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
            [ SNew(SBox).WidthOverride(230)[ GH::Debug::Label(Captions[I],11,FLinearColor::White) ] ]
            + SHorizontalBox::Slot().AutoWidth()
            [
                SNew(SBox).WidthOverride(180)
                [
                    SNew(SInputKeySelector).AllowGamepadKeys(false).KeySelectionText(INVTEXT("请按键…"))
                    .SelectedKey_Lambda([this,I]{ return Keys->Values[I]; })
                    .OnIsSelectingKeyChanged_Lambda([this]{ Keys->bCapturing=!Keys->bCapturing; })
                    .OnKeySelected_Lambda([this,I](const FInputChord& Chord){
                        KeyMessage=Keys->Bind(I,Chord) ? TEXT("已更新。窗口关闭时保存到当前实例。") :
                            TEXT("按键无效或已被其他调试操作占用。");
                    })
                ]
            ]
        ];
    }
    Box->AddSlot().AutoHeight().Padding(0,20,0,6)
    [
        SNew(SHorizontalBox)
        + SHorizontalBox::Slot().AutoWidth()
        [
            SNew(SButton).Text(INVTEXT("恢复默认键位")).OnClicked_Lambda([this]{
                *Keys=FGHDebugKeys();
                KeyMessage=TEXT("已恢复 F10 / F6 / F7");
                return FReply::Handled();
            })
        ]
        + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(12,0)
        [ SNew(STextBlock).Text_Lambda([this]{ return FText::FromString(KeyMessage); }) ]
    ];
    Box->AddSlot().AutoHeight().Padding(0,12)
        [ GH::Debug::Label(TEXT("微调 在游戏窗口获得焦点且工具打开时生效。星标最近添加的参数排在首位。")) ];
    return SNew(SScrollBox) + SScrollBox::Slot().Padding(24)[Box];
}

void SGHDebugPanel::SaveLayout(FConfigFile& Layout) const
{
    Layout.SetArray(TEXT("Panel"),TEXT("Favorite"),Favorites);
    Layout.SetString(TEXT("Panel"),TEXT("Search"),*Search);
    Layout.SetString(TEXT("Panel"),TEXT("Category"),*Category);
    Layout.SetString(TEXT("Panel"),TEXT("Changed"),bChangedOnly ? TEXT("True") : TEXT("False"));
}

void SGHDebugPanel::Disconnect()
{
    if (Inspector) Inspector->Stop();
    Inspector.Reset();
    bSavePending = false;
    if (auto Handle = Throttle.Pin()) UnRegisterActiveTimer(Handle.ToSharedRef());
    Past.Reset();
    Future.Reset();
    if (Component.IsValid()) Component->Receipt.RemoveAll(this);
    Component.Reset();
    Tuning.Reset();
    Discard();
}

FText SGHDebugPanel::Status() const
{
    const auto* Service = Component.Get();
    if (!Service) return INVTEXT("已断开");
    const auto* Owner = Cast<APlayerController>(Service->GetOwner());
    const auto* State = Owner ? Owner->GetPlayerState<APlayerState>() : nullptr;
    return FText::FromString(FString::Printf(TEXT("%s    ·    %s      /      %s      /      %s"),*Instance,
        State ? *State->GetPlayerName() : TEXT("本机"), Service->SessionId() ? TEXT("专服已连接") : TEXT("等待专服"),
        Service->CanWrite() ? TEXT("本机与全服可修改") : TEXT("仅本机可修改")));
}

bool SGHDebugPanel::Matches(const GH::Debug::FDef& D) const
{
    if (!Category.IsEmpty() && Category!=D.Domain &&
        !(Category==TEXT("★") && Favorites.Contains(D.Key)) &&
        !(Category==TEXT("最近修改") && Recent.Contains(D.Key))) return false;
    return Search.IsEmpty() || FString(D.Key).Contains(Search) || FString(D.Label).Contains(Search) ||
        GH::Debug::GroupLabel(D.Domain).Contains(Search) || FString(D.Policy).Contains(Search) ||
        (Tuning.IsValid() && (FString(GH::Debug::SourceLabel(D,*Tuning.Get())).Contains(Search) ||
            GH::Debug::ScopeAndTiming(D,*Tuning.Get()).Contains(Search) ||
            GH::Debug::IndividualValue(D, Component.Get()).Contains(Search))) ||
        (D.Business() && FString(TEXT("GameData/Tuning/Business.csv")).Contains(Search));
}

void SGHDebugPanel::RefreshRows()
{
    using namespace GH::Debug;
    Rows->ClearChildren();
    if (Search.IsEmpty() && !Category.IsEmpty())
    {
        const auto ReadValue=[this](P Id){ return Value(Id); };
        const auto Model=Related(Category,ReadValue);
        if (!Model.Keys.IsEmpty())
        {
            const auto First=Model.Keys[0];
            Rows->AddSlot().AutoHeight().Padding(0,0,0,6)
            [
                SNew(SBox)
                .Visibility_Lambda([this]{ return bChangedOnly ? EVisibility::Collapsed : EVisibility::Visible; })
                .IsEnabled_Lambda([this,First]{
                    return Component.IsValid() && (Def(First).Local() || Component->CanWrite()) &&
                        !Request && Prepared.IsEmpty() && (Draft.IsEmpty() || Presets::SameGroup(Draft[0].Id(),First));
                })
                [RelatedEditor(Category,ReadValue,[this](P Id,double N){ EditRelated(Id,N); })]
            ];
        }
    }
    TArray<P> Ids;
    if (Category == TEXT("最近修改") || Category == TEXT("★"))
    {
        for (const auto& Key : Category == TEXT("★") ? Favorites : Recent)
            if (const auto* D = GH::Debug::Find(Key)) Ids.Add(D->Id);
    }
    else for (const auto& D : Definitions())
        if (Category.IsEmpty() || Category == D.Domain) Ids.Add(D.Id);
    for (const auto Id : Ids)
    {
        const auto& D = Def(Id);
        if (!Matches(D)) continue;
        Rows->AddSlot().AutoHeight().Padding(0,2)[ MakeRow(D.Id) ];
    }
    if (!Rows->GetChildren()->Num())
        Rows->AddSlot().AutoHeight()[Label(Category == TEXT("★") ? TEXT("点参数左侧的星标加入收藏。游戏中可用快捷键微调首项。") : TEXT("当前筛选下没有参数"))];
}

FText SGHDebugPanel::ParameterInfo(EGHParam Id) const
{
    using namespace GH::Debug;
    const auto* Store = Tuning.Get();
    if (!Store) return FText::GetEmpty();
    const auto& D = Def(Id);
    const bool bNextWorld = !FCString::Strcmp(D.Policy,TEXT("新世界"));
    const TCHAR* Kind = bNextWorld ? TEXT("候选") : Store->HasOverride(Id) ? TEXT("本局覆盖") : TEXT("本局");
    FString Info = FString::Printf(TEXT("%s %s   %s基线 %s   v%d"), Kind, *Number(Store->Get(Id)),
        SourceLabel(D,*Store), *Number(Store->Baseline(Id)), Store->Revision(Id));
    if (Store->SavedDefault(Id) != Store->Baseline(Id)) Info += TEXT("   已保存 ") + Number(Store->SavedDefault(Id));
    Info += TEXT("\n") + ScopeAndTiming(D,*Store) + IndividualValue(D,Component.Get());
    if (Id == P::Reach) Info += TEXT(" · 以进入建造时的人物位置为中心，半径 ") + Number(Store->Get(Id) / 100.) + TEXT(" 米");
    return FText::FromString(MoveTemp(Info));
}

TSharedRef<SWidget> SGHDebugPanel::MakeRow(EGHParam Id)
{
    using namespace GH::Debug;
    const auto D = Def(Id);
    return SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
        .BorderBackgroundColor(FLinearColor(.04f,.062f,.09f)).Padding(8,6)
        .ToolTipText_Lambda([this,D]
        {
            if (!Tuning.IsValid()) return FText::GetEmpty();
            FString Detail = D.Business() ? TEXT("GameData/Tuning/Business.csv · 只影响引用此键的记录，重启恢复表值") :
                Persistent(D.Id) ? TEXT("项目设置可保存至 Config/DefaultTuning.ini") : TEXT("仅本局有效");
            if (PracticeOnly(D)) Detail += TEXT("\n本机联机启动命令加 --training 开启练习。");
            if (D.Id == P::ArmorDefense) Detail += TEXT("普通战斗和野兽攻击按常规护甲结算。");
            if (D.Id == P::Sprint) Detail += TEXT("\n角色单独设置快跑速度后，清除角色指令才能跟随全服值。");
            return FText::FromString(FString::Printf(TEXT("%s  ·  %s\n%s  %s – %s %s   步长 %s\n%s\n%s"),
                D.Key, D.Domain, D.Integer ? TEXT("整数") : TEXT("数值"), *Number(D.Min), *Number(D.Max), D.Unit,
                *Number(D.Step), *ParameterInfo(D.Id).ToString(), *Detail));
        })
        .Visibility_Lambda([this,Id]
        {
            return !bChangedOnly || (Tuning.IsValid() && Tuning->Get(Id) != Tuning->SavedDefault(Id)) ||
                Draft.ContainsByPredicate([Id](const auto& Change){ return Change.Id()==Id; })
                ? EVisibility::Visible : EVisibility::Collapsed;
        })
        [
            SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight()
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                [
                    SNew(SButton).ContentPadding(5)
                    .Text_Lambda([this,D]{ return Favorites.Contains(D.Key) ? INVTEXT("★") : INVTEXT("☆"); })
                    .OnClicked_Lambda([this,D]
                    {
                        if (!Favorites.Remove(D.Key)) Favorites.Insert(D.Key,0);
                        if (Category == TEXT("★")) RefreshRows();
                        return FReply::Handled();
                    })
                ]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6,0)
                [ Label(D.Label,11,FLinearColor::White) ]
                + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
                [
                    SNew(STextBlock).AutoWrapText(true).ColorAndOpacity(Muted)
                    .Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
                    .Text_Lambda([this,Id]{ return ParameterInfo(Id); })
                ]
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(0,4,0,0)
            [
                SNew(SHorizontalBox).IsEnabled_Lambda([this,D]
                { return (!Request || Drag == D.Id) && Prepared.IsEmpty() && Component.IsValid() && (D.Local() || Component->CanWrite()); })
                + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(4,0,10,0)
                [
                    SNew(SSlider).MinValue(float(D.Min)).MaxValue(float(D.Max)).StepSize(float(D.Step))
                    .Value_Lambda([this,Id]{ return float(Value(Id)); })
                    .Visibility(D.Integer && D.Min==0 && D.Max==1 ? EVisibility::Collapsed : EVisibility::Visible)
                    .OnMouseCaptureBegin_Lambda([this,Id]{ BeginDrag(Id); })
                    .OnMouseCaptureEnd_Lambda([this]{ EndDrag(); })
                    .OnValueChanged_Lambda([this,D](float N)
                    {
                        Edit(D.Id,FMath::Clamp(FMath::GridSnap(double(N),D.Step),D.Min,D.Max));
                    })
                ]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                [
                    SNew(SCheckBox)
                    .Visibility(D.Integer && D.Min==0 && D.Max==1 ? EVisibility::Visible : EVisibility::Collapsed)
                    .IsChecked_Lambda([this,Id]{ return Value(Id)==1 ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
                    .OnCheckStateChanged_Lambda([this,Id](ECheckBoxState State){ Edit(Id,State==ECheckBoxState::Checked ? 1 : 0); })
                ]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                [
                    SNew(SBox).WidthOverride(88)
                    [
                        SNew(SEditableTextBox).Tag(FName(D.Key))
                        .Text_Lambda([this,Id]{ return FText::FromString(Number(Value(Id))); })
                        .OnTextCommitted_Lambda([this,Id](const FText& Text,ETextCommit::Type Commit)
                        {
                            if (Commit == ETextCommit::OnCleared) return;
                            double N = 0;
                            const FString Input = Text.ToString().TrimStartAndEnd();
                            if (Input.IsNumeric() && LexTryParseString(N,*Input) && FMath::IsFinite(N))
                            {
                                if (N != Value(Id) || InvalidInputs.Contains(Id)) Edit(Id,N);
                            }
                            else { InvalidInputs.Add(Id); Error = TEXT("请输入有限数值，或放弃无效修改"); }
                        })
                    ]
                ]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(7,0)
                [ SNew(SBox).WidthOverride(42)[ Label(D.Unit) ] ]
                + SHorizontalBox::Slot().AutoWidth()
                [
                    SNew(SButton).Text(INVTEXT("恢复"))
                    .OnClicked_Lambda([this,Id]{ Edit(Id,0,true); return FReply::Handled(); })
                ]
            ]
        ];
}

double SGHDebugPanel::Value(EGHParam Id) const
{
    if (!Tuning.IsValid()) return GH::Debug::Read(nullptr,Id);
    if (Drag == Id && Latest.IsSet()) return Latest.GetValue();
    for (const auto& Change : Draft)
        if (Change.Id() == Id) return Change.Reset ? Tuning->Baseline(Id) : Change.Value;
    return Tuning->Get(Id);
}

void SGHDebugPanel::Shortcut(int32 Direction)
{
    if (!Direction) return;
    if (Favorites.IsEmpty()) { Error = TEXT("请先收藏一个参数"); return; }
    if (const auto* D = GH::Debug::Find(Favorites[0]))
    {
        Edit(D->Id,FMath::Clamp(Value(D->Id)+Direction*D->Step,D->Min,D->Max));
    }
}

void SGHDebugPanel::EditRelated(EGHParam Id,double N)
{
    if (Id < EGHParam::Count && (InvalidInputs.Contains(Id) || N != Value(Id))) Edit(Id,N);
}

void SGHDebugPanel::Edit(EGHParam Id, double N, bool bReset)
{
    using namespace GH::Debug;
    if (!Component.IsValid() || !Tuning.IsValid() || Id >= P::Count || !Prepared.IsEmpty() || HistoryAction) return;
    const auto& D = Def(Id);
    if (!bFlushing && Drag == Id && !D.Local() && !bReset)
    {
        Latest = N;
        if (!Throttle.IsValid()) Throttle = RegisterActiveTimer(.05f,FWidgetActiveTimerDelegate::CreateSP(this,&SGHDebugPanel::FlushDrag));
        return;
    }
    if (Request) return;
    if (!D.Local() && !Component->CanWrite()) { Error = TEXT("全服参数只读"); return; }
    if (!bReset && (!FMath::IsFinite(N) || N<D.Min || N>D.Max || (D.Integer && FMath::FloorToDouble(N)!=N)))
    {
        InvalidInputs.Add(Id);
        Error=FString::Printf(TEXT("%s 请输入 %s 到 %s 之间的%s"),D.Label,*Number(D.Min),*Number(D.Max),
            D.Integer ? TEXT("整数") : TEXT("数值"));
        return;
    }
    if (bReset && Tuning->SavedDefault(Id) != Tuning->Baseline(Id))
    {
        N = Tuning->SavedDefault(Id);
        bReset = false;
    }
    InvalidInputs.Remove(Id);
    if (!Draft.IsEmpty())
    {
        const auto& First = Def(Draft[0].Id());
        if (FCString::Strcmp(First.Domain,D.Domain) || FCString::Strcmp(First.Policy,D.Policy))
        {
            Error = FString::Printf(TEXT("请先修正或放弃 %s 的无效修改"),First.Domain);
            return;
        }
    }
    else Base = Tuning->Revision(Id);
    Draft.RemoveAll([Id](const auto& Change){ return Change.Id()==Id; });
    Draft.Emplace(Id,N,bReset);
    Error.Reset();
    Report.Reset();
    if (!InvalidInputs.IsEmpty())
    {
        Error=TEXT("组中仍有无效输入，请更正或放弃无效修改");
        RefreshPreview();
        return;
    }
    Apply();
}

void SGHDebugPanel::SaveConfig()
{
    if (!Component.IsValid() || !Tuning.IsValid()) return;
    if (!Component->CanWrite()) { bSavePending = false; Error = TEXT("仅授权客户端可保存配置"); return; }
    // 文本框失焦时可能刚发出修改。保留本次点击，收到最后一笔回执再落盘。
    bSavePending = Request || Latest.IsSet();
    if (bSavePending) { Message = TEXT("等待专服确认后保存配置"); return; }
    if (!Draft.IsEmpty() || !InvalidInputs.IsEmpty())
    {
        if (Error.IsEmpty()) Error = TEXT("还有未生效的修改，请先修正");
        return;
    }
    const bool bHasChanges = GH::Debug::Definitions().ContainsByPredicate([this](const auto& D)
    {
        return GH::Debug::Persistent(D.Id) && Tuning->Get(D.Id) != Tuning->SavedDefault(D.Id);
    });
    Error = Component->SaveDefaults();
    if (Error.IsEmpty()) Message = bHasChanges
        ? TEXT("项目设置已保存至 Config/DefaultTuning.ini。新世界参数下次开服生效。业务 CSV 调参仅本局有效。")
        : TEXT("没有需要保存的项目设置。业务 CSV 调参仅本局有效。");
}

void SGHDebugPanel::Discard()
{
    Draft.Reset();
    InvalidInputs.Reset();
    Prepared.Reset();
    Preview.Reset();
    Report.Reset();
    HistoryAction = 0;
    bAutoCommit = false;
    Request = 0;
    Base = -1;
    Error.Reset();
}

void SGHDebugPanel::Apply()
{
    if (Draft.IsEmpty() || !InvalidInputs.IsEmpty() || Request || !Component.IsValid() || !Tuning.IsValid()) return;
    if (!Prepared.IsEmpty() && !GH::Debug::Presets::Validate(Prepared,*Tuning.Get(),Component->CanWrite(),Error))
    {
        RefreshPreview();
        return;
    }
    bAutoCommit = !Prepared.IsEmpty();
    Submit();
}

void SGHDebugPanel::Submit()
{
    Error.Reset();
    Before = {};
    Before.Base = Base;
    for (const auto& C : Draft)
        Before.Changes.Emplace(C.Id(),Tuning->Get(C.Id()),!Tuning->HasOverride(C.Id()));
    Request = Component->Submit(Draft,Base);
    if (!Request) { bSavePending = false; Error = TEXT("提交失败，请检查连接与权限"); return; }
    Message = FString::Printf(TEXT("等待回执  #%d"),Request);
    // 本机提交在 Submit 返回前广播，拿到编号之后只认匹配的结果。
    if (Component->Last().Request == Request) Received(Component->Last());
}

void SGHDebugPanel::Received(const FGHDebugReply& Reply)
{
    if (!Request || Request != Reply.Request || !Component.IsValid() || Component->SessionId() != Reply.Session) return;
    Request = 0;
    if (Reply.Ok())
    {
        if (Reply.Status==TEXT("Applied")) Remember(Reply);
        const auto& Item = GH::Debug::Def(Draft[0].Id());
        const auto* State = !GH::Debug::Persistent(Item.Id) ? TEXT("仅本局有效") :
            Tuning->Get(Item.Id) != Tuning->SavedDefault(Item.Id) ? TEXT("已修改，尚未保存") : TEXT("已恢复默认值");
        Message = FString::Printf(TEXT("%s  ·  %s  ·  %s    v%d"), Item.Label, State,
            *GH::Debug::ScopeAndTiming(Item,*Tuning.Get()), Reply.Revision);
        if (bAutoCommit)
        {
            Report += Message + TEXT("\n");
            Prepared.RemoveAt(0);
            for (auto& Group : Prepared)
                if (!FCString::Strcmp(GH::Debug::Def(Group.Changes[0].Id()).Domain,Item.Domain)) Group.Base = Reply.Revision;
            if (!Prepared.IsEmpty()) { SelectGroup(); Apply(); return; }
        }
        const FString Summary = MoveTemp(Report);
        Discard();
        Report = Summary;
        if (bSavePending && !Latest.IsSet()) SaveConfig();
    }
    else
    {
        Error = Reply.Status + TEXT("    ") + Reply.Detail;
        bSavePending = false;
        RefreshPreview();
    }
}
