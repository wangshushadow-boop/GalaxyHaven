#pragma once

#include "Settings/GHPlayerSettings.h"
#include "Widgets/SCompoundWidget.h"

class SBox;
class SScrollBox;
class SGHSettingsMenu final : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SGHSettingsMenu) {}
        SLATE_ARGUMENT(FString, PlanetId)
        SLATE_EVENT(FOnClicked, OnResume)
    SLATE_END_ARGS()
    void Construct(const FArguments& Args, UGHPlayerSettings* InSettings);
    FReply Open();
    bool Active() const { return GetVisibility()!=EVisibility::Collapsed; }
    bool SupportsKeyboardFocus() const override { return true; }
    FReply OnPreviewKeyDown(const FGeometry&, const FKeyEvent& Event) override;
    FReply OnKeyDown(const FGeometry&, const FKeyEvent&) override { return FReply::Handled(); }
    FReply OnKeyUp(const FGeometry&, const FKeyEvent& Event) override;
    FReply OnPreviewMouseButtonDown(const FGeometry&, const FPointerEvent& Event) override;
    FReply OnMouseButtonDown(const FGeometry&, const FPointerEvent&) override { return FReply::Handled(); }
    FReply OnMouseButtonUp(const FGeometry&, const FPointerEvent&) override { return FReply::Handled(); }
    FReply OnMouseWheel(const FGeometry&, const FPointerEvent& Event) override;
private:
    UGHPlayerSettings* Settings = nullptr;
    FText WorldTitle;
    TSharedPtr<SBox> Body;
    FOnClicked Resume;
    GH::Options::EPage Page=GH::Options::EPage::Game;
    bool bEditing=false, bSliding=false;
    TWeakPtr<SScrollBox> KeyList;
    int32 Listening=INDEX_NONE;
    TFunction<void()> ReplaceBinding;
    FText Notice;
    FText Tr(const TCHAR* CN, const TCHAR* EN) const;
    FReply Close();
    void Listen(int32 Slot);
    FReply Record(const FInputChord& Chord);
    FReply Restore(int32 Index);
    void ResetPageInput();
    FReply ShowPage(GH::Options::EPage Index);
    TSharedRef<SWidget> Option(const GH::Options::FOption& Row);
    TSharedRef<SWidget> BindingRow(int32 Index);
    TSharedRef<SWidget> Footer();
};
