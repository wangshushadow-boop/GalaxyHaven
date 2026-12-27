#include "Settings/SGHSettingsMenu.h"
#include "Galaxy/GHChartStyle.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSlider.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace GH::Options
{
    using namespace GH::ChartStyle;
    static TSharedRef<STextBlock> Caption(FText Text,int32 Size=12,FLinearColor Color=Light)
    {
        return SNew(STextBlock).Text(Text).Font(FCoreStyle::GetDefaultFontStyle("Bold",Size)).ColorAndOpacity(Color);
    }

    static TSharedRef<SButton> ActionButton(FName Tag,FText Text,TFunction<FReply()> Click,bool bAccent=false)
    {
        return SNew(SButton).Tag(Tag).ButtonStyle(Button()).IsFocusable(false).HAlign(HAlign_Center)
            .VAlign(VAlign_Center).ContentPadding(FMargin(13,7)).Cursor(EMouseCursor::Hand)
            .ButtonColorAndOpacity(bAccent ? Cyan : FLinearColor(.035f,.09f,.14f))
            .ForegroundColor(bAccent ? Ink : Light).TextStyle(Action()).Text(Text)
            .OnClicked_Lambda([Click=MoveTemp(Click)]{return Click();});
    }
}

FText SGHSettingsMenu::Tr(const TCHAR* CN,const TCHAR* EN) const
{
    return FText::FromString(Settings->English() ? EN : CN);
}

void SGHSettingsMenu::Construct(const FArguments& Args,UGHPlayerSettings* InSettings)
{
    using namespace GH::ChartStyle;
    Settings=InSettings;
    WorldTitle=FText::FromString(TEXT("GALAXY HAVEN   /   ") + Args._PlanetId);
    Resume=Args._OnResume;
    SetVisibility(EVisibility::Collapsed);
    SetCursor(EMouseCursor::Default);
    ChildSlot
    [
        SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
        .BorderBackgroundColor(Ink.CopyWithNewOpacity(.72f)).Padding(18)
        [
            SNew(SScaleBox).Stretch(EStretch::ScaleToFit).StretchDirection(EStretchDirection::DownOnly)
            .HAlign(HAlign_Center).VAlign(VAlign_Center)
            [SAssignNew(Body,SBox)]
        ]
    ];
}

void SGHSettingsMenu::Open()
{
    using namespace GH::ChartStyle;
    using namespace GH::Options;
    Listening=Replacing=INDEX_NONE;
    Notice=FText::GetEmpty();
    bEditing=false;
    SetVisibility(EVisibility::Visible);
    Body->SetContent(SNew(SBox).WidthOverride(360)
        [
            SNew(SBorder).BorderImage(Frame()).Padding(28)
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight()[Caption(WorldTitle,10,Cyan)]
                + SVerticalBox::Slot().AutoHeight().Padding(0,8,0,2)[Caption(Tr(TEXT("游戏菜单"),TEXT("Game menu")),24)]
                + SVerticalBox::Slot().AutoHeight().Padding(0,0,0,26)
                [Caption(Tr(TEXT("联机世界仍在运行"),TEXT("The online world is still running")),11,Muted)]
                + SVerticalBox::Slot().AutoHeight().Padding(0,4)
                [ActionButton("Resume",Tr(TEXT("继续游戏"),TEXT("Resume")),[this]{return Close();},true)]
                + SVerticalBox::Slot().AutoHeight().Padding(0,4)
                [ActionButton("Settings",Tr(TEXT("设置"),TEXT("Settings")),[this]{ ShowPage(Page); return FReply::Handled(); })]
            ]
        ]);
}

FReply SGHSettingsMenu::Close()
{
    Settings->Flush();
    SetVisibility(EVisibility::Collapsed);
    return Resume.Execute();
}

