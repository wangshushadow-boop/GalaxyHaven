#include "Building/SGHBlueprintPanel.h"
#include "Building/GHAssemblyEdit.h"
#include "Building/GHBlueprintComponent.h"
#include "Building/GHBuildText.h"
#include "Debug/GHDebug.h"
#include "Galaxy/GHChartStyle.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/SGHPlanetView.h"
#include "Rendering/DrawElements.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/Text/STextBlock.h"

namespace GH::Building
{
    namespace
    {
        // 只在编辑、选取和切换视角时重建投影。按件显示轮廓，不创建场景物体。
        class SAssemblySketch final : public SLeafWidget
        {
        public:
            SLATE_BEGIN_ARGS(SAssemblySketch) {}
            SLATE_END_ARGS()
            void Construct(const FArguments&, const FBlueprintDesign& Design, const TArray<int32>& Marked, int32 Plane)
            {
                for (const auto& Part : Design.Parts)
                {
                    const FBox B = FBox::BuildAABB(FVector::ZeroVector,Part.Extent()).TransformBy(Part.Pose());
                    const auto Project = [Plane](FVector P)
                    {
                        return FVector2D(Plane == 2 ? P.Y : P.X, Plane ? -P.Z : -P.Y);
                    };
                    FBox2D Rect(ForceInit);
                    Rect += Project(B.Min);
                    Rect += Project(B.Max);
                    Bounds += Rect;
                    Rects.Add({Rect, Marked.Contains(Part.Id)});
                }
            }
            virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(180,104); }
            virtual int32 OnPaint(const FPaintArgs&, const FGeometry& Geo, const FSlateRect&, FSlateWindowElementList& Out,
                int32 Layer, const FWidgetStyle&, bool) const override
            {
                const FVector2D Size(Geo.GetLocalSize());
                const auto Span = Bounds.GetSize();
                const double Scale = FMath::Min((Size.X-10.)/FMath::Max(1.,Span.X),(Size.Y-10.)/FMath::Max(1.,Span.Y));
                if (Scale <= 0.) return Layer;
                const auto Center = Bounds.GetCenter();
                for (const auto& Rect : Rects)
                {
                    const FVector2f A((Rect.Box.Min-Center)*Scale + Size*.5);
                    const FVector2f B((Rect.Box.Max-Center)*Scale + Size*.5);
                    FSlateDrawElement::MakeLines(Out,Layer + int32(Rect.bSelected),Geo.ToPaintGeometry(),
                        TArray<FVector2f>{A,FVector2f(A.X,B.Y),B,FVector2f(B.X,A.Y),A},ESlateDrawEffect::None,
                        Rect.bSelected ? ChartStyle::Gold : ChartStyle::Muted, true, Rect.bSelected ? 2.f : 1.f);
                }
                return Layer+1;
            }
        private:
            struct FOutline { FBox2D Box; bool bSelected; };
            TArray<FOutline> Rects;
            FBox2D Bounds{ForceInit};
        };

        FString GroupText(const TCHAR* Zh, const TCHAR* En)
        {
            return BuildText::English() ? En : Zh;
        }

