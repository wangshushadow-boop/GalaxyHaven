#pragma once

#include "Building/GHBlueprintLibrary.h"
#include "Building/GHBlueprintSelection.h"
#include "Building/GHBlueprintSession.h"
#include "Inventory/GHHotbar.h"
#include "Building/GHBlueprintPreview.h"
#include "Widgets/SCompoundWidget.h"

class ACameraActor;
class APlayerController;
class AGHPlanetCharacter;
class UGHPlayerSettings;
namespace GH::Pack { class SHotbar; }
class SBox;
class SEditableTextBox;
class SScrollBox;
class UGHBlueprintComponent;
class AGHGalaxyGameState;

namespace GH::Building
{
    class FBuildFocus;
    class SBuildSurface;
    class SBlueprintPanel : public SCompoundWidget
    {
    public:
        SLATE_BEGIN_ARGS(SBlueprintPanel) : _Preferences(nullptr), _Placements(nullptr), _Focus(nullptr) {}
            SLATE_ARGUMENT(TWeakObjectPtr<APlayerController>, Player)
            SLATE_ARGUMENT(UGHPlayerSettings*, Preferences)
            SLATE_ARGUMENT(TSharedPtr<Pack::SHotbar>, Hotbar)
            SLATE_ARGUMENT(FPlacementSequence*, Placements)
            SLATE_ARGUMENT(FBuildFocus*, Focus)
        SLATE_END_ARGS()
        void Construct(const FArguments&, SBuildSurface* Owner);
        FReply Open(bool bCapture = false);
        TSharedRef<SWidget> HandBadge(TFunction<bool()> Show);
        void SetStock(const FGHPartSpec& Spec);
        bool OverBadge(FVector2D Point) const;
        bool OverPanel(FVector2D Point) const
        {
            const auto Body = PanelBody.Pin();
            return Body && Body->GetCachedGeometry().IsUnderLocation(Point);
        }
        void Report(const FText& Text) { Notice = Text.ToString(); }
        bool Browsing() const { return Mode == EMode::Browse; }
        bool Typing() const;
        virtual FReply OnMouseMove(const FGeometry&,const FPointerEvent&) override;
        virtual FReply OnMouseButtonUp(const FGeometry&,const FPointerEvent&) override;
        virtual void OnMouseCaptureLost(const FCaptureLostEvent&) override;
        void Close();
        FReply Exit();
        bool Active() const { return Mode != EMode::Closed; }
        bool Placing() const { return Mode == EMode::Place || Mode == EMode::Plate; }
        bool Aiming() const { return Mode == EMode::Capture || Mode == EMode::Place; }
        void Update(TWeakObjectPtr<AGHPlanetCharacter> Pawn, TWeakObjectPtr<ACameraActor> CameraActor);
        FReply Key(const FKeyEvent& Event);
        FReply Back();
        bool BeginPress(FVector2D Point, bool bLook);
        bool EndPress();
        void CancelPress() { bSelecting = false; Session.CancelPress(); }
        bool Selecting() const { return bSelecting; }
        bool HasPlacementTarget() const { return Mode == EMode::Place && Session.Shown().IsSet(); }
        bool Held() const { return bSelecting || Session.Locked(); }
        bool Quick() const { return Session.Quick() && Mode == EMode::Place; }
        bool CanReuseDesign() const;
        bool Prepare(const Pack::FBinding& Choice);
        FReply Equip(const Pack::FBinding& Choice = {});
        FReply SampleGroup(const FPiece& Base);
        void ClearNudge() { Session.Alignment.ClearOffset(); NextUpdate = 0; }
        void HoldFree(bool bHeld);
        FBuildAlignment* RotationTarget();
        void RefreshRotation() { NextUpdate = 0; }

