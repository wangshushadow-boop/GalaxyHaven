#include "Debug/SGHDebugPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

TSharedRef<SWidget> SGHDebugPanel::HistoryBar()
{
    return SNew(SScrollBox).Orientation(Orient_Horizontal)
        + SScrollBox::Slot()
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().Padding(0,0,12,0).VAlign(VAlign_Center)
            [
                SNew(SCheckBox).IsEnabled_Lambda([this]{ return !Request && Draft.IsEmpty(); })
                .OnCheckStateChanged_Lambda([this](ECheckBoxState State){ bGroupLocal=State==ECheckBoxState::Checked; })
                .ToolTipText(INVTEXT("勾选后可一起编辑相机或连放输入等同组参数。关闭时本机调整即时生效。"))
                [SNew(STextBlock).Text(INVTEXT("本机分组提交"))]
            ]
            + SHorizontalBox::Slot().AutoWidth()
            [
                SNew(SButton).Text(INVTEXT("撤销")).ToolTipText(INVTEXT("撤销最近一组参数，玩法结果不会倒退"))
                .IsEnabled_Lambda([this]{ return !Request && Draft.IsEmpty() && Past.Num()>0; })
                .OnClicked_Lambda([this]{ Undo(); return FReply::Handled(); })
            ]
            + SHorizontalBox::Slot().AutoWidth().Padding(4,0,14,0)
            [
                SNew(SButton).Text(INVTEXT("重做"))
                .IsEnabled_Lambda([this]{ return !Request && Draft.IsEmpty() && Future.Num()>0; })
                .OnClicked_Lambda([this]{ Undo(true); return FReply::Handled(); })
            ]
            + SHorizontalBox::Slot().AutoWidth()
            [
                SNew(SButton).Text(INVTEXT("恢复筛选项…"))
                .ToolTipText(INVTEXT("列出筛选范围内可写的覆盖，核对后再应用"))
                .OnClicked_Lambda([this]{ ResetGroup(); return FReply::Handled(); })
            ]
            + SHorizontalBox::Slot().AutoWidth().Padding(14,0,4,0)
            [
                SNew(SButton).Text(INVTEXT("记为 A"))
                .OnClicked_Lambda([this]{ SaveSlot(false); return FReply::Handled(); })
            ]
            + SHorizontalBox::Slot().AutoWidth()
            [
                SNew(SButton).Text(INVTEXT("记为 B"))
                .OnClicked_Lambda([this]{ SaveSlot(true); return FReply::Handled(); })
            ]
            + SHorizontalBox::Slot().AutoWidth().Padding(5,0)
            [
                SNew(SButton).Text_Lambda([this]{ return bActiveB ? INVTEXT("B → A") : INVTEXT("A → B"); })
                .IsEnabled_Lambda([this]{ return !Request && Draft.IsEmpty() && !Slots[0].IsEmpty() && !Slots[1].IsEmpty(); })
                .OnClicked_Lambda([this]{ SwitchSlot(); return FReply::Handled(); })
            ]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
            [
                SNew(STextBlock).Text_Lambda([this]{
                    const auto* D = Favorites.IsEmpty() ? nullptr : GH::Debug::Find(Favorites[0]);
                    return D ? FText::FromString(FString::Printf(TEXT("   微调  %s  %.6g %s"),D->Label,Value(D->Id),D->Unit))
                        : INVTEXT("   ★ 收藏首项可用快捷键微调");
                })
            ]
        ];
}