        template<class F>
        TSharedRef<SButton> GroupButton(FString Label, F OnClick, FLinearColor Color = ChartStyle::Light, FName Id = NAME_None)
        {
            return SNew(SButton).Tag(Id).IsFocusable(false).ButtonStyle(ChartStyle::Button()).TextStyle(ChartStyle::Action())
                .ContentPadding(FMargin(5,4)).ButtonColorAndOpacity(Color).ForegroundColor(ChartStyle::Ink)
                .Text(FText::FromString(Label)).OnClicked_Lambda(MoveTemp(OnClick));
        }
    }

    FReply SBlueprintPanel::OpenAssembly()
    {
        FBlueprintDesign Current;
        const auto Result = ReadDraft(Current);
        if (Result != EPlacement::Ready)
        {
            Notice = BuildText::Reason(Result).ToString();
            return FReply::Handled();
        }
        AssemblyDraft.Emplace();
        AssemblyDraft->Design = MoveTemp(Current);
        ConfirmOverwrite.Invalidate();
        EditorList.Reset();
        Notice = GroupText(TEXT("点零件多选，点组名操作整组。金色为选中部分，返回会放弃未保存的组合编辑。"),
            TEXT("Select parts or click a group. Gold marks the selection. Back discards unsaved group edits."));
        Refresh();
        return FReply::Handled();
    }

    FReply SBlueprintPanel::PickGroup(int32 Id, bool bAdd)
    {
        auto& Draft = AssemblyDraft.GetValue();
        const auto Members = Assembly::Members(Draft.Design,Id);
        if (!bAdd)
        {
            Draft.Marked = Members;
            Draft.Group = Id;
        }
        else
        {
            const bool bAll = !Members.ContainsByPredicate([&](int32 I){ return !Draft.Marked.Contains(I); });
            for (int32 I : Members)
                if (bAll) Draft.Marked.Remove(I);
                else Draft.Marked.AddUnique(I);
            Draft.Group = 0;
        }
        Notice.Reset();
        Refresh();
        return FReply::Handled();
    }

    FReply SBlueprintPanel::PickDesign(FAssemblyDraft::EPicker Picker)
    {
        AssemblyDraft->Picker = Picker;
        Notice.Reset();
        if (Picker != FAssemblyDraft::EPicker::None) Entries = Library.List();
        Refresh();
        return FReply::Handled();
    }

    FReply SBlueprintPanel::EditGroup(EGroupEdit Edit, FIntVector Delta, int32 TurnsBy, const FBlueprintDesign* Child)
    {
        auto& Draft = AssemblyDraft.GetValue();
        auto Next = Draft.Design;
        int32 Target = Draft.Group;
        EPlacement Result = EPlacement::Invalid;
        switch (Edit)
        {
        case EGroupEdit::Group:
            Result = Assembly::Group(Next,Draft.Marked,Target);
            break;
        case EGroupEdit::Ungroup:
            Result = Assembly::Ungroup(Next,Target);
            Target = 0;
            break;
        case EGroupEdit::Move:
            Result = Assembly::Transform(Next,Target,Delta,TurnsBy);
            break;
        case EGroupEdit::Remove:
            Result = Assembly::Remove(Next,Target);
            Target = 0;
            break;
        case EGroupEdit::Replace:
            if (Child) Result = Assembly::Replace(Next,Target,*Child);
            break;
        case EGroupEdit::Insert:
            if (Child) Result = Assembly::Append(Next,*Child,Target,Draft.Marked.Num() == 1 ? Draft.Marked[0] : 0);
            break;
        }
        if (Result != EPlacement::Ready)
        {
            Notice = Result == EPlacement::Invalid ?
                GroupText(TEXT("请选择完整子组或同级零件，检查替换设计和外接点是否匹配。"),
                    TEXT("Select whole groups or sibling parts. Check the replacement and its attachments.")) :
                BuildText::Reason(Result).ToString();
            return FReply::Handled();
        }
        Draft.Design = MoveTemp(Next);
        Draft.Picker = FAssemblyDraft::EPicker::None;
        Draft.Marked.Reset();
        Draft.Group = Target;
        if (Target) Draft.Marked = Assembly::Members(Draft.Design,Target);
        ConfirmOverwrite.Invalidate();
        Notice = GroupText(TEXT("已更新草稿，现场尚未改变。"),TEXT("Draft updated. The site is unchanged."));
        Refresh();
        return FReply::Handled();
    }

    FReply SBlueprintPanel::ExportGroup()
    {
        const auto& Draft = AssemblyDraft.GetValue();
        FBlueprintEntry Entry;
        FBlueprintDesign Child;
        const auto Status = Assembly::Extract(Draft.Design,Draft.Group,Child);
        if (Status != EPlacement::Ready) Notice = BuildText::Reason(Status).ToString();
        else
        {
            const FString Name = (Title.Len() <= 20 ? Title : FString()) +
                GroupText(TEXT(" 子组 "),TEXT(" Group ")) + FString::FromInt(Draft.Group);
            if (Library.Save(Entry,Name,Child,Notice))
            {
                Notice = GroupText(TEXT("已另存为 "),TEXT("Saved as ")) + Entry.Name;
                Entries = Library.List();
            }
        }
        return FReply::Handled();
    }

    FReply SBlueprintPanel::Refit()
    {
        auto* Component = Service();
        const auto* Scene = State();
        if (!Component || Operation || Registering || View->Placements.Pending() || !AssemblyDraft)
            return FReply::Handled();
        if (!Scene || !Scene->IsBuildingReady() || Scene->GetBuildRevision() != SourceRevision ||
            Scene->GetTerrainRevision() != TerrainRevision)
        {
            Notice = GroupText(TEXT("现场已变化，请重新框选。"),TEXT("The site changed. Select the pieces again."));
            return FReply::Handled();
        }
        Registering = Component->RegisterRefit(AssemblyDraft->Design,Selected.Ids,Selected.Base);
        if (!Registering)
        {
            Notice = GroupText(TEXT("无法登记改造，请核对选区和接点。"),TEXT("Check the selection and attachments."));
            return FReply::Handled();
        }
        RefitSerial = Registering;
        bMirror = bRefitSent = false;
        Alignment = {};
        Notice = GroupText(TEXT("正在核对现场，预览后再确认。"),TEXT("Checking the site. Review the preview before confirming."));
        Deadline = FPlatformTime::Seconds() + Debug::Read(Component->GetWorld(), EGHParam::BuildReply);
        return Switch(EMode::Place);
    }

    TSharedRef<SWidget> SBlueprintPanel::AssemblyEditor()
    {
        using namespace ChartStyle;
        using EPicker = FAssemblyDraft::EPicker;
        auto& Draft = AssemblyDraft.GetValue();
        const auto& Design = Draft.Design;
        auto Tree = SNew(SScrollBox);
        if (Draft.Picker != EPicker::None)
        {
            const bool bInsert = Draft.Picker == EPicker::Insert;
            Tree->AddSlot().Padding(0,2)[GroupButton(
                bInsert ? GroupText(TEXT("选择要加入的组合   ·   返回"),TEXT("Choose a design to insert   ·   Back")) :
                    GroupText(TEXT("选择替换当前子组的组合   ·   返回"),TEXT("Choose a replacement   ·   Back")),
                [this]{ return PickDesign(EPicker::None); },Gold)];
            int32 Choices = 0;
            for (const auto& Entry : Entries)
            {
                if (!Entry.Error.IsEmpty()) continue;
                ++Choices;
                Tree->AddSlot().Padding(0,2)[GroupButton(Entry.Name + TEXT("   ·   ") + Summary(Entry.Design.Parts),
                    [this,Id=Entry.Id,Rev=Entry.Revision,Digest=Entry.Digest,bInsert]
                    {
                        FBlueprintEntry Child;
                        if (!Library.Read(Id,Rev,Digest,Child))
                        {
                            Notice = BuildText::Reason(EPlacement::Stale).ToString();
                            return FReply::Handled();
                        }
                        return EditGroup(bInsert ? EGroupEdit::Insert : EGroupEdit::Replace,
                            FIntVector::ZeroValue,0,&Child.Design);
                    },Light,"AssemblyChoose")];
            }
            if (!Choices) Tree->AddSlot()[SNew(STextBlock).Text(BuildText::Label(
                TEXT("先选一个子组另存到我的组合。"),TEXT("Save a subgroup to your library first.")))];
            return Tree;
        }
        if (const auto Previous = EditorList.Pin()) Tree->SetScrollOffset(Previous->GetScrollOffset());
        EditorList = Tree;

        // 每个叶节点只列一次。上方按钮按组操作，加号与逐件点选共用同一组成员编号。
        TArray<TArray<int32>> Children, Leaves;
        Children.SetNum(Design.Groups.Num()+1);
        Leaves.SetNum(Children.Num());
        for (int32 I=0; I<Design.Groups.Num(); ++I)
        {
            const auto& Group = Design.Groups[I];
            Children[Group.Parent].Add(I+1);
            Leaves[I+1] = Group.Members;
        }
        TBitArray<> Nested(false,Design.Parts.Num()+1);
        for (const auto& G : Design.Groups)
            for (int32 Id : G.Members) Nested[Id] = true;
        for (const auto& P : Design.Parts)
            if (!Nested[P.Id]) Leaves[0].Add(P.Id);

        // 迭代遍历树，深层结构不占调用栈。每页只创建可操作的控件。
        const int32 First = PageStart(Tree,Design.Parts.Num()+Design.Groups.Num(),true);
        TArray<TPair<int32,int32>> Pending;
        Pending.Emplace(0,0);
        int32 Row = 0;
        const TSet<int32> Marked(Draft.Marked);
        while (!Pending.IsEmpty() && Row < First+RowsPerPage)
        {
            const auto Next = Pending.Pop(EAllowShrinking::No);
            const int32 Group = Next.Key;
            const int32 Depth = FMath::Min(Next.Value,10); // 仅限制缩进宽度
            if (Group >= 0)
            {
                for (int32 I = Leaves[Group].Num()-1; I >= 0; --I) Pending.Emplace(-Leaves[Group][I],Depth+1);
                for (int32 I = Children[Group].Num()-1; I >= 0; --I) Pending.Emplace(Children[Group][I],Depth+1);
            }
            if (!Group || Row++ < First) continue;
            if (Group < 0)
            {
                const int32 Id = -Group;
                const auto& Part = Design.Parts[Id-1];
                const bool bMarked = Marked.Contains(Id);
                const FString Name = PieceLabel(Part,Design);
                const FString Label = FString::Printf(TEXT("%s  #%d   %s"),bMarked ? TEXT("✓") : TEXT("○"),Id,*Name);
                Tree->AddSlot().Padding(Depth*12,1,0,1)[GroupButton(Label,[this,Id]
                {
                    auto& Edit = AssemblyDraft.GetValue();
                    Edit.Group = 0;
                    if (!Edit.Marked.Remove(Id)) Edit.Marked.Add(Id);
                    Notice.Reset();
                    Refresh();
                    return FReply::Handled();
                }, bMarked ? Gold : Light, FName(*FString::Printf(TEXT("AssemblyPart%d"),Id)))];
                continue;
            }
            if (Group)
            {
                const FString Label = GroupText(TEXT("组合 "), TEXT("Group ")) + FString::FromInt(Group);
                Tree->AddSlot().Padding(Depth*12,2,0,1)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot()[GroupButton(Label, [this,Group]{ return PickGroup(Group,false); },
                        Draft.Group == Group ? Gold : Cyan,FName(*FString::Printf(TEXT("AssemblyGroup%d"),Group)))]
                    + SHorizontalBox::Slot().AutoWidth().Padding(2,0)[GroupButton(TEXT("+ / -"),
                        [this,Group]{ return PickGroup(Group,true); },Light)]
                ];
            }
        }

        auto Tools = SNew(SScrollBox);
        auto Main = SNew(SHorizontalBox);
        Main->AddSlot()[GroupButton(GroupText(TEXT("组合"),TEXT("Group")) + FString::Printf(TEXT(" (%d)"),Draft.Marked.Num()),
            [this]{ return EditGroup(EGroupEdit::Group); },Cyan,"AssemblyGroup")];
        Main->AddSlot().Padding(2,0)[GroupButton(GroupText(TEXT("加入组合"),TEXT("Insert")),
            [this]{ return PickDesign(EPicker::Insert); },Light,"AssemblyInsert")];
        Tools->AddSlot().Padding(0,1)[Main];
        Tools->AddSlot().Padding(0,1)[GroupButton(GroupText(TEXT("整组移动或旋转"),TEXT("Move or rotate entire set")),[this]
        {
            auto& Current = *AssemblyDraft;
            for (int32 I=0; I<Current.Design.Groups.Num(); ++I)
                if (!Current.Design.Groups[I].Parent && Assembly::Members(Current.Design,I+1).Num() == Current.Design.Parts.Num())
                    return PickGroup(I+1,false);
            Current.Marked = Assembly::Members(Current.Design,0);
            Current.Group = 0;
            return EditGroup(EGroupEdit::Group);
        },Light,"AssemblyEntire")];
        if (Draft.Group)
        {
            Tools->AddSlot().Padding(0,2)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot()[GroupButton(GroupText(TEXT("另存子组"),TEXT("Save group")),
                    [this]{ return ExportGroup(); },Light,"AssemblyExport")]
                + SHorizontalBox::Slot().Padding(2,0)[GroupButton(GroupText(TEXT("替换"),TEXT("Replace")),
                    [this]{ return PickDesign(EPicker::Replace); },Gold,"AssemblyReplace")]
                + SHorizontalBox::Slot()[GroupButton(GroupText(TEXT("解散"),TEXT("Ungroup")),
                    [this]{ return EditGroup(EGroupEdit::Ungroup); },Light,"AssemblyUngroup")]
            ];
            auto Move = SNew(SHorizontalBox);
            for (int32 Axis = 0; Axis < 3; ++Axis)
                for (int32 Sign : {-1,1})
                {
                    FIntVector Delta = FIntVector::ZeroValue;
                    Delta[Axis] = Sign*20;
                    const FString Label = FString::Chr(TEXT("XYZ")[Axis]) + (Sign < 0 ? TEXT("-") : TEXT("+"));
                    Move->AddSlot().Padding(1,0)[GroupButton(Label,[this,Delta]{ return EditGroup(EGroupEdit::Move,Delta); })];
                }
            Tools->AddSlot().Padding(0,1)[Move];
            Tools->AddSlot().Padding(0,2)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot()[GroupButton(GroupText(TEXT("旋转 90°"),TEXT("Rotate 90°")),
                    [this]{ return EditGroup(EGroupEdit::Move,FIntVector::ZeroValue,1); },Cyan,"AssemblyRotate")]
                + SHorizontalBox::Slot().Padding(2,0)[GroupButton(GroupText(TEXT("移除整组"),TEXT("Remove group")),
                    [this]{ return EditGroup(EGroupEdit::Remove); },Alert,"AssemblyRemove")]
            ];
        }
        else Tools->AddSlot().Padding(0,3)[SNew(STextBlock).AutoWrapText(true).ColorAndOpacity(Muted)
            .Text(BuildText::Label(TEXT("单选一根方材再加入组合。点组名编辑，点 + / - 合选多个组。"),
                TEXT("Select one host to insert a design. Click a group to edit, or + / - to combine groups.")))];
        Tools->AddSlot().Padding(0,1)[GroupButton(
            (Draft.Projection == 0 ? GroupText(TEXT("俯视"),TEXT("Top")) : Draft.Projection == 1 ?
                GroupText(TEXT("正视"),TEXT("Front")) : GroupText(TEXT("侧视"),TEXT("Side"))) +
                GroupText(TEXT(" · 切换视角 · 步长 20 cm"),TEXT(" · Change view · 20 cm step")),
            [this]{ AssemblyDraft->Projection = (AssemblyDraft->Projection+1)%3; Refresh(); return FReply::Handled(); },Muted)];
        Tools->AddSlot()[SNew(SAssemblySketch,Design,Draft.Marked,Draft.Projection)];
        return SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(.53f)[Tree]
            + SHorizontalBox::Slot().FillWidth(.47f).Padding(8,0,0,0)[Tools];
    }
}
