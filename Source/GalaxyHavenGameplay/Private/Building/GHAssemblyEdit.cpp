#include "Building/GHAssemblyEdit.h"
#include "Building/GHBlueprintInternal.h"
#include "Building/GHAssemblySockets.h"
#include "Building/GHBuildValidation.h"

namespace GH::Building::Assembly
{
    namespace
    {
        // 按旧编号投影到新设计，清除空分支，并保持其余兄弟的顺序。
        void ProjectGroups(const TArray<FAssemblyGroup>& Original, const TMap<int32,int32>& Ids,
            TArray<FAssemblyGroup>& Out)
        {
            auto Groups = Original;
            TBitArray<> Keep(false,Groups.Num()+1);
            for (int32 I = Groups.Num()-1; I >= 0; --I)
            {
                auto& G = Groups[I];
                for (int32& Id : G.Members) Id = Ids.FindRef(Id);
                G.Members.Remove(0);
                if (Keep[I+1] || !G.Members.IsEmpty())
                {
                    Keep[I+1] = true;
                    Keep[G.Parent] = true;
                }
            }
            TArray<int32> Index{0};
            Out.Reset();
            for (int32 I = 0; I < Groups.Num(); ++I)
            {
                auto& G = Groups[I];
                G.Parent = Index[G.Parent];
                Index.Add(Keep[I+1] ? Out.Add(MoveTemp(G))+1 : 0);
            }
        }

        EPlacement Commit(FBlueprintDesign& Draft, FBlueprintDesign& Out)
        {
            const auto Check = ValidateBlueprint(Draft);
            if (Check != EPlacement::Ready) return Check;
            // 无根模板尚无现场支座，但已知的内部实体不能在编辑时相交。
            if (!Draft.Parts[0].FloorId && Validation::ModuleOverlap({},Draft.Parts,FGHBuildTuning{}.ContactSkinCm))
                return EPlacement::Occupied;
            Out = MoveTemp(Draft);
            return EPlacement::Ready;
        }

        // 未展开的桥板用外接表表达远端，仍要按桥板槽位旋转。
        TSet<int32> ExternalBridges(const FBlueprintDesign& Design)
        {
            TSet<int32> Result;
            for (const auto& S : Design.Sockets)
                if (S.Endpoint == 1 && Design.Parts[S.Member-1].Kind == EPart::Deck) Result.Add(S.Member);
            return Result;
        }

        void TurnLocal(FPiece& P, const TSet<int32>& Bridges, int32 Turns)
        {
            if (P.Kind == EPart::Deck && !P.LinkId && Bridges.Contains(P.Id))
                P.Slot = (P.Slot + Turns) % 4;
            else Blueprint::Orient(P,FTransform::Identity,Turns,false);
        }

        bool SetCm(FIntVector& To, FVector Position)
        {
            if (Position.ContainsNaN() || Position.GetMin() < MIN_int32+1024 || Position.GetMax() > MAX_int32-1024)
                return false;
            To = FIntVector(FMath::RoundToInt(Position.X),FMath::RoundToInt(Position.Y),FMath::RoundToInt(Position.Z));
            return true;
        }
    }

    int32 Owner(const FBlueprintDesign& Design, int32 PartId)
    {
        for (int32 I = 0; I < Design.Groups.Num(); ++I)
            if (Design.Groups[I].Members.Contains(PartId)) return I+1;
        return 0;
    }

    TArray<int32> Members(const FBlueprintDesign& Design, int32 GroupId)
    {
        TArray<int32> Result;
        if (GroupId < 0 || GroupId > Design.Groups.Num() || !Blueprint::ValidGroups(Design)) return Result;
        if (!GroupId)
        {
            for (const auto& P : Design.Parts) Result.Add(P.Id);
            return Result;
        }
        TBitArray<> InGroup(false,Design.Groups.Num()+1);
        for (int32 Id = GroupId; Id <= Design.Groups.Num(); ++Id)
        {
            const auto& G = Design.Groups[Id-1];
            if (Id != GroupId && !InGroup[G.Parent]) continue;
            InGroup[Id] = true;
            Result.Append(G.Members);
        }
        Result.Sort();
        return Result;
    }