TSharedRef<SWidget> SGHDebugPanel::PresetBar()
{
    return SNew(SHorizontalBox)
        + SHorizontalBox::Slot().FillWidth(1)
        [
            SNew(SEditableTextBox).Text(FText::FromString(PresetName))
            .HintText(INVTEXT("预设名")).ToolTipText(INVTEXT("保存到 Saved/DebugTools/Presets/，输入文件名，不含 .json"))
            .OnTextChanged_Lambda([this](const FText& T)
            {
                SetWatch(false);
                PresetName = T.ToString();
            })
        ]
        + SHorizontalBox::Slot().AutoWidth().Padding(6,0,3,0)
        [ SNew(SButton).Text(INVTEXT("导入预览")).OnClicked_Lambda([this]{ ReadFile(); return FReply::Handled(); }) ]
        + SHorizontalBox::Slot().AutoWidth().Padding(3,0,10,0)
        [ SNew(SButton).Text(INVTEXT("导出当前值")).OnClicked_Lambda([this]{ WriteFile(); return FReply::Handled(); }) ]
        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
        [
            SNew(SCheckBox)
            .IsChecked_Lambda([this]{ return bWatch ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
            .OnCheckStateChanged_Lambda([this](ECheckBoxState C){ SetWatch(C==ECheckBoxState::Checked); })
            [SNew(STextBlock).Text(INVTEXT("监听此文件"))]
        ]
        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10,0)
        [
            SNew(SCheckBox).IsChecked(bApplyLocal ? ECheckBoxState::Checked : ECheckBoxState::Unchecked)
            .OnCheckStateChanged_Lambda([this](ECheckBoxState C){ bApplyLocal=C==ECheckBoxState::Checked; })
            [SNew(STextBlock).Text(INVTEXT("仅本机自动应用"))]
        ];
}

void SGHDebugPanel::BeginDrag(EGHParam Id)
{
    if (Request || Latest.IsSet()) return;
    Drag = Id;
    bMerged = bReleased = false;
}

void SGHDebugPanel::EndDrag()
{
    bReleased = true;
    if (!Throttle.IsValid()) Drag = EGHParam::Count;
}

EActiveTimerReturnType SGHDebugPanel::FlushDrag(double, float)
{
    if (!Tuning.IsValid() || !Component.IsValid()) return EActiveTimerReturnType::Stop;
    const auto Now = FPlatformTime::Seconds();
    if (Latest.IsSet() && !Request && Now-SentAt >= .1)
    {
        const double Next = Latest.GetValue();
        Latest.Reset();
        TGuardValue<bool> Guard(bFlushing,true);
        Edit(Drag,Next);
        if (Error.IsEmpty()) Apply();
        SentAt = Now;
    }
    if (Request || !bReleased || Latest.IsSet()) return EActiveTimerReturnType::Continue;
    Drag = EGHParam::Count;
    Throttle.Reset();
    return EActiveTimerReturnType::Stop;
}

void SGHDebugPanel::Remember(const FGHDebugReply& Reply)
{
    using namespace GH::Debug;
    for (const auto& C : Draft)
    {
        const auto Key = Def(C.Id()).Key;
        Recent.Remove(Key);
        Recent.Insert(Key,0);
    }
    if (Recent.Num()>32) Recent.SetNum(32);
    Before.Base = Reply.Revision;
    // 同一条本地历史链才跟随版本推进。外部写入后的旧记录仍按原基版拒绝。
    for (auto* Stack : {&Past,&Future})
        for (auto& Item : *Stack)
            if (Item.Base==Base && !FCString::Strcmp(Def(Item.Changes[0].Id()).Domain,Def(Draft[0].Id()).Domain))
                Item.Base=Reply.Revision;
    if (HistoryAction)
    {
        auto& From = HistoryAction<0 ? Past : Future;
        auto& To = HistoryAction<0 ? Future : Past;
        From.Pop();
        To.Add(Before);
        return;
    }
    Future.Reset();
    const bool bGesture = Draft.Num()==1 && Drag==Draft[0].Id();
    if (bGesture && bMerged && !Past.IsEmpty() && Past.Last().Base==Reply.Revision &&
        Past.Last().Changes[0].Id()==Drag) return;
    Past.Add(Before);
    if (Past.Num()>100) Past.RemoveAt(0);
    bMerged = bGesture;
}

bool SGHDebugPanel::CanPrepare()
{
    if (!Tuning.IsValid() || !Component.IsValid()) { Error = TEXT("已断开"); return false; }
    if (Request || !Draft.IsEmpty() || !InvalidInputs.IsEmpty() || Latest.IsSet())
    {
        Error = TEXT("请先等待回执、应用或放弃当前草稿");
        return false;
    }
    Error.Reset();
    return true;
}

void SGHDebugPanel::Undo(bool bRedo)
{
    if (!CanPrepare()) return;
    const auto& Stack = bRedo ? Future : Past;
    if (Stack.IsEmpty()) return;
    Report.Reset();
    Before = Stack.Last();
    Draft = Before.Changes;
    Base = Before.Base;
    HistoryAction = bRedo ? 1 : -1;
    if (!GH::Debug::Presets::Validate({Before},*Tuning.Get(),Component->CanWrite(),Error))
    {
        RefreshPreview();
        return;
    }
    Apply();
}

void SGHDebugPanel::RefreshPreview()
{
    using namespace GH::Debug::Presets;
    if (!Prepared.IsEmpty()) Preview=Describe(Prepared,*Tuning.Get());
    else if (!Draft.IsEmpty())
    {
        FGHDebugBatch Group;
        Group.Base=Base;
        Group.Changes=Draft;
        Preview=Describe({Group},*Tuning.Get());
    }
}

void SGHDebugPanel::SelectGroup()
{
    Draft = Prepared[0].Changes;
    Base = Prepared[0].Base;
    RefreshPreview();
}

void SGHDebugPanel::ResetGroup()
{
    using namespace GH::Debug;
    if (!CanPrepare()) return;
    Report.Reset();
    for (const auto& D : Definitions())
    {
        if (!Tuning->HasOverride(D.Id) || (!D.Local() && !Component->CanWrite())) continue;
        if (!Matches(D)) continue;
        auto* Group = Prepared.FindByPredicate([&](const FGHDebugBatch& Item)
        { return Presets::SameGroup(Item.Changes[0].Id(),D.Id); });
        if (!Group)
        {
            Group = &Prepared.AddDefaulted_GetRef();
            Group->Base = Tuning->Revision(D.Id);
        }
        Group->Changes.Emplace(D.Id,0,true);
    }
    if (Prepared.IsEmpty()) { Message=TEXT("当前筛选下没有可恢复的覆盖"); return; }
    SelectGroup();
    Message=TEXT("确认需要移除的覆盖后点击应用。已经发生的战斗、交易与建筑变化不会回退。");
}

FString SGHDebugPanel::Export(const FString& Name) const
{
    if (!Tuning.IsValid() || !Component.IsValid()) return {};
    return GH::Debug::Presets::Encode(*Tuning.Get(),Component->CanWrite(),Name);
}

bool SGHDebugPanel::Import(const FString& Json)
{
    if (!CanPrepare()) return false;
    if (!GH::Debug::Presets::Decode(Json,*Tuning.Get(),Component->CanWrite(),Prepared,Error)) return false;
    Report.Reset();
    for (auto& Group : Prepared)
        Group.Changes.RemoveAll([this](const FGHDebugChange& C){ return C.Value == Tuning->Get(C.Id()); });
    Prepared.RemoveAll([](const FGHDebugBatch& Item){ return Item.Changes.IsEmpty(); });
    if (Prepared.IsEmpty()) { Message=TEXT("预设与当前生效值一致"); return true; }
    SelectGroup();
    Message=FString::Printf(TEXT("已预检 %d 组，确认差异后点应用。每组分别提交和撤销。"),Prepared.Num());
    return true;
}

void SGHDebugPanel::SaveSlot(bool bB)
{
    if (!CanPrepare()) return;
    Slots[bB] = Export(bB ? TEXT("B") : TEXT("A"));
    bActiveB = bB;
    Message = bB ? TEXT("已记为 B") : TEXT("已记为 A");
}

void SGHDebugPanel::SwitchSlot()
{
    if (Slots[0].IsEmpty() || Slots[1].IsEmpty()) { Error=TEXT("请先分别记录 A、B 两套参数"); return; }
    if (!Import(Slots[!bActiveB])) return;
    bActiveB=!bActiveB;
    if (Prepared.ContainsByPredicate([](const FGHDebugBatch& Group)
        { return GH::Debug::Presets::NeedsReview(Group.Changes[0].Id()); }))
    {
        Message=TEXT("方案含重算或新世界参数，请核对差异后手动应用");
        return;
    }
    Apply();
}

void SGHDebugPanel::WriteFile()
{
    if (!CanPrepare()) return;
    if (PresetFile.Save(PresetName,Export(PresetName),Error))
        Message=TEXT("已导出至 ")+GH::Debug::Presets::FFile::Path(PresetName);
}

void SGHDebugPanel::ReadFile()
{
    if (!CanPrepare()) return;
    FString Text;
    if (PresetFile.Read(PresetName,Text,Error)) Import(Text);
}

void SGHDebugPanel::SetWatch(bool bEnable)
{
    if (auto Handle=Watcher.Pin()) UnRegisterActiveTimer(Handle.ToSharedRef());
    Watcher.Reset();
    bWatch = bEnable && !GH::Debug::Presets::FFile::Path(PresetName).IsEmpty();
    if (bWatch) Watcher=RegisterActiveTimer(.35f,FWidgetActiveTimerDelegate::CreateSP(this,&SGHDebugPanel::Poll));
}

EActiveTimerReturnType SGHDebugPanel::Poll(double, float)
{
    if (!bWatch || !Component.IsValid()) return EActiveTimerReturnType::Stop;
    if (Request || !Draft.IsEmpty() || !InvalidInputs.IsEmpty() || Latest.IsSet()) return EActiveTimerReturnType::Continue;
    FString Text;
    if (PresetFile.Poll(PresetName,Text,Error) && Import(Text) && bApplyLocal && !Prepared.IsEmpty() &&
        !Prepared.ContainsByPredicate([](const FGHDebugBatch& Group)
        { return !GH::Debug::Def(Group.Changes[0].Id()).Local(); })) Apply();
    return EActiveTimerReturnType::Continue;
}
