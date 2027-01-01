#include "UI/Debug/Inspect/SGHDebugInspect.h"
#include "UI/GHParse.h"
#include "Debug/Inspect/GHDebugPlacement.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Planet/GHPlanetCharacter.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/STextComboBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

namespace GH::Debug
{
    struct FToolCommand
    {
        const TCHAR* Id;
        const TCHAR* Name;
        const TCHAR* Help;
        double Min=0, Max=0;
        bool bGlobal=false;
    };

    static constexpr FToolCommand CommandList[] = {
        {TEXT("Heal"),TEXT("补满生命"),TEXT("立即恢复当前生命，不能撤销")},
        {TEXT("Stamina"),TEXT("补满体力"),TEXT("立即恢复当前体力，不能撤销")},
        {TEXT("Invincible"),TEXT("无敌"),TEXT("指定本次生命的伤害免疫状态"),0,1},
        {TEXT("InfiniteStamina"),TEXT("无限体力"),TEXT("仅改变此次生命的体力消耗"),0,1},
        {TEXT("Fly"),TEXT("飞行"),TEXT("高处解除飞行可能坠落"),0,1},
        {TEXT("SprintSpeed"),TEXT("个人快跑速度"),TEXT("限本次生命。自定义 1 至 4000 cm/s，跟随全服时清除覆盖"),0,4000},
        {TEXT("Teleport"),TEXT("传送"),TEXT("本人回安全落点，其他玩家移至操作员附近")},
        {TEXT("GiveWood"),TEXT("木材"),TEXT("正数增加、负数扣除，非零整数，受库存容量约束"),-10000,10000},
        {TEXT("GiveMetal"),TEXT("金属"),TEXT("正数增加、负数扣除，非零整数，受库存容量约束"),-10000,10000},
        {TEXT("SpawnBeast"),TEXT("生成训练兽"),TEXT("在目标附近召唤一只训练兽")},
        {TEXT("RefreshBeast"),TEXT("刷新训练兽"),TEXT("只刷新目标营地已倒地的训练兽")},
        {TEXT("Dismantle"),TEXT("拆除构件"),TEXT("输入附近单件编号。不返还材料，不能撤销，不允许连锁脱落"),1,MAX_int32},
        {TEXT("TimeScale"),TEXT("世界时间倍率"),TEXT("全服 0.1 至 3，输入 1 恢复"),.1,3,true},
        {TEXT("Pause"),TEXT("暂停或恢复"),TEXT("全服暂停。原操作员可在此关闭暂停"),0,1,true}
    };
}

void SGHDebugInspect::Construct(const FArguments&, UGHDebugComponent* Service, bool bCommands)
{
    Component=Service;
    bCommandPage=bCommands;
    Select(CastChecked<APlayerController>(Service->GetOwner())->GetPawn<AGHPlanetCharacter>());
    if (bCommands) Service->Receipt.AddSP(this,&SGHDebugInspect::Receipt);
    else
    {
        GH::Debug::PlacementPreview.AddSP(this,&SGHDebugInspect::Placement);
        GH::Animation::OnPose().AddSP(this,&SGHDebugInspect::ObservePose);
        Timer=RegisterActiveTimer(.1f,FWidgetActiveTimerDelegate::CreateSP(this,&SGHDebugInspect::Sample));
    }
    ChildSlot
    [
        SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(8,6)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
            [
                SNew(STextBlock).Text_Lambda([this]{
                    return ValidTarget() ? FText::FromString(TargetLabel) : INVTEXT("角色已失效，请重新选择");
                })
            ]
            + SHorizontalBox::Slot().AutoWidth()
            [
                SNew(SButton).Text(INVTEXT("选择本人")).OnClicked_Lambda([this]{
                    if (Component.IsValid())
                        Select(CastChecked<APlayerController>(Component->GetOwner())->GetPawn<AGHPlanetCharacter>());
                    return FReply::Handled();
                })
            ]
            + SHorizontalBox::Slot().AutoWidth().Padding(6,0)
            [
                SNew(SButton).Text(INVTEXT("下一位可见玩家")).OnClicked_Lambda([this]{ CycleTarget(); return FReply::Handled(); })
            ]
        ]
        + SVerticalBox::Slot().FillHeight(1).Padding(8,0)
        [ bCommands ? Commands() : Metrics() ]
    ];
}

SGHDebugInspect::~SGHDebugInspect()
{
    Stop();
}