    EPlacement Group(FBlueprintDesign& Design, TConstArrayView<int32> Ids, int32& GroupId)
    {
        if (Ids.IsEmpty() || Blueprint::ValidateLayout(Design) != EPlacement::Ready) return EPlacement::Invalid;
        // 父编号总小于子编号。逆序累加各组总件数和命中数，一次遍历定位最低公共父组。
        TBitArray<> Chosen(false,Design.Parts.Num()+1);
        for (int32 Id : Ids)
        {
            if (Id <= 0 || Id > Design.Parts.Num() || Chosen[Id]) return EPlacement::Invalid;
            Chosen[Id] = true;
        }
        struct FCount { int32 Total = 0, Selected = 0; };
        TArray<FCount> Counts;
        Counts.SetNum(Design.Groups.Num()+1);
        TArray<int32> Owners;
        Owners.SetNumZeroed(Design.Parts.Num()+1);
        int32 Parent = 0;
        for (int32 I = Design.Groups.Num(); I > 0; --I)
        {
            const auto& G = Design.Groups[I-1];
            auto& Count = Counts[I];
            Count.Total += G.Members.Num();
            for (int32 Id : G.Members)
            {
                Owners[Id] = I;
                if (Chosen[Id]) ++Count.Selected;
            }
            if (!Parent && Count.Selected == Ids.Num()) Parent = I;
            Counts[G.Parent].Total += Count.Total;
            Counts[G.Parent].Selected += Count.Selected;
        }
        // 跨兄弟选择必须包含完整子树，禁止暗中拆散子组。
        TSet<int32> Adopt;
        for (int32 I = Parent+1; I <= Design.Groups.Num(); ++I)
        {
            if (Design.Groups[I-1].Parent != Parent || !Counts[I].Selected) continue;
            if (Counts[I].Selected != Counts[I].Total) return EPlacement::Conflict;
            Adopt.Add(I);
        }
        FAssemblyGroup Wrapper;
        Wrapper.Parent = Parent;
        for (int32 Id : Ids)
            if (Owners[Id] == Parent) Wrapper.Members.Add(Id);

        // 只复制将要变动的分组表。大设计里的所有几何、墙格和连接数据均保持原位。
        auto Groups = Design.Groups;
        if (Parent) Groups[Parent-1].Members.RemoveAll([&](int32 Id){ return Chosen[Id]; });
        const int32 Insert = Adopt.IsEmpty() ? Groups.Num() : Parent;
        for (int32 I = Insert; I < Groups.Num(); ++I)
        {
            int32& Above = Groups[I].Parent;
            if (Adopt.Contains(I+1)) Above = Insert+1;
            else if (Above > Insert) ++Above;
        }
        Groups.Insert(MoveTemp(Wrapper),Insert);
        Swap(Design.Groups,Groups);
        if (!Blueprint::ValidGroups(Design))
        {
            Swap(Design.Groups,Groups);
            return EPlacement::Limit;
        }
        GroupId = Insert+1;
        return EPlacement::Ready;
    }

    EPlacement Ungroup(FBlueprintDesign& Design, int32 GroupId)
    {
        if (GroupId <= 0 || GroupId > Design.Groups.Num() || !Blueprint::ValidGroups(Design))
            return EPlacement::Invalid;
        auto& Groups = Design.Groups;
        const auto& Removed = Groups[GroupId-1];
        if (Removed.Parent) Groups[Removed.Parent-1].Members.Append(Removed.Members);
        for (auto& G : Groups)
        {
            if (G.Parent == GroupId) G.Parent = Removed.Parent;
            else if (G.Parent > GroupId) --G.Parent;
        }
        Groups.RemoveAt(GroupId-1);
        return EPlacement::Ready;
    }

