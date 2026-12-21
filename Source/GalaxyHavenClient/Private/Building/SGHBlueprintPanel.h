#pragma once

#include "Building/GHBlueprintLibrary.h"
#include "Inventory/GHHotbar.h"
#include "Building/GHBlueprintPreview.h"
#include "Widgets/SCompoundWidget.h"

class FGHBlueprintLibraryTest;
class SGHPlanetView;
class SEditableTextBox;
class SScrollBox;
class UGHBlueprintComponent;
class AGHGalaxyGameState;
class AGHPlanetCharacter;
struct FGHInventorySnapshot;

namespace GH::Building
{
    class SBlueprintPanel : public SCompoundWidget
    {
    public:
        SLATE_BEGIN_ARGS(SBlueprintPanel) {}
        SLATE_END_ARGS()
        void Construct(const FArguments&, SGHPlanetView* Owner);
        FReply Open();
        void Close();
        bool Active() const { return Mode != EMode::Closed; }
        bool Aiming() const { return Mode == EMode::Capture || Mode == EMode::Place; }
        void Update();
        FReply Key(const FKeyEvent& Event);
        FReply Press(const FPointerEvent& Mouse);
        FReply Release(const FPointerEvent& Mouse);
        void CancelPress() { bPressed = false; Locked.Reset(); }
        bool Selecting() const { return bPressed && Mode == EMode::Capture; }
        bool Held() const { return bPressed; }
        bool Quick() const { return bQuick && Mode == EMode::Place; }
        bool Prepare(const Pack::FBinding& Choice);
        FReply Equip();
        bool AimBag(FVector2D Point, bool bConfirm);
        void CancelBag();
        FReply Wheel(const FPointerEvent& Mouse);

    private:
        friend class ::FGHBlueprintLibraryTest;
        enum class EMode { Closed, Browse, Capture, Edit, Place };
        enum class ETab { Presets, Personal, Sites };
        SGHPlanetView* View = nullptr;
        EMode Mode = EMode::Closed;
        ETab Tab = ETab::Presets;
        TSharedPtr<SEditableTextBox> TitleBox;
        TWeakPtr<SScrollBox> EditorList;
        FString Notice, Hint;
        FBlueprintLibrary Library;
        FBlueprintPreview Preview;
        TArray<FBlueprintEntry> Entries;
        FGuid ConfirmDelete;
        UGHBlueprintComponent* Service() const;
        const AGHGalaxyGameState* State() const;
        FReply Back();
        FReply Exit();
        FReply Switch(EMode Next);
        void Refresh();
        TSharedRef<SWidget> Browse();
        TSharedRef<SWidget> Editor();
        TSharedRef<SWidget> Toolbar();
        FReply SelectTab(ETab Next);
        FReply Remove(FGuid Id);
        int32 PriceVersion = 0;
        static FString CostText(const FConstructionCost& Cost, const FGHInventorySnapshot* Bag = nullptr);
        FString Summary(const TArray<FPiece>& Parts) const;

        // 草稿只保存现场快照和成员选择。撤销、换基准均不触碰世界。
        struct FSelection
        {
            TArray<int32> Ids;
            int32 Base = 0;
        };
        FSelection Selected;
        TOptional<FSelection> Undo;
        TArray<int32> Roots;
        TArray<FPiece> Source;
        int32 SourceRevision = INDEX_NONE;
        int32 TerrainRevision = INDEX_NONE;
        TArray<TPair<FGuid, int32>> SiteVersions;
        bool UpdateSiteVersions(const TArray<FBuildSite>& Records);
        TArray<FGuid> MatchingSites;
        void MatchSites(const TArray<FBuildSite>& Records, int32 PartId);
        FReply CycleSite();
        bool bPressed = false;
        bool bQuick = false, bPreparing = false;
        int32 QuickSerial = 0;
        bool bSaveSite = false;
        TOptional<FGHBuildRequest> Locked;
        void SelectBox(FVector2D A, FVector2D B);
        FBlueprintEntry Edited;
        FString Title;
        bool bChooseTarget = false;
        FGuid ConfirmOverwrite;
        EPlacement ReadDraft(FBlueprintDesign& Design) const;
        FReply Record();
        FReply Customize(FBlueprintEntry Entry);
        FReply ToggleMember(int32 Id, bool bBase);
        FReply Save(bool bCopy);
        void SelectRoot(int32 Root);
        void Highlight(const AGHGalaxyGameState& Scene, int32 Hover);
        void UpdateCapture(const AGHGalaxyGameState& Scene, FVector Eye, FVector Aim, bool bClick);

        // 本机注册和建筑回执分别等待。退出面板不撤销在途操作。
        int32 Registering = 0;
        bool bRecording = false;
        int32 Operation = 0;
        FGHBuildRequest Submitted;
        TWeakObjectPtr<AGHPlanetCharacter> SubmittedBy;
        bool bRetried = false;
        void FinishPlacement();
        double Deadline = 0;
        FGuid Site;
        FGuid TargetSite;
        bool bMirror = false;
        int32 Turns = 0;
        int32 Lift = 0;
        double NextUpdate = 0;
        TOptional<FGHBuildRequest> Candidate;
        bool bCandidateReady = false;
        bool MatchesPreview(const FGHBuildRequest& Request) const;
        FReply Place(FBlueprintEntry Entry);
        FReply Rebuild(FGuid Id);
        FReply Adjust(int32 Step, bool bLift);
        void Poll();
        void Aim(bool bClick);
        void UpdatePlacement(const AGHGalaxyGameState& Scene, FVector Eye, FVector Aim, bool bClick);
    };
}