void SGHDebugInspect::Stop()
{
    if (auto Handle=Timer.Pin()) UnRegisterActiveTimer(Handle.ToSharedRef());
    Timer.Reset();
    if (Component.IsValid()) Component->Receipt.RemoveAll(this);
    GH::Debug::PlacementPreview.RemoveAll(this);
    GH::Animation::OnPose().RemoveAll(this);
    bHasPose=false;
    ClearDrawing();
    Selected.Reset();
    Component.Reset();
}

void SGHDebugInspect::Select(AGHPlanetCharacter* Character)
{
    Pending={};
    Notice.Reset();
    Selected=Character;
    if (bCommandPage && Character && Component.IsValid()) Component->Inspect(*Character);
    bHasPose=false;
    const auto* State = Character ? Character->GetPlayerState() : nullptr;
    PlayerId=State ? State->GetPlayerId() : -1;
    Life=Character ? Character->Actions().Life() : 0;
    TargetLabel=State ? FString::Printf(TEXT("%s    ·    玩家 %d    ·    生命代次 %d"),
        *State->GetPlayerName(),PlayerId,Life) : FString();
    ViewFlags(0);
    Events.Reset();
    Summary.Reset();
    Details.Reset();
    Activity.Reset();
    Serial=HistoryCount=0;
}

bool SGHDebugInspect::ValidTarget() const
{
    const auto* Pawn=Selected.Get();
    if (!Component.IsValid() || !Pawn || !Pawn->GetPlayerState() ||
        Pawn->GetPlayerState()->GetPlayerId()!=PlayerId || Pawn->Actions().Life()!=Life) return false;
    if (!bCommandPage || !Component->CanWrite()) return true;
    const auto& Actor=Component->Inspected();
    return Actor.Control && Actor.Source.Get()==Pawn && Actor.Life==Life &&
        (!Pawn->IsLocallyControlled() || Actor.Matches(*Pawn));
}

void SGHDebugInspect::CycleTarget()
{
    if (!Component.IsValid()) return;
    AGHPlanetCharacter* First=nullptr;
    AGHPlanetCharacter* Next=nullptr;
    for (auto* Pawn : TActorRange<AGHPlanetCharacter>(Component->GetWorld()))
    {
        const auto* State=Pawn->GetPlayerState();
        if (!State) continue;
        const int32 Id=State->GetPlayerId();
        if (!First || Id<First->GetPlayerState()->GetPlayerId()) First=Pawn;
        if (Id>PlayerId && (!Next || Id<Next->GetPlayerState()->GetPlayerId())) Next=Pawn;
    }
    Select(Next ? Next : First);
}