    EPlacement Transform(FBlueprintDesign& Design, int32 GroupId, FIntVector DeltaCm, int32 Quarters)
    {
        const auto Ids = Members(Design,GroupId);
        if (!GroupId || Ids.IsEmpty() || Blueprint::ValidateLayout(Design) != EPlacement::Ready)
            return EPlacement::Invalid;
        const int32 Turns = (Quarters % 4 + 4) % 4;
        if (!Turns && DeltaCm == FIntVector::ZeroValue) return EPlacement::NoChange;
        auto Draft = Design;
        // 仅有拼装件时绕首件中心转，含标准槽位或显式外接点时以组合基准为转轴。
        const auto& First = Draft.Parts[Ids[0]-1];
        const bool bLocal = Draft.Sockets.IsEmpty() && !Ids.ContainsByPredicate([&](int32 Id)
            { return Draft.Parts[Id-1].Kind != EPart::Module; });
        const FVector Pivot = bLocal ? First.Pose().GetLocation() : First.Floor.GetLocation();
        const FVector Shift = Pivot - Geometry::Turn(Pivot,Turns) + FVector(DeltaCm);
        const TSet<int32> Selected(Ids);
        const auto Bridges = ExternalBridges(Draft);
        for (auto& P : Draft.Parts)
        {
            if (Selected.Contains(P.FloorId))
            {
                // 地面件和其上所有成员共用基准，不能只搬走基准。
                if (!Selected.Contains(P.Id)) return EPlacement::NeedSupport;
                TurnLocal(P,Bridges,Turns);
                P.Floor.AddToTranslation(Shift);
            }
            else if (!Selected.Contains(P.Id)) continue;
            else if (P.Kind == EPart::Module)
            {
                const FVector Anchor = Pivot - P.Floor.GetLocation();
                const FVector Next = Anchor + Geometry::Turn(FVector(P.LocalCm)-Anchor,Turns) + FVector(DeltaCm);
                if (!SetCm(P.LocalCm,Next)) return EPlacement::Limit;
                P.Rotation = (P.Rotation + 6 * Turns) % 24;
            }
            else
            {
                if (DeltaCm != FIntVector::ZeroValue) return EPlacement::Invalid;
                const FTransform Floor = P.Floor;
                TurnLocal(P,Bridges,Turns);
                P.Floor = Floor;
            }
        }
        const FVector Origin = Draft.Parts[0].Floor.GetLocation();
        if (!Origin.IsZero())
            for (auto& P : Draft.Parts) P.Floor.AddToTranslation(-Origin);
        if (Turns && !Draft.Sockets.IsEmpty())
        {
            TSet<int32> Ports;
            for (const auto& S : Draft.Sockets) if (Selected.Contains(S.Member)) Ports.Add(S.Port);
            for (auto& S : Draft.Sockets)
            {
                if (!Ports.Contains(S.Port) || S.Port == 1) continue;
                if (!Selected.Contains(S.Member)) return EPlacement::Conflict;
                if (!SetCm(S.TopCm,Geometry::Turn(FVector(S.TopCm),Turns))) return EPlacement::Limit;
            }
        }
        return Commit(Draft,Design);
    }

    namespace
    {
        // 单支座平时省略外接表。合并或剪裁之前，先让每个外接端都有明确位置。
        TArray<FAssemblySocket> External(const FBlueprintDesign& D)
        {
            auto Result = D.Sockets;
            if (Result.IsEmpty() && !D.Parts[0].FloorId)
                for (const auto& P : D.Parts)
                    if (!P.HostId) Result.Add(FAssemblySocket{P.Id,1,false,FIntVector::ZeroValue});
            return Result;
        }