void SGHSettingsMenu::ShowPage(GH::Options::EPage Index)
{
    using namespace GH::ChartStyle;
    using namespace GH::Options;
    bEditing=true;
    Listening=Replacing=INDEX_NONE;
    Notice=FText::GetEmpty();
    Page=Index;
    const FText Names[]={
        Tr(TEXT("游戏设置"),TEXT("Gameplay")),Tr(TEXT("操作设置"),TEXT("Controls")),
        Tr(TEXT("按键绑定"),TEXT("Key bindings")),Tr(TEXT("建造设置"),TEXT("Building")),
        Tr(TEXT("界面设置"),TEXT("Interface"))};
    const auto Tabs=SNew(SVerticalBox);
    for (int32 I=0; I<int32(EPage::Count); ++I)
        Tabs->AddSlot().AutoHeight().Padding(0,3)
        [ActionButton(FName(*FString::Printf(TEXT("SettingsPage%d"),I)),Names[I],
            [this,I]{ShowPage(EPage(I)); return FReply::Handled();},EPage(I)==Page)];

    const auto Rows=SNew(SScrollBox);
    if (Page==EPage::Keys)
    {
        for (int32 I=0; I<Actions().Num(); ++I)
            Rows->AddSlot().Padding(0,2,6,2)[BindingRow(I)];
    }
    else for (const auto& Row : Registry())
        if (Row.Page==Page) Rows->AddSlot().Padding(0,2,6,2)[Option(Row)];
    FText Help=Tr(TEXT("更改即时生效，恢复默认后跟随项目配置。"),TEXT("Changes apply immediately. Reset to follow project defaults."));
    if (Page==EPage::Keys) Help=Tr(TEXT("主键  /  备用键     点击录入组合键，退格清除，Esc 取消。"),TEXT("Primary / secondary     Click to bind. Backspace clears. Esc cancels."));
    if (Page==EPage::Build) Help=Tr(TEXT("单件和组合每次旋转 90°，沿接面每格 20 厘米。可在按键页绑定重置错位。"),TEXT("Parts and sets turn 90° and move in 20 cm steps. Bind Reset offset in Key bindings."));
    if (Page==EPage::HUD) Help=Tr(TEXT("拖动标题栏移动背包和建造窗口，拖动右下角等比缩放。松开后自动保存。"),TEXT("Drag the title bar to move a backpack or building window. Drag its lower-right corner to resize. Release to save."));
    Body->SetContent(SNew(SBox).WidthOverride(920).HeightOverride(604)
        [
            SNew(SBorder).BorderImage(Frame()).Padding(22,17)
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight()
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().FillWidth(1)[Caption(Tr(TEXT("玩家设置"),TEXT("Player settings")),21)]
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Caption(WorldTitle,10,Cyan)]
                ]
                + SVerticalBox::Slot().FillHeight(1).Padding(0,18,0,12)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().Padding(0,0,22,0)[SNew(SBox).WidthOverride(158)[Tabs]]
                    + SHorizontalBox::Slot().FillWidth(1)
                    [
                        SNew(SVerticalBox)
                        + SVerticalBox::Slot().AutoHeight()[Caption(Names[int32(Page)],15,Cyan)]
                        + SVerticalBox::Slot().AutoHeight().Padding(0,4,0,10)[Caption(Help,11,Muted)]
                        + SVerticalBox::Slot().FillHeight(1)[Rows]
                    ]
                ]
                + SVerticalBox::Slot().AutoHeight()[Footer()]
            ]
        ]);
}

