#pragma once

struct FGHBuildReply;

#include "Building/GHBlueprintLibrary.h"
#include "Building/GHBuildGesture.h"
#include "Inventory/GHHotbar.h"
#include "Building/GHBlueprintPreview.h"
#include "Widgets/SCompoundWidget.h"

class FGHUnifiedGUITest;
class FGHBlueprintLibraryTest;

class SGHPlanetView;
class SBox;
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
        FReply Open(bool bCapture = false);
        TSharedRef<SWidget> HandBadge();
        void SetStock(const FGHPartSpec& Spec);
        bool OverBadge(FVector2D Point) const;
        void Report(const FText& Text) { Notice = Text.ToString(); }
        bool Browsing() const { return Mode == EMode::Browse; }
        bool Typing() const;
        virtual FReply OnMouseMove(const FGeometry&,const FPointerEvent&) override;
        virtual FReply OnMouseButtonUp(const FGeometry&,const FPointerEvent&) override;
        virtual void OnMouseCaptureLost(const FCaptureLostEvent&) override;
        void Close();
        FReply Exit();
        bool Active() const { return Mode != EMode::Closed; }
        bool Aiming() const { return Mode == EMode::Capture || Mode == EMode::Place; }
        void Update();
        FReply Key(const FKeyEvent& Event);
        FReply Press(const FPointerEvent& Mouse);
        FReply Release(const FPointerEvent& Mouse);
        void CancelPress() { bPressed = false; Locked.Reset(); }
        bool Selecting() const { return bPressed && Mode == EMode::Capture; }
        bool HasPlacementTarget() const { return Mode == EMode::Place && Candidate.IsSet(); }
        bool Held() const { return bPressed; }
        bool Quick() const { return bQuick && Mode == EMode::Place; }
        bool Prepare(const Pack::FBinding& Choice);
        FReply Equip();
        FReply SampleGroup(const FPiece& Base);
        void ClearNudge() { Alignment.FaceOffset = FIntPoint::ZeroValue; NextUpdate = 0; }
        void HoldFree(bool bHeld);
        FBuildAlignment* RotationTarget();
        void RefreshRotation() { NextUpdate = 0; }
        static FString CostText(const FConstructionCost& Cost, const FGHInventorySnapshot* Bag = nullptr);

    private:
        friend class ::FGHUnifiedGUITest;
        friend class ::FGHBlueprintLibraryTest;

        enum class EMode { Closed, Browse, Capture, Edit, Place, Plate };
        enum class ETab { Stock, Personal };
        SGHPlanetView* View = nullptr;
        EMode Mode = EMode::Closed;
        ETab Tab = ETab::Stock;
        uint8 Material = 1;
        EGHShape StockShape = EGHShape::Rod2;
        TSharedPtr<SBox> Badge;
        TSharedRef<SWidget> LengthMenu();
        // 卡片顺序为三个固定预设，随后是本机组合。使用选材页的材质，直到单独指定。
        static constexpr int32 PresetCount = 3;
        uint8 Overrides[PresetCount] = {};
        int32 Replacing = INDEX_NONE;
        int32 PendingSet = INDEX_NONE;
        int32 DesignPage = 0;
        FReply ChangeMaterial(uint8 Code);
        FReply UsePreset(int32 Index);
        void ShowSet(const FBlueprintDesign& Design,const FString& Name);
        TSharedRef<SWidget> DesignTile(int32 Index, const FBlueprintDesign& Design, const FString& Name);
        struct FPlate
        {
            int32 Rows = 0;
            bool bVertical = false;
            int32 LengthCm = 200;
            uint8 Material = 1;
        };
        FPlate HeldPlate, DraftPlate;
        TSharedRef<SWidget> PlateEditor();
        FReply EditPlate();
        TOptional<Pack::FBinding> Picking;
        FVector2D PickStart = FVector2D::ZeroVector;
        FReply Pick(const Pack::FBinding& Choice,const FPointerEvent& Mouse);
        TSharedRef<SWidget> StockList();
        TSharedRef<SWidget> DesignList();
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
        FReply Switch(EMode Next);
        void Refresh();
        TSharedRef<SWidget> Browse();
        TSharedRef<SWidget> Editor();
        TSharedRef<SWidget> Toolbar();
        FReply SelectTab(ETab Next);
        FReply Remove(FGuid Id);
        FString Summary(const TArray<FPiece>& Parts) const;
        static FString PieceLabel(const FPiece& Part, const FBlueprintDesign& Design);

        // 原始选区在组合编辑期间保持冻结。原位改造要用现场编号复核整组选区。
        struct FAssemblyDraft
        {
            FBlueprintDesign Design;
            TArray<int32> Marked;
            int32 Page = 0;
            int32 Group = 0;
            int32 Projection = 0;
            enum class EPicker { None, Replace, Insert };
            EPicker Picker = EPicker::None;
        };
        TOptional<FAssemblyDraft> AssemblyDraft;
        enum class EGroupEdit { Group, Ungroup, Move, Remove, Replace, Insert };
        FReply OpenAssembly();
        FReply PickGroup(int32 Id, bool bAdd);
        FReply EditGroup(EGroupEdit Edit, FIntVector Delta = FIntVector::ZeroValue, int32 TurnsBy = 0,
            const FBlueprintDesign* Child = nullptr);
        FReply PickDesign(FAssemblyDraft::EPicker Picker);
        FReply ExportGroup();
        FReply Refit();
        TSharedRef<SWidget> AssemblyEditor();
        int32 RefitSerial = 0;
        bool bRefitSent = false;
        void RememberSetSize(const FBlueprintDesign& Design);
        bool PrepareDesign(const FBlueprintDesign& Design, const FString& Name);
        int32 SetSize = 0;

        // 保留勾选与编辑前的快照，另存副本或退出均不修改现场。
        struct FSelection
        {
            TArray<int32> Ids;
            int32 Base = 0;
        };
        FSelection Selected;
        int32 MemberPage = 0;
        static constexpr int32 RowsPerPage = 96;
        int32 PageStart(const TSharedRef<SScrollBox>& Rows,int32 Count,bool bGroups);
        FBlueprintDesign Source;
        int32 SourceRevision = INDEX_NONE;
        int32 TerrainRevision = INDEX_NONE;
        bool bPressed = false;
        bool bQuick = false;
        int32 QuickSerial = 0;
        TOptional<FGHBuildRequest> Locked, VolumeBase;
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
        void ToggleScenePart(const AGHGalaxyGameState& Scene,const FPiece& Part);
        void Highlight(const AGHGalaxyGameState& Scene, int32 Hover);
        void UpdateCapture(const AGHGalaxyGameState& Scene, FVector Eye, FVector Aim, bool bClick);

        // 本机注册和建筑回执分别等待。退出面板不撤销在途操作。
        int32 Registering = 0;
        int32 Operation = 0;
        TWeakObjectPtr<AGHPlanetCharacter> SubmittedBy;
        void FinishPlacement();
        double Deadline = 0;
        bool bMirror = false;
        FBuildAlignment Alignment;
        TOptional<FVector2D> SurfacePoint;
        double NextUpdate = 0;
        TOptional<FGHBuildRequest> Candidate;
        bool bCandidateReady = false;
        bool MatchesPreview(const FGHBuildRequest& Request) const;
        FReply AdjustLayers(int32 Step);
        FReply ConfirmVolume();
        void Poll();
        void Aim(bool bClick);
        void UpdatePlacement(const AGHGalaxyGameState& Scene, FVector Eye, FVector Aim, bool bClick, bool bDrag = false);
    };
}