        EPlacement Reindex(FBlueprintDesign& Draft, const TArray<FAssemblyGroup>& Groups,
            const TMap<int32,int32>& Ids, FVector Origin)
        {
            for (auto& P : Draft.Parts)
            {
                P.Id = Ids.FindChecked(P.Id);
                P.HostId = Ids.FindRef(P.HostId);
                P.LinkId = Ids.FindRef(P.LinkId);
                for (int32& Lower : P.ExtraSupports) Lower = Ids.FindRef(Lower);
                P.FloorId = Ids.FindRef(P.FloorId);
                if (P.WallId) P.WallId = P.Id;
                if (P.Kind == EPart::Module && !SetCm(P.LocalCm,FVector(P.LocalCm)-Origin)) return EPlacement::Limit;
            }
            ProjectGroups(Groups,Ids,Draft.Groups);
            TMap<FIntVector,int32> Ports;
            Ports.Add(FIntVector::ZeroValue,1);
            bool bExplicit = false;
            for (auto& S : Draft.Sockets)
            {
                if (!SetCm(S.TopCm,FVector(S.TopCm)-Origin)) return EPlacement::Limit;
                S.Port = Ports.FindOrAdd(S.TopCm,Ports.Num()+1);
                bExplicit |= S.Endpoint || S.Port != 1;
            }
            if (bExplicit) Blueprint::RemapMounts(Draft,Ids);
            else Draft.Sockets.Reset();
            return EPlacement::Ready;
        }

        EPlacement OpenSelection(const FBlueprintDesign& D, TConstArrayView<int32> Selected, int32 BaseId,
            FBlueprintDesign& Draft)
        {
            TSet<int32> Keep;
            for (int32 Id : Selected) Keep.Add(Id);
            TMap<int32,int32> Ids;
            for (const auto& P : D.Parts)
                if (Keep.Contains(P.Id)) Ids.Add(P.Id,Draft.Parts.Add(P)+1);
            if (Ids.Num() != Selected.Num() || !Ids.Contains(BaseId)) return EPlacement::Invalid;
            Draft.Sockets = External(D);
            Draft.Sockets.RemoveAll([&](const FAssemblySocket& S) { return !Ids.Contains(S.Member); });
            for (const auto& P : Draft.Parts)
            {
                // 被剪掉的宿主改为所需的外部连接，不能把它的编号留在子设计里。
                for (int32 Endpoint = 0; Endpoint < P.SupportCount(); ++Endpoint)
                {
                    const int32 Host = P.SupportAt(Endpoint);
                    if (!Host || Ids.Contains(Host)) continue;
                    const auto& Seat = D.Parts[Host-1];
                    FIntVector Top;
                    if (!SetCm(Top,Seat.Pose().TransformPosition(FVector(0,0,Seat.Extent().Z)))) return EPlacement::Limit;
                    Draft.Sockets.Add(FAssemblySocket{P.Id,0,Endpoint,Top});
                }
            }
            int32 Head = BaseId;
            while (Ids.Contains(D.Parts[Head-1].HostId)) Head = D.Parts[Head-1].HostId;
            const auto* Main = Draft.Sockets.FindByPredicate([&](const FAssemblySocket& S) {
                return S.Member == Head && !S.Endpoint;
            });
            if (!Main) return EPlacement::NeedSupport;
            return Reindex(Draft,D.Groups,Ids,FVector(Main->TopCm));
        }
    }

    EPlacement Subset(const FBlueprintDesign& Design, TConstArrayView<int32> Ids, int32 BaseId, FBlueprintDesign& Out)
    {
        const auto Status = Blueprint::ValidateLayout(Design);
        if (Status != EPlacement::Ready) return Status;
        if (Ids.IsEmpty() || !Ids.Contains(BaseId)) return EPlacement::NeedFloor;
        if (Ids.Num() > Design.Parts.Num()) return EPlacement::Invalid;
        FBlueprintDesign Draft;
        if (Design.Parts[0].FloorId)
        {
            TArray<int32> Selection;
            Selection.Append(Ids.GetData(),Ids.Num());
            TArray<FPiece> Original;
            const auto Result = CaptureBlueprint(Design.Parts,Selection,BaseId,Draft,Original);
            if (Result != EPlacement::Ready) return Result;
            TMap<int32,int32> Map;
            for (int32 I = 0; I < Original.Num(); ++I) Map.Add(Original[I].Id,I+1);
            ProjectGroups(Design.Groups,Map,Draft.Groups);
        }
        else
        {
            const auto Result = OpenSelection(Design,Ids,BaseId,Draft);
            if (Result != EPlacement::Ready) return Result;
        }
        return Commit(Draft,Out);
    }