TSharedRef<SWidget> SGHSettingsMenu::Option(const GH::Options::FOption& D)
{
    using namespace GH::ChartStyle;
    using namespace GH::Options;
    const FName ItemTag(D.Key);
    const auto Id=D.Id;
    TSharedPtr<SWidget> Editor;
    if (D.Toggle())
    {
        Editor=SNew(SButton).Tag(ItemTag).IsFocusable(false).ButtonStyle(Button()).TextStyle(Action())
            .ContentPadding(FMargin(24,6)).HAlign(HAlign_Center)
            .ButtonColorAndOpacity_Lambda([this,Id]{return Settings->On(Id) ? Cyan : FLinearColor(.08f,.15f,.19f);})
            .ForegroundColor_Lambda([this,Id]{return FSlateColor(Settings->On(Id) ? Ink : Light);})
            .Text_Lambda([this,Id]{return Settings->On(Id) ? Tr(TEXT("开启"),TEXT("On")) : Tr(TEXT("关闭"),TEXT("Off"));})
            .OnClicked_Lambda([this,Id]{Settings->Set(Id,!Settings->On(Id));return FReply::Handled();});
    }
    else if (D.Choices)
    {
        TArray<FString> Choices;
        FString(Settings->English() ? D.EnglishChoices : D.Choices).ParseIntoArray(Choices,TEXT("|"));
        if (Id==EId::Tint)
        {
            const auto Colors=SNew(SHorizontalBox);
            for (int32 I=0; I<Choices.Num(); ++I)
                Colors->AddSlot().AutoWidth().Padding(3,0)
                [SNew(SButton).Tag(FName(*FString::Printf(TEXT("Tint%d"),I))).IsFocusable(false)
                    .ButtonStyle(Button()).ButtonColorAndOpacity(Swatch(I)).ToolTipText(FText::FromString(Choices[I]))
                    .OnClicked_Lambda([this,I]{Settings->Set(EId::Tint,I);return FReply::Handled();})
                    [SNew(SBox).WidthOverride(28).HeightOverride(26).HAlign(HAlign_Center).VAlign(VAlign_Center)
                        [SNew(STextBlock).ColorAndOpacity(Ink).Text_Lambda([this,I]{
                            return Settings->Get(EId::Tint)==I ? INVTEXT("●") : FText::GetEmpty();})]]];
            Editor=Colors;
        }
        else
        {
            const auto List=SNew(SVerticalBox);
            for (int32 I=0; I<Choices.Num(); ++I)
                List->AddSlot().AutoHeight()[ActionButton(FName(*FString::Printf(TEXT("%s%d"),D.Key,I)),FText::FromString(Choices[I]),
                    [this,Id,I]{
                        FSlateApplication::Get().DismissAllMenus();
                        Settings->Set(Id,I);
                        if (Id==EId::Language) ShowPage(Page);
                        return FReply::Handled().SetUserFocus(SharedThis(this));
                    })];
            Editor=SNew(SBox).WidthOverride(204)[SNew(SComboButton).Tag(ItemTag)
                .ButtonStyle(Button()).ButtonColorAndOpacity(FLinearColor(.04f,.13f,.18f)).ForegroundColor(Light)
                .ContentPadding(FMargin(12,6)).MenuContent()[List]
                .ButtonContent()[SNew(STextBlock).ColorAndOpacity(Light).Text_Lambda([this,Id,Choices]{
                    return FText::FromString(Choices[int32(Settings->Get(Id))]);})]];
        }
    }
    else
    {
        Editor=SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
            [SNew(SBox).WidthOverride(244)
                [SNew(SSlider).Tag(ItemTag).MinValue(D.Min).MaxValue(D.Max).StepSize(D.Step).SliderHandleColor(Cyan)
                    .Value_Lambda([this,Id]{return float(Settings->Get(Id));})
                    .OnMouseCaptureBegin_Lambda([this]{bSliding=true;})
                    .OnMouseCaptureEnd_Lambda([this]{bSliding=false;Settings->Flush();})
                    .OnValueChanged_Lambda([this,D](float Value){
                        const double N=D.Min+FMath::RoundToDouble((Value-D.Min)/D.Step)*D.Step;
                        Settings->Set(D.Id,FMath::Clamp(N,D.Min,D.Max),!bSliding);
                    })]]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
            [SNew(SBox).WidthOverride(68).HAlign(HAlign_Right)
                [SNew(STextBlock).ColorAndOpacity(Cyan).Text_Lambda([this,D]{
                    return FText::FromString(FString::SanitizeFloat(Settings->Get(D.Id),D.Step<1 ? 2 : 0));})]];
    }
    return SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
        .BorderBackgroundColor(FLinearColor(.012f,.036f,.061f)).Padding(12,8)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
            [Caption(Tr(D.Label,D.English))]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Editor.ToSharedRef()]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(12,0,0,0)
            [ActionButton(FName(*FString::Printf(TEXT("Reset%s"),D.Key)),Tr(TEXT("恢复"),TEXT("Reset")),[this,Id]{
                Settings->Reset(Id);
                if (Id==EId::Language) ShowPage(Page);
                return FReply::Handled();})]
        ];
}

