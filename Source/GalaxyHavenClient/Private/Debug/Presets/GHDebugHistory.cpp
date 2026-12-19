#include "Debug/SGHDebugPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

TSharedRef<SWidget> SGHDebugPanel::HistoryBar()
{
    return SNew(SScrollBox).Orientation(Orient_Horizontal)
        + SScrollBox::Slot()
        [
            SNew(SHorizontalBox)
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
                SNew(SButton).Text(INVTEXT("恢复筛选项"))
                .ToolTipText(INVTEXT("将筛选范围内可写的参数恢复为默认值"))
                .OnClicked_Lambda([this]{ ResetGroup(); return FReply::Handled(); })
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

void SGHDebugPanel::BeginDrag(EGHParam Id)
{
    if (Request || Latest.IsSet()) return;
    Drag = Id;
    bMerged = bReleased = false;
}

void SGHDebugPanel::EndDrag()
{
    bReleased = true;
    if (auto Timer = Throttle.Pin())
    {
        if (FlushDrag(0,0) == EActiveTimerReturnType::Stop) UnRegisterActiveTimer(Timer.ToSharedRef());
    }
    else Drag = EGHParam::Count;
}

EActiveTimerReturnType SGHDebugPanel::FlushDrag(double, float)
{
    if (!Tuning.IsValid() || !Component.IsValid()) return EActiveTimerReturnType::Stop;
    const auto Now = FPlatformTime::Seconds();
    if (Latest.IsSet() && !Request && (bReleased || Now-SentAt >= .1))
    {
        const double Next = Latest.GetValue();
        Latest.Reset();
        TGuardValue<bool> Guard(bFlushing,true);
        Edit(Drag,Next);
        if (!Error.IsEmpty()) bSavePending = false;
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
        Error = TEXT("请等待回执或修正无效修改");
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
        if (Tuning->Get(D.Id) == Tuning->SavedDefault(D.Id) || (!D.Local() && !Component->CanWrite())) continue;
        if (!Matches(D)) continue;
        auto* Group = Prepared.FindByPredicate([&](const FGHDebugBatch& Item)
        { return Presets::SameGroup(Item.Changes[0].Id(),D.Id); });
        if (!Group)
        {
            Group = &Prepared.AddDefaulted_GetRef();
            Group->Base = Tuning->Revision(D.Id);
        }
        Group->Changes.Emplace(D.Id,Tuning->SavedDefault(D.Id),Tuning->SavedDefault(D.Id)==Tuning->Baseline(D.Id));
    }
    if (Prepared.IsEmpty()) { Message=TEXT("当前筛选下没有可恢复的覆盖"); return; }
    SelectGroup();
    Apply();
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
    Message=FString::Printf(TEXT("已预检 %d 组。每组分别提交和撤销。"),Prepared.Num());
    return true;
}