    private:
        enum class EMode { Closed, Browse, Capture, Edit, Place, Plate };
        enum class ETab { Stock, Parts };
        SBuildSurface* View = nullptr;
        TWeakObjectPtr<APlayerController> Player;
        TWeakObjectPtr<AGHPlanetCharacter> Walker;
        TWeakObjectPtr<ACameraActor> Camera;
        UGHPlayerSettings* Preferences = nullptr;
        TWeakPtr<SWidget> PanelBody;
        TSharedPtr<Pack::SHotbar> Hotbar;
        FPlacementSequence* Placements = nullptr;
        FBuildFocus* Focus = nullptr;
        FVector2D PressPoint = FVector2D::ZeroVector;
        EMode Mode = EMode::Closed;
        ETab Tab = ETab::Stock;
        uint8 Material = 1;
        EGHShape StockShape = EGHShape::Rod2;
        TSharedPtr<SBox> Badge;
        TSharedRef<SWidget> LengthMenu();
        // 内置构件各自记住材质。个人设计的材质保存在设计内容中。
        TArray<uint8> PartMaterials;
        int32 Replacing = INDEX_NONE;
        float PartScrollOffset = 0.f;
        TWeakPtr<SScrollBox> PartScroll;
        FReply ChangeMaterial(uint8 Code);
        TSharedRef<SWidget> MaterialChoices();
        Pack::FBinding BuiltIn(int32 Index) const;
        void ShowSet(const FBlueprintDesign& Design,const FString& Name);
        TSharedRef<SWidget> DesignTile(int32 Index, const Pack::FBinding& Choice,
            const FBlueprintDesign& Design, const FText& Name);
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
        class SMaterialInventory;
        TWeakPtr<SWidget> StockInventory, StockAmount;
        TSharedRef<SWidget> StockList();
        TSharedRef<SWidget> DesignList();
        TSharedPtr<SEditableTextBox> TitleBox;
        TWeakPtr<SScrollBox> EditorList;
        FString Notice, Hint;
        FBlueprintLibrary Library;
        FBlueprintPreview Preview;
        TArray<FBlueprintEntry> Entries;
        FGuid ConfirmDelete;
        bool HasBuilder() const;
        UGHBlueprintComponent* Service() const;
        const AGHGalaxyGameState* State() const;
        FReply Switch(EMode Next);
        void Refresh();
        TSharedRef<SWidget> Browse();
        TSharedRef<SWidget> Editor();
        TSharedRef<SWidget> Toolbar();
        FReply SelectTab(ETab Next);
        FReply Remove(FGuid Id);
        FString Summary(const TArray<FPiece>& Parts) const;
        static FString PieceLabel(const FPiece& Part);

        TOptional<FAssemblyDraft> AssemblyDraft;
        enum class EPicker { None, Replace, Insert };
        EPicker GroupPicker = EPicker::None;
        int32 GroupPage = 0;
        int32 Projection = 0;
        FReply OpenAssembly();
        FReply PickGroup(int32 Id, bool bAdd);
        FReply EditGroup(EGroupEdit Edit, FIntVector Delta = FIntVector::ZeroValue, int32 TurnsBy = 0,
            const FBlueprintDesign* Child = nullptr);
        FReply PickDesign(EPicker Picker);
        FReply ExportGroup();
        FReply Refit();
        TSharedRef<SWidget> AssemblyEditor();
        using EPrepare = FBlueprintSession::EPrepare;
        bool PrepareDesign(const FBlueprintDesign& Design, const FString& Name, EPrepare How = EPrepare::Choose);

        FBlueprintSelection Selected;
        int32 MemberPage = 0;
        static constexpr int32 RowsPerPage = 96;
        int32 PageStart(const TSharedRef<SScrollBox>& Rows,int32 Count,bool bGroups);
        bool bSelecting = false;
        void SelectBox(FVector2D A, FVector2D B);
        FBlueprintEntry Edited;
        FString Title;
        bool bChooseTarget = false;
        FGuid ConfirmOverwrite;
        FReply Record();
        FReply Customize(const FBlueprintEntry& Entry);
        FReply ToggleMember(int32 Id, bool bBase);
        FReply Save(bool bCopy);
        void Highlight(const AGHGalaxyGameState& Scene, int32 Hover);
        void UpdateCapture(const AGHGalaxyGameState& Scene, FVector Eye, FVector Aim, bool bClick);

        FBlueprintSession Session;
        TOptional<FVector2D> SurfacePoint;
        double NextUpdate = 0;
        void InvalidateCandidate() { Session.Invalidate(); NextUpdate = 0; }
        FReply AdjustLayers(int32 Step);
        FReply Confirm();
        void ReportUpdate(FBlueprintSession::FUpdate Change);
        enum class EProbe { Tick, Input, Confirm };
        void Aim(EProbe Probe = EProbe::Input);
        void UpdatePlacement(const UGHBlueprintComponent& Component, const AGHGalaxyGameState& Scene,
            FVector Eye, FVector Aim, EProbe Probe, bool bDrag = false);
    };
}