TSharedRef<SWidget> SGHSettingsMenu::BindingRow(int32 Index)
{
    using namespace GH::ChartStyle;
    using namespace GH::Options;
    const auto& D=Actions()[Index];
    auto Box=SNew(SHorizontalBox)
        + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[Caption(Tr(D.Label,D.English))];
    for (int32 Slot : {2*Index,2*Index+1})
    {
        Box->AddSlot().AutoWidth().Padding(4,0)
        [SNew(SBox).WidthOverride(153)
            [SNew(SButton).Tag(FName(*FString::Printf(TEXT("Bind%d"),Slot)))
                .ButtonStyle(Button()).HAlign(HAlign_Center).IsFocusable(false)
                .ButtonColorAndOpacity_Lambda([this,Slot]{return Listening==Slot ? Cyan : FLinearColor(.05f,.1f,.15f);})
                .OnClicked_Lambda([this,Slot]{
                    Listening=Slot;
                    Replacing=INDEX_NONE;
                    Notice=Tr(TEXT("请按下键盘或鼠标按键"),TEXT("Press a key or mouse button"));
                    return FReply::Handled().SetUserFocus(SharedThis(this));
                })
                [SNew(SScaleBox).Stretch(EStretch::ScaleToFit).StretchDirection(EStretchDirection::DownOnly)
                    [SNew(STextBlock).ColorAndOpacity_Lambda([this,Slot]{return FSlateColor(Listening==Slot ? Ink : Light);})
                        .Text_Lambda([this,Slot]{
                            if (Listening==Slot) return Tr(TEXT("录入中…"),TEXT("Listening…"));
                            const auto& C=Settings->Binding(Slot);
                            return C.Key.IsValid() ? C.GetInputText(false) : Tr(TEXT("未绑定"),TEXT("Unbound"));
                        })]]]];
    }
    Box->AddSlot().AutoWidth().Padding(8,0,0,0)
    [ActionButton("RestoreBinding",Tr(TEXT("恢复"),TEXT("Reset")),[this,Index]{
        Settings->ResetAction(Index); Replacing=INDEX_NONE; Notice=FText::GetEmpty(); return FReply::Handled();})];
    return SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
        .BorderBackgroundColor(FLinearColor(.012f,.036f,.061f)).Padding(12,8)[Box];
}

TSharedRef<SWidget> SGHSettingsMenu::Footer()
{
    using namespace GH::ChartStyle;
    using namespace GH::Options;
    return SNew(SHorizontalBox)
        + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
        [SNew(STextBlock).ColorAndOpacity_Lambda([this]{return FSlateColor(Settings->Failed() || Replacing>=0 ? Gold : Muted);})
            .AutoWrapText(true).Text_Lambda([this]{
                if (Settings->Failed()) return Tr(TEXT("无法写入个人配置，请检查文件权限"),TEXT("Cannot save. Check file permissions."));
                if (!Notice.IsEmpty()) return Notice;
                if (bSliding) return Tr(TEXT("松开后自动保存"),TEXT("Release to save"));
                return Tr(TEXT("已自动保存   ·   仅影响当前玩家"),TEXT("Auto-saved for this player"));
            })]
        + SHorizontalBox::Slot().AutoWidth()
        [SNew(SHorizontalBox).Visibility_Lambda([this]{return Replacing>=0 ? EVisibility::Visible : EVisibility::Collapsed;})
            + SHorizontalBox::Slot().AutoWidth().Padding(4,0)
            [ActionButton("ReplaceBinding",Tr(TEXT("替换"),TEXT("Replace")),[this]{
                Settings->Bind(Replacing,Candidate,true);
                Replacing=INDEX_NONE; Notice=FText::GetEmpty(); return FReply::Handled();},true)]
            + SHorizontalBox::Slot().AutoWidth().Padding(4,0)
            [ActionButton("CancelBinding",Tr(TEXT("取消"),TEXT("Cancel")),[this]{
                Replacing=INDEX_NONE; Notice=FText::GetEmpty(); return FReply::Handled();})]]
        + SHorizontalBox::Slot().AutoWidth()
        [SNew(SBox).Visibility(Page==EPage::HUD ? EVisibility::Visible : EVisibility::Collapsed)
            [ActionButton("ResetWindowLayouts",Tr(TEXT("恢复窗口布局"),TEXT("Reset window layouts")),[this]{
                Settings->ResetWindowLayouts(); return FReply::Handled();})]]
        + SHorizontalBox::Slot().AutoWidth().Padding(10,0)
        [ActionButton("ResetPage",Tr(TEXT("恢复本页默认"),TEXT("Reset page")),[this]{
            Settings->ResetPage(Page); ShowPage(Page); return FReply::Handled();})]
        + SHorizontalBox::Slot().AutoWidth()
        [ActionButton("Done",Tr(TEXT("完成"),TEXT("Done")),[this]{return Close();},true)];
}