TSharedRef<SWidget> SGHDebugInspect::Commands()
{
    auto List=SNew(SVerticalBox);
    for (const auto& Cmd : GH::Debug::CommandList)
    {
        const bool bSwitch=Cmd.Min==0 && Cmd.Max==1;
        const bool bSprint=!FCString::Strcmp(Cmd.Id,TEXT("SprintSpeed"));
        const auto Enabled=MakeShared<bool>(false);
        TSharedPtr<SWidget> Choice;
        if (bSwitch)
        {
            Choice=SNew(SCheckBox)
                .OnCheckStateChanged_Lambda([this,Enabled](ECheckBoxState State){
                    *Enabled=State==ECheckBoxState::Checked;
                    Pending={}; Notice.Reset();
                })
                [ SNew(STextBlock).Text_Lambda([Enabled]{ return *Enabled ? INVTEXT("设为开") : INVTEXT("设为关"); }) ];
        }
        else if (bSprint)
        {
            static const TArray<TSharedPtr<FString>> Options{MakeShared<FString>(TEXT("跟随全服")),MakeShared<FString>(TEXT("自定义"))};
            Choice=SNew(STextComboBox).OptionsSource(&Options).InitiallySelectedItem(Options[0])
                .OnSelectionChanged_Lambda([this,Enabled](TSharedPtr<FString> SelectedMode,ESelectInfo::Type){
                    *Enabled=SelectedMode==Options[1];
                    Pending={}; Notice.Reset();
                });
        }
        List->AddSlot().AutoHeight().Padding(0,3)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth()
            [
                SNew(SBox).WidthOverride(145)
                [
                    SNew(SButton).Text(FText::FromString(Cmd.Name)).Tag(FName(Cmd.Id))
                    .IsEnabled_Lambda([this,Cmd]{
                        return !Request && Component.IsValid() && Component->CanWrite() && (Cmd.bGlobal || ValidTarget());
                    })
                    .OnClicked_Lambda([this,Cmd,bSwitch,bSprint,Enabled]
                    {
                        Pending={};
                        double N=bSwitch && *Enabled ? 1. : 0.;
                        const bool bNeedsNumber=Cmd.Min!=Cmd.Max && !bSwitch && (!bSprint || *Enabled);
                        if (bNeedsNumber && (!GH::UI::ParseNumber(Argument, N) ||
                            !FMath::IsFinite(N) || N<Cmd.Min || N>Cmd.Max ||
                            (bSprint ? N<1 :
                                FCString::Strcmp(Cmd.Id,TEXT("TimeScale")) && FMath::FloorToDouble(N)!=N) ||
                            (Cmd.Min<0 && N==0)))
                        {
                            Notice=FString::Printf(TEXT("参数须在 %.3g 至 %.10g 内。%s"),Cmd.Min,Cmd.Max,Cmd.Help);
                            return FReply::Handled();
                        }
                        Pending.Command=Cmd.Id;
                        Pending.Target=Cmd.bGlobal ? -1 : PlayerId;
                        Pending.Actor=Cmd.bGlobal ? FGHActorIntent{} : Component->Inspected();
                        Pending.Argument=N;
                        Notice=FString::Printf(TEXT("确认对 %s 执行「%s」%s？  %s"),
                            Cmd.bGlobal?TEXT("全服"):*TargetLabel,Cmd.Name,
                            Cmd.Min!=Cmd.Max ? *FString::Printf(TEXT("  %.10g"),N) : TEXT(""),Cmd.Help);
                        return FReply::Handled();
                    })
                ]
            ]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8,0,0,0)
            [
                SNew(SBox).IsEnabled_Lambda([this]{ return !Request && Component.IsValid() && Component->CanWrite(); })
                [Choice ? Choice.ToSharedRef() : SNullWidget::NullWidget]
            ]
            + SHorizontalBox::Slot().FillWidth(1).Padding(10,0).VAlign(VAlign_Center)
            [ SNew(STextBlock).AutoWrapText(true).Text(FText::FromString(Cmd.Help)) ]
        ];
    }
    return SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(0,8)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
            [ SNew(STextBlock).Text(INVTEXT("操作参数   ")) ]
            + SHorizontalBox::Slot().AutoWidth()
            [
                SNew(SBox).WidthOverride(110)
                [
                    SNew(SEditableTextBox).Text(FText::FromString(Argument))
                    .OnTextChanged_Lambda([this](const FText& Text){
                        Argument=Text.ToString().TrimStartAndEnd();
                        Pending={};
                        Notice.Reset();
                    })
                ]
            ]
            + SHorizontalBox::Slot().FillWidth(1).Padding(12,0).VAlign(VAlign_Center)
            [ SNew(STextBlock).Text(INVTEXT("指定开关或输入数量、倍率、速度，再点操作名称并确认")) ]
        ]
        + SVerticalBox::Slot().FillHeight(1)
        [ SNew(SScrollBox) + SScrollBox::Slot()[List] ]
        + SVerticalBox::Slot().AutoHeight().Padding(0,10)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
            [
                SNew(STextBlock).AutoWrapText(true).ColorAndOpacity(FLinearColor(1,.64f,.33f))
                .Text_Lambda([this]{ return FText::FromString(Notice); })
            ]
            + SHorizontalBox::Slot().AutoWidth().Padding(4,0)
            [
                SNew(SButton).Text(INVTEXT("取消")).IsEnabled_Lambda([this]{ return !Pending.Command.IsEmpty(); })
                .OnClicked_Lambda([this]{ Pending={}; Notice.Reset(); return FReply::Handled(); })
            ]
            + SHorizontalBox::Slot().AutoWidth()
            [
                SNew(SButton).Text(INVTEXT("确认执行")).IsEnabled_Lambda([this]{
                    return !Pending.Command.IsEmpty() && !Request && Component.IsValid() && Component->CanWrite();
                })
                .OnClicked_Lambda([this]{ Confirm(); return FReply::Handled(); })
            ]
        ];
}

void SGHDebugInspect::Confirm()
{
    if (Pending.Command.IsEmpty() || Request || !Component.IsValid()) return;
    const auto Intent=MoveTemp(Pending);
    Pending={};
    if (Intent.Target!=-1 && !ValidTarget()) { Notice=TEXT("目标已失效，未执行"); return; }
    Request=Component->Command(Intent.Command,Intent.Target,Intent.Actor,Intent.Argument);
    Notice=Request ? FString::Printf(TEXT("已发送 #%d，等待专服裁决"),Request) : TEXT("未获授权或目标失效");
}

void SGHDebugInspect::Receipt(const FGHDebugReply& Reply)
{
    if (!Request || Reply.Request!=Request || !Component.IsValid() || Reply.Session!=Component->SessionId()) return;
    Notice=FString::Printf(TEXT("#%d    %s    %s"),Request,*Reply.Status,*Reply.Detail);
    Request=0;
}