    EPlacement Extract(const FBlueprintDesign& Design, int32 GroupId, FBlueprintDesign& Out)
    {
        const auto Selection = Members(Design,GroupId);
        if (!GroupId || Selection.IsEmpty()) return EPlacement::Invalid;
        FBlueprintDesign Source;
        Source.Parts = Design.Parts;
        Source.Sockets = Design.Sockets;
        // 把选中组提升为新设计的隐式根，保留其子组，防止反复提取和替换越套越深。
        TArray<int32> NewIds;
        NewIds.SetNumZeroed(Design.Groups.Num()+1);
        for (int32 I = GroupId+1; I <= Design.Groups.Num(); ++I)
        {
            const auto& G = Design.Groups[I-1];
            if (G.Parent != GroupId && !NewIds[G.Parent]) continue;
            NewIds[I] = Source.Groups.Add(FAssemblyGroup{NewIds[G.Parent],G.Members})+1;
        }
        return Subset(Source,Selection,Selection[0],Out);
    }

    EPlacement Remove(FBlueprintDesign& Design, int32 GroupId)
    {
        const TSet<int32> Removed(Members(Design,GroupId));
        if (!GroupId || Removed.IsEmpty()) return EPlacement::Invalid;
        TArray<int32> Keep;
        for (const auto& P : Design.Parts)
        {
            if (Removed.Contains(P.Id)) continue;
            if (Removed.Contains(P.HostId) || Removed.Contains(P.LinkId) || Removed.Contains(P.FloorId) ||
                P.ExtraSupports.ContainsByPredicate([&](int32 Id){ return Removed.Contains(Id); }))
                return EPlacement::NeedSupport;
            Keep.Add(P.Id);
        }
        if (Keep.IsEmpty()) return EPlacement::Invalid;
        return Subset(Design,Keep,Keep[0],Design);
    }

    namespace
    {
        FBox Bounds(const FBlueprintDesign& Design)
        {
            FBox Box(ForceInit);
            for (const auto& P : Design.Parts)
                Box += FBox(-P.Extent(),P.Extent()).TransformBy(P.Pose());
            return Box;
        }