FReply SGHSettingsMenu::Record(const FInputChord& Chord)
{
    using namespace GH::Options;
    const int32 Slot=Listening;
    Listening=INDEX_NONE;
    const int32 Other=Settings->Conflict(Chord);
    if (Other!=INDEX_NONE && Other!=Slot)
    {
        Replacing=Slot;
        Candidate=Chord;
        const auto& D=Actions()[Other/2];
        Notice=FText::Format(Tr(TEXT("{0} 已用于「{1}」，是否替换？"),TEXT("{0} belongs to {1}. Replace?")),
            Chord.GetInputText(false),Tr(D.Label,D.English));
    }
    else Notice=Settings->Bind(Slot,Chord) ? FText::GetEmpty() :
        Tr(TEXT("按键被系统或调试工具保留"),TEXT("Reserved key"));
    return FReply::Handled();
}

FReply SGHSettingsMenu::OnPreviewKeyDown(const FGeometry&, const FKeyEvent& Event)
{
    const auto Key=Event.GetKey();
    if (Key==EKeys::Escape)
    {
        if (Event.IsRepeat()) return FReply::Handled();
        if (Listening>=0 || Replacing>=0)
        {
            Listening=Replacing=INDEX_NONE;
            Notice=FText::GetEmpty();
            return FReply::Handled();
        }
        if (!bEditing) return Close();
        Settings->Flush();
        Open();
        return FReply::Handled().SetUserFocus(SharedThis(this));
    }
    if (Listening<0) return FReply::Unhandled();
    if (Event.IsRepeat() || Key.IsModifierKey()) return FReply::Handled();
    if (Key==EKeys::BackSpace) return Record(FInputChord());
    return Record(FInputChord(Key,Event.IsShiftDown(),Event.IsControlDown(),Event.IsAltDown(),Event.IsCommandDown()));
}

FReply SGHSettingsMenu::OnKeyUp(const FGeometry&, const FKeyEvent& Event)
{
    if (Listening>=0 && Event.GetKey().IsModifierKey()) return Record(FInputChord(Event.GetKey()));
    return FReply::Handled();
}

FReply SGHSettingsMenu::OnPreviewMouseButtonDown(const FGeometry&,const FPointerEvent& Event)
{
    if (Listening<0) return FReply::Unhandled();
    return Record(FInputChord(Event.GetEffectingButton(),Event.IsShiftDown(),Event.IsControlDown(),Event.IsAltDown(),Event.IsCommandDown()));
}

FReply SGHSettingsMenu::OnMouseWheel(const FGeometry&,const FPointerEvent& Event)
{
    if (Listening>=0) return Record(FInputChord(Event.GetWheelDelta()>0 ? EKeys::MouseScrollUp : EKeys::MouseScrollDown,
        Event.IsShiftDown(),Event.IsControlDown(),Event.IsAltDown(),Event.IsCommandDown()));
    return FReply::Handled();
}
