#pragma once

#include "Debug/Presets/GHDebugPresets.h"
#include "Widgets/SCompoundWidget.h"

class SVerticalBox;
class SBox;
class SGHDebugInspect;
struct FGHDebugKeys;
class FConfigFile;

// 面板只拥有草稿和编辑历史。回执和复制都以世界快照的版本为准。
class SGHDebugPanel final : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SGHDebugPanel) {}
    SLATE_END_ARGS()

    void Construct(const FArguments&, UGHDebugComponent* Service, const FString& InstanceName,
        const FConfigFile& Layout, TSharedRef<FGHDebugKeys> Bindings);
    bool SupportsKeyboardFocus() const override { return true; }
    void SaveLayout(FConfigFile& Layout) const;
    void Disconnect();
    void Shortcut(int32 Direction);
    void Edit(EGHParam Id, double Value, bool bReset = false);
    void EditRelated(EGHParam Id, double Number);
    void Apply();
    FString Feedback() const { return Error.IsEmpty() ? Message : Error; }
    bool Import(const FString& Json);
    FString Export(const FString& Name) const;
    void Undo(bool bRedo = false);
    void SaveSlot(bool bB);
    void SwitchSlot();
    void BeginDrag(EGHParam Id);
    void EndDrag();
    int32 HistorySize() const { return Past.Num(); }
    void SelectPage(int32 Index);
    TSharedPtr<SGHDebugInspect> GetInspector() const { return Inspector; }

private:
    TWeakObjectPtr<UGHDebugComponent> Component;
    TWeakObjectPtr<UGHDebugTuning> Tuning;
    FString Instance, Search, Category, Message, Error;
    TArray<FString> Favorites;
    TArray<FGHDebugChange> Draft;
    TSet<EGHParam> InvalidInputs;
    int32 Base = -1;
    int32 Request = 0;
    bool bChangedOnly = false;
    TSharedPtr<SVerticalBox> Rows;
    TSharedPtr<SBox> Body;
    TSharedPtr<SWidget> Parameters;
    TSharedPtr<SGHDebugInspect> Inspector;
    TSharedPtr<FGHDebugKeys> Keys;
    FString KeyMessage;
    bool bGroupLocal = false;
    bool bLinkedDraft = false;
    int32 Page = 0;
    TArray<FString> Recent;
    FString PresetName, Preview, Report;
    FString Slots[2];
    bool bActiveB = false;
    bool bWatch = false;
    bool bApplyLocal = false;
    bool bAutoCommit = false;
    int32 HistoryAction = 0;
    FGHDebugBatch Before;
    GH::Debug::Presets::FGroups Past, Future, Prepared;
    GH::Debug::Presets::FFile PresetFile;
    EGHParam Drag = EGHParam::Count;
    bool bMerged = false;
    bool bReleased = false;
    bool bFlushing = false;
    TOptional<double> Latest;
    double SentAt = 0;
    TWeakPtr<FActiveTimerHandle> Throttle;
    TWeakPtr<FActiveTimerHandle> Watcher;

    void RefreshRows();
    bool Matches(const GH::Debug::FDef& Item) const;
    TSharedRef<SWidget> PresetBar();
    TSharedRef<SWidget> HistoryBar();
    TSharedRef<SWidget> ShortcutBar();
    void SetWatch(bool bEnable);
    EActiveTimerReturnType Poll(double, float);
    EActiveTimerReturnType FlushDrag(double, float);
    void ResetGroup();
    void Remember(const FGHDebugReply& Reply);
    bool CanPrepare();
    void RefreshPreview();
    void SelectGroup();
    void Submit();
    void WriteFile();
    void ReadFile();
    TSharedRef<SWidget> MakeRow(EGHParam Id);
    double Value(EGHParam Id) const;
    FText Status() const;
    void Discard();
    void Received(const FGHDebugReply& Reply);
};