        // 在原设计编号之后临时展开子模板。最后统一压紧编号，编辑中不复用被删成员的身份。
        EPlacement Stage(const FBlueprintDesign& Design, const FBlueprintDesign& Child, int32 HostId,
            const FPiece* Previous, TArray<FPiece>& Added, TArray<FAssemblySocket>& Sockets)
        {
            const auto& First = Child.Parts[0];
            const bool bAlign = Previous && Previous->Kind == EPart::Module && First.Kind == EPart::Module;
            const int32 Turns = bAlign ? ((Previous->Rotation-First.Rotation+24) / 6) % 4 : 0;
            if (!First.FloorId && !HostId && !Design.Parts[0].FloorId)
            {
                FVector Origin = FVector::ZeroVector;
                if (Previous)
                    for (const auto& S : Design.Sockets)
                        if (S.Member == Previous->Id && !S.Endpoint) Origin = FVector(S.TopCm);
                Added = Child.Parts;
                const int32 Offset = Design.Parts.Num();
                const auto Bridges = ExternalBridges(Child);
                for (auto& P : Added)
                {
                    TurnLocal(P,Bridges,Turns);
                    if (P.Kind == EPart::Module && !SetCm(P.LocalCm,FVector(P.LocalCm)+Origin)) return EPlacement::Limit;
                    P.Id += Offset;
                    if (P.HostId) P.HostId += Offset;
                    if (P.LinkId) P.LinkId += Offset;
                    for (int32& Lower : P.ExtraSupports) if (Lower) Lower += Offset;
                }
                for (auto S : External(Child))
                {
                    S.Member += Offset;
                    if (!SetCm(S.TopCm,Geometry::Turn(FVector(S.TopCm),Turns)+Origin)) return EPlacement::Limit;
                    Sockets.Add(S);
                }
            }
            else
            {
                // 复用正式展开，包含多接点匹配，不根据材料或相邻距离猜测宿主。
                FPiece Anchor = Design.Parts[HostId ? HostId-1 : 0];
                if (First.FloorId)
                {
                    if (!Design.Parts[0].FloorId || (First.Kind == EPart::Foundation && Anchor.Kind != EPart::Foundation))
                        return EPlacement::NeedFloor;
                    if (!Previous && First.GroundModule())
                    {
                        const double X = Bounds(Design).Max.X - Bounds(Child).Min.X;
                        Anchor.Floor = FTransform(FVector(FMath::RoundToInt(X),0,0));
                    }
                    else if (!Previous)
                    {
                        FVector Right = FVector::ZeroVector, Left = FVector::ZeroVector;
                        for (const auto& P : Design.Parts)
                            if (P.Floor.GetLocation().X > Right.X) Right = P.Floor.GetLocation();
                        for (const auto& P : Child.Parts)
                            if (P.Floor.GetLocation().X < Left.X) Left = P.Floor.GetLocation();
                        Anchor.Floor = FTransform(Right-Left+FVector(Wall::OriginalWidth,0,0));
                    }
                }
                // 局部拼装件之间仍采用真实主件的顶面，展开后恢复外接基准。
                if (!Anchor.FloorId) Anchor.FloorId = 1;
                FConstructionPlan Plan;
                const auto Status = Blueprint::Expand(Design.Parts,Child,Anchor,Turns,false,nullptr,Plan);
                if (Status != EPlacement::Ready) return Status;
                Added = MoveTemp(Plan.Added);
                for (auto& P : Added)
                {
                    P = Blueprint::GeometryOnly(P);
                    if (!Design.Parts[0].FloorId) P.FloorId = 0;
                }
            }

            if (!Previous && !HostId && !Design.Parts[0].FloorId && Child.Sockets.IsEmpty() &&
                !Added.ContainsByPredicate([](const FPiece& P){ return P.Kind != EPart::Module; }))
            {
                // 向无根局部稿再次插入同一份零件时，避开原件，沿右侧预留一整组的编辑位置。
                if (Validation::ModuleOverlap(Design.Parts,Added,0.))
                {
                    double Left = DBL_MAX;
                    for (const auto& P : Added)
                        Left = FMath::Min(Left,P.LocalCm.X - (P.Rotation % 12 ? P.Extent().Y : P.Extent().X));
                    const double Shift = Bounds(Design).Max.X - Left;
                    for (auto& P : Added)
                        if (!SetCm(P.LocalCm,FVector(P.LocalCm)+FVector(Shift,0,0))) return EPlacement::Limit;
                }
            }
            if (bAlign && Child.Sockets.IsEmpty())
            {
                // 换高矮不同的组件也要保持安装面的高度。
                auto Delta = FVector(Previous->LocalCm)-FVector(Added[0].LocalCm);
                Delta.Z += Added[0].Extent().Z-Previous->Extent().Z;
                for (auto& P : Added)
                    if (P.Kind == EPart::Module && !SetCm(P.LocalCm,FVector(P.LocalCm)+Delta)) return EPlacement::Limit;
            }
            return EPlacement::Ready;
        }

        void Nest(FBlueprintDesign& Draft, int32 Target, const FBlueprintDesign& Child)
        {
            const int32 Offset = Draft.Parts.Num();
            TArray<int32> Parents{Target};
            TBitArray<> Assigned(false,Child.Parts.Num()+1);
            for (auto Group : Child.Groups)
            {
                Group.Parent = Parents[Group.Parent];
                for (int32& Id : Group.Members)
                {
                    Assigned[Id] = true;
                    Id += Offset;
                }
                Parents.Add(Draft.Groups.Add(MoveTemp(Group))+1);
            }
            for (const auto& P : Child.Parts)
                if (!Assigned[P.Id]) Draft.Groups[Target-1].Members.Add(Offset + P.Id);
        }

        // 替换件可能被更上层的兄弟引用。先恢复依赖顺序，悬空引用和环都不能落入新稿。
        EPlacement Order(FBlueprintDesign& Draft)
        {
            if (!Blueprint::OrderDependencies(Draft.Parts,false)) return EPlacement::NeedSupport;
            TMap<int32,int32> Map;
            for (int32 I = 0; I < Draft.Parts.Num(); ++I) Map.Add(Draft.Parts[I].Id,I+1);
            auto Groups = MoveTemp(Draft.Groups);
            return Reindex(Draft,Groups,Map,FVector::ZeroVector);
        }

        EPlacement Compose(FBlueprintDesign& Design, const FBlueprintDesign& Child, int32 Target,
            int32 HostId, int32& GroupId)
        {
            const auto Current = Blueprint::ValidateLayout(Design);
            if (Current != EPlacement::Ready) return Current;
            const auto Incoming = Blueprint::ValidateLayout(Child);
            if (Incoming != EPlacement::Ready) return Incoming;
            if (HostId < 0 || HostId > Design.Parts.Num() || Target < 0 || Target > Design.Groups.Num())
                return EPlacement::Invalid;
            const auto Old = Target ? Members(Design,Target) : TArray<int32>{};
            if (Design.Parts.Num()-Old.Num()+Child.Parts.Num() > MaxDesignParts) return EPlacement::Limit;
            TMap<int32,int32> Removed;
            Removed.Reserve(Old.Num());
            for (int32 I = 0; I < Old.Num(); ++I) Removed.Add(Old[I],I);
            const auto* Previous = Old.IsEmpty() ? nullptr : &Design.Parts[Old[0]-1];
            if (Previous)
            {
                HostId = Previous->HostId ? Previous->HostId : Previous->FloorId;
                if (Previous->Kind == EPart::Deck && Previous->LinkId && Previous->FloorId)
                {
                    const auto* Pier = Design.Parts.FindByPredicate([&](const FPiece& P) {
                        return P.FloorId == Previous->FloorId && P.Supports(*Previous);
                    });
                    if (!Pier) return EPlacement::NeedSupport;
                    HostId = Pier->Id;
                }
            }
            auto Draft = Design;
            Draft.Sockets = External(Design);
            Draft.Sockets.RemoveAll([&](const FAssemblySocket& S){ return Removed.Contains(S.Member); });
            TArray<FPiece> Added;
            const auto Status = Stage(Design,Child,HostId,Previous,Added,Draft.Sockets);
            if (Status != EPlacement::Ready) return Status;
            if (!Target) Target = Draft.Groups.AddDefaulted()+1;
            else
            {
                for (auto& G : Draft.Groups) G.Members.RemoveAll([&](int32 Id){ return Removed.Contains(Id); });
            }
            Nest(Draft,Target,Child);
            // 在临时编号空间里重挂留下的上层件。缺少对应成员时直接拒绝。
            const auto Redirect = [&](int32& Ref)
            {
                const auto* Index = Removed.Find(Ref);
                if (!Index) return true;
                if (!Added.IsValidIndex(*Index)) return false;
                Ref = Added[*Index].Id;
                return true;
            };
            for (auto& P : Draft.Parts)
            {
                if (Removed.Contains(P.Id)) continue;
                if (!Redirect(P.HostId) || !Redirect(P.LinkId) || !Redirect(P.FloorId)) return EPlacement::NeedSupport;
                for (int32& Lower : P.ExtraSupports) if (!Redirect(Lower)) return EPlacement::NeedSupport;
            }
            const int32 At = Old.IsEmpty() ? Draft.Parts.Num() : Old[0]-1;
            Draft.Parts.RemoveAll([&](const FPiece& P){ return Removed.Contains(P.Id); });
            Draft.Parts.Insert(Added,At);
            const auto Ordered = Order(Draft);
            if (Ordered != EPlacement::Ready) return Ordered;
            const auto Done = Commit(Draft,Design);
            if (Done == EPlacement::Ready) GroupId = Target;
            return Done;
        }
    }

    EPlacement Append(FBlueprintDesign& Design, const FBlueprintDesign& Child, int32& GroupId, int32 HostId)
    {
        return Compose(Design,Child,0,HostId,GroupId);
    }

    EPlacement Replace(FBlueprintDesign& Design, int32 GroupId, const FBlueprintDesign& Child)
    {
        if (!GroupId) return EPlacement::Invalid;
        return Compose(Design,Child,GroupId,0,GroupId);
    }
}
