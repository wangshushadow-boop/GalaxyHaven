#include "Building/GHAssemblySockets.h"
#include "Building/GHAssemblyGroups.h"
#include "Building/GHBlueprintInternal.h"
#include "Building/GHBuildGeometry.h"
#include "Building/GHBuildSockets.h"
#include "Building/GHModulePlacement.h"

namespace GH::Building::Blueprint
{
    namespace
    {
        FVector Top(const FPiece& Part)
        {
            return Part.Pose().TransformPosition(FVector(0,0,Part.Extent().Z));
        }

        bool ExactCm(FVector Local, FIntVector& Cm)
        {
            if (Local.ContainsNaN() || Local.GetMin() < MIN_int32+1024 || Local.GetMax() > MAX_int32-1024)
                return false;
            Cm = FIntVector(FMath::RoundToInt(Local.X),FMath::RoundToInt(Local.Y),FMath::RoundToInt(Local.Z));
            return FVector(Cm).Equals(Local,.05);
        }

        // 每个宿主保留原基准。两套局部轴必须正交对齐，不能用包围盒近似倾斜的支座。
        int32 FrameTurn(const FTransform& From, const FTransform& Into)
        {
            if (!From.GetUnitAxis(EAxis::Z).Equals(Into.GetUnitAxis(EAxis::Z),.00001)) return INDEX_NONE;
            const auto X = Into.InverseTransformVectorNoScale(From.GetUnitAxis(EAxis::X));
            for (int32 I = 0; I < 4; ++I)
                if (X.Equals(Geometry::Turn(FVector::ForwardVector,I),.00001)) return I;
            return INDEX_NONE;
        }

        // 以近端柱槽缩小候选，再核对方向和实际柱头。原址中尚未建出的成员使用负编号。
        struct FBridgePosts
        {
            TMultiMap<FIntVector,const FPiece*> BySlot;

            void Index(TConstArrayView<FPiece> Parts)
            {
                for (const auto& P : Parts)
                    if (P.Fixed() && P.Kind == EPart::Post && P.Slot >= 4)
                        BySlot.Add(FIntVector(P.FloorId,P.Level,P.Slot),&P);
            }

            EPlacement Resolve(const FPiece& Deck, int32& Id) const
            {
                Id = 0;
                const FIntVector Seat(Deck.FloorId,Deck.Level,Deck.Slot+4);
                for (auto It = BySlot.CreateConstKeyIterator(Seat); It; ++It)
                {
                    if (!Sockets::BridgeSeat(*It.Value(),Deck)) continue;
                    if (Id && Id != It.Value()->Id) return EPlacement::Conflict;
                    Id = It.Value()->Id;
                }
                return Id ? EPlacement::Ready : EPlacement::NeedSupport;
            }
        };

        bool IsBridge(const FPiece& Local, const FMount& Mount)
        {
            return Local.Kind == EPart::Deck && (Mount.Link || Local.LinkId);
        }

        // 端号已经解析，完好拼装件可直接检查实体接触，避免每个接点重新遍历整张列表。
        bool Joined(const FPiece& Lower, const FPiece& Upper)
        {
            if (Upper.Kind != EPart::Module || Lower.Drill.Edited() || Upper.Drill.Edited() ||
                !Upper.BrokenSupports.IsEmpty()) return Lower.Supports(Upper);
            int32 Direction;
            FVector Local;
            return Lower.Id != Upper.Id && Module::ContactFace(Lower,Upper,Local,Direction);
        }

        bool InRange(FIntVector V)
        {
            return V.GetMin() >= MIN_int32+1024 && V.GetMax() <= MAX_int32-1024;
        }
    }

    bool LockBridgeSeats(FBuildSite& Site, TConstArrayView<FPiece> Parts)
    {
        FBridgePosts Posts;
        TMap<int32,int32> Locked;
        for (int32 I = 0; I < Site.Built.Num(); ++I)
        {
            const auto& Deck = Site.Built[I];
            if (Deck.Kind != EPart::Deck || !Deck.LinkId) continue;
            if (Locked.IsEmpty())
            {
                Posts.Index(Site.Built);
                Posts.Index(Parts);
            }
            int32 Near = 0;
            if (Deck.LinkId < 0)
            {
                // 远端尚未建出。只为近端柱头的几何检查使用局部序号，记录保留原负引用。
                if (Deck.LinkId < -Site.Built.Num() || Site.Built[-Deck.LinkId-1].Id != Deck.LinkId) return false;
                auto Pending = Deck;
                Pending.LinkId = -Deck.LinkId;
                if (Posts.Resolve(Pending,Near) != EPlacement::Ready) return false;
            }
            else if (Posts.Resolve(Deck,Near) != EPlacement::Ready) return false;
            Locked.Add(I+1,Near);
        }
        Site.BridgeSeats = MoveTemp(Locked);
        return true;
    }

    bool OrderDependencies(TArray<FPiece>& Parts, bool bAllowExternal)
    {
        TMap<int32,int32> Index;
        Index.Reserve(Parts.Num());
        for (int32 I = 0; I < Parts.Num(); ++I)
        {
            const int32 Id = Parts[I].Id;
            if (Id <= 0 || Index.Contains(Id)) return false;
            Index.Add(Id,I);
        }

        const auto Rank = [&](int32 I)
        {
            return IsRoot(Parts[I].Kind) ? 0 : Parts[I].GroundModule() ? 1 : 2;
        };
        // 现场和已排好的子组通常天然符合依赖顺序，省去邻接表和整份零件数组的搬运。
        bool bOrdered = true;
        for (int32 I = 0; I < Parts.Num() && bOrdered; ++I)
        {
            const auto& P = Parts[I];
            const auto Earlier = [&](int32 Id)
            {
                if (!Id) return true;
                const auto* Parent = Index.Find(Id);
                return Parent ? *Parent < I : bAllowExternal;
            };
            bOrdered = (!I || Rank(I-1) <= Rank(I)) && (P.FloorId == P.Id || Earlier(P.FloorId)) &&
                Earlier(P.HostId) && Earlier(P.LinkId) &&
                !P.ExtraSupports.ContainsByPredicate([&](int32 Id){ return !Earlier(Id); });
        }
        if (bOrdered) return true;
        TArray<int32> Remaining, Ready;
        Remaining.SetNumZeroed(Parts.Num());
        TMultiMap<int32,int32> Children;
        const auto Before = [&](int32 A, int32 B)
        {
            return Rank(A) != Rank(B) ? Rank(A) < Rank(B) : A < B;
        };
        for (int32 I = 0; I < Parts.Num(); ++I)
        {
            const auto& P = Parts[I];
            const auto Depend = [&](int32 Id)
            {
                if (!Id) return true;
                const auto* Parent = Index.Find(Id);
                if (!Parent) return bAllowExternal;
                ++Remaining[I];
                Children.Add(*Parent,I);
                return true;
            };
            if (P.Id != P.FloorId && !Depend(P.FloorId)) return false;
            if (!Depend(P.HostId) || !Depend(P.LinkId)) return false;
            for (int32 Id : P.ExtraSupports)
                if (!Depend(Id)) return false;
            if (!Remaining[I]) Ready.HeapPush(I,Before);
        }
        TArray<FPiece> Ordered;
        Ordered.Reserve(Parts.Num());
        while (!Ready.IsEmpty())
        {
            int32 I;
            Ready.HeapPop(I,Before,EAllowShrinking::No);
            Ordered.Add(MoveTemp(Parts[I]));
            for (auto It = Children.CreateConstKeyIterator(I); It; ++It)
                if (!--Remaining[It.Value()]) Ready.HeapPush(It.Value(),Before);
        }
        if (Ordered.Num() != Parts.Num()) return false;
        Parts = MoveTemp(Ordered);
        return true;
    }

    EPlacement CaptureMounts(TConstArrayView<FPiece> World, int32 BaseId, FBlueprintDesign& Draft, int32& PrimaryId)
    {
        TMap<int32,const FPiece*> Fixed;
        for (const auto& P : World)
            if (P.Fixed()) Fixed.Add(P.Id,&P);
        FBridgePosts Piers;
        if (Draft.Parts.ContainsByPredicate([](const FPiece& P){ return P.Kind == EPart::Deck && P.LinkId; }))
            Piers.Index(World);
        TMap<int32,int32> Parents;
        for (auto& P : Draft.Parts)
        {
            if (IsRoot(P.Kind)) return EPlacement::NeedFloor;
            if (P.Kind == EPart::Deck && P.LinkId)
            {
                // 现场 HostId 指向近柱脚下的楼面，设计必须记录真正接触板底的两个柱头。
                int32 Near;
                const auto Status = Piers.Resolve(P,Near);
                if (Status != EPlacement::Ready) return Status;
                P.HostId = Near;
            }
            if (!P.HostId && P.Kind != EPart::Module) P.HostId = P.FloorId;
            if (!P.HostId) return EPlacement::NeedSupport;
            Parents.Add(P.Id,P.HostId);
        }

        // 从玩家选择的基准成员顺主连接向下追溯。选中内部件不会把另一个支点错当成原点。
        int32 Root = BaseId;
        for (int32 I = 0; I <= Parents.Num(); ++I)
        {
            const auto* Next = Parents.Find(Root);
            if (!Next) break;
            Root = *Next;
        }
        const auto* Base = Fixed.FindRef(Root);
        if (!Base || Parents.Contains(Root)) return EPlacement::NeedSupport;
        const FVector Origin = Top(*Base);
        TMap<int32,int32> Ports;
        Ports.Add(Root,1);
        bool bExplicit = false;
        for (auto& P : Draft.Parts)
        {
            const auto& Live = *Fixed.FindChecked(P.Id);
            const bool bBridge = P.Kind == EPart::Deck && P.LinkId;
            const int32 Turn = FrameTurn(P.Floor,Base->Floor);
            if (Turn == INDEX_NONE) return EPlacement::Uneven;
            const auto Offset = [&](FVector Point)
            {
                return Base->Floor.InverseTransformVectorNoScale(Point-Origin);
            };
            for (int32 Endpoint = 0; Endpoint < P.SupportCount(); ++Endpoint)
            {
                const auto* Socket = Fixed.FindRef(P.SupportAt(Endpoint));
                if (!Socket) return EPlacement::NeedSupport;
                if ((bBridge || P.Kind == EPart::Module) && !Joined(*Socket,Live))
                    return EPlacement::NeedSupport;
                if (Parents.Contains(Socket->Id)) continue;
                if (FrameTurn(Socket->Floor,Base->Floor) == INDEX_NONE) return EPlacement::Uneven;
                FIntVector Cm;
                if (!ExactCm(Offset(Top(*Socket)),Cm)) return EPlacement::Uneven;
                const int32 Port = Ports.FindOrAdd(Socket->Id,Ports.Num()+1);
                Draft.Sockets.Add(FAssemblySocket{P.Id,Port,Endpoint,Cm});
                bExplicit |= Port != 1 || Endpoint != 0;
            }
            // 标准件的槽位相对于它自己的安装面；模块统一记录相对主端的绝对局部厘米。
            const FVector Center = P.Kind == EPart::Module ? Offset(P.Pose().GetLocation()) : FVector::ZeroVector;
            Orient(P,FTransform::Identity,Turn,false);
            P.Floor = FTransform::Identity;
            if (P.Kind == EPart::Module)
            {
                if (!ExactCm(Center,P.LocalCm)) return EPlacement::Limit;
            }
            else P.Level = P.Kind == EPart::Stairs ? -1 : 0;
        }
        if (!bExplicit) Draft.Sockets.Reset();
        PrimaryId = Root;
        return EPlacement::Ready;
    }

    void RemapMounts(FBlueprintDesign& Design, const TMap<int32,int32>& MemberIds)
    {
        for (auto& S : Design.Sockets) S.Member = MemberIds.FindChecked(S.Member);
        Design.Sockets.Sort([](const FAssemblySocket& A, const FAssemblySocket& B) {
            return A.Member != B.Member ? A.Member < B.Member : A.Endpoint < B.Endpoint;
        });
        // 规范化辅助端口编号，客户端和专服即使按不同顺序遍历现场也能逐字节复核。
        TMap<int32,int32> Number;
        Number.Add(1,1);
        for (auto& S : Design.Sockets) S.Port = Number.FindOrAdd(S.Port,Number.Num()+1);
    }

    bool IndexMounts(const FBlueprintDesign& Design, TArray<FMount>& Mounts)
    {
        if (Design.Parts.IsEmpty() || Design.Parts.Num() > MaxDesignParts ||
            Design.Sockets.Num() > MaxDesignSockets) return false;
        Mounts.Init(FMount{},Design.Parts.Num());
        if (!Design.Sockets.IsEmpty() && Design.Parts[0].FloorId) return false;
        int32 Remaining = MaxSupportEntries;
        for (int32 I = 0; I < Design.Parts.Num(); ++I)
        {
            const auto& P = Design.Parts[I];
            if (P.ExtraSupports.IsEmpty()) continue;
            if (P.Kind != EPart::Module || P.GroundModule() || P.ExtraSupports.Num() > Remaining) return false;
            Remaining -= P.ExtraSupports.Num();
            if (!Design.Sockets.IsEmpty()) Mounts[I].Extra.SetNumZeroed(P.ExtraSupports.Num());
        }
        TSet<TPair<int32,int32>> Connections;
        TMap<int32,FIntVector> Ports;
        TSet<FIntVector> Positions;
        int32 Highest = 0;
        for (const auto& S : Design.Sockets)
        {
            if (S.Member < 1 || S.Member > Mounts.Num() || S.Port < 1 || S.Port > Design.Sockets.Num() ||
                !InRange(S.TopCm) || (S.Port == 1) != S.TopCm.IsZero()) return false;
            auto& Mount = Mounts[S.Member-1];
            if (S.Endpoint < 0 || S.Endpoint >= Mount.Extra.Num()+2 ||
                Connections.Contains({S.Member,S.Port})) return false;
            Connections.Add({S.Member,S.Port});
            auto& Slot = S.Endpoint == 0 ? Mount.Main : S.Endpoint == 1 ? Mount.Link : Mount.Extra[S.Endpoint-2];
            if (Slot) return false;
            Slot = &S;
            if (const auto* Old = Ports.Find(S.Port))
            {
                if (*Old != S.TopCm) return false;
            }
            else
            {
                if (Positions.Contains(S.TopCm)) return false;
                Positions.Add(S.TopCm);
                Ports.Add(S.Port,S.TopCm);
                Highest = FMath::Max(Highest,S.Port);
            }
        }
        if (Highest != Ports.Num()) return false;
        // 每个内部编号只保存最后一次使用它的成员，无须为每根横梁另分配集合。
        TArray<int32> LastUse;
        for (int32 I = 0; I < Mounts.Num(); ++I)
        {
            const auto& P = Design.Parts[I];
            const auto& Mount = Mounts[I];
            if (!Design.Sockets.IsEmpty() && (P.HostId == 0) != bool(Mount.Main)) return false;
            if (Mount.Link && (P.LinkId || (P.Kind != EPart::Module && P.Kind != EPart::Deck))) return false;
            if (!P.ExtraSupports.IsEmpty())
            {
                if (!P.LinkId && !Mount.Link) return false;
                if (LastUse.IsEmpty()) LastUse.SetNumZeroed(Mounts.Num()+1);
                for (int32 J = 0; J < P.ExtraSupports.Num(); ++J)
                {
                    const int32 Id = P.ExtraSupports[J];
                    if ((Id == 0) != (!Mount.Extra.IsEmpty() && Mount.Extra[J] != nullptr) || Id < 0 || Id > I)
                        return false;
                    if (!Id) continue;
                    if (Id == P.HostId || Id == P.LinkId || LastUse[Id] == I+1) return false;
                    LastUse[Id] = I+1;
                }
            }
            if (IsBridge(P,Mount) && Mount.Main && Mount.Link)
            {
                const FVector Delta = FVector(Mount.Link->TopCm) - FVector(Mount.Main->TopCm);
                if (P.Slot < 0 || P.Slot >= 4 ||
                    !Delta.Equals(Geometry::Turn(FVector(Geometry::Inset*2,0,0),P.Slot),.01)) return false;
            }
        }
        return true;
    }

    EPlacement FMountTargets::Match(TConstArrayView<FPiece> World, const FBlueprintDesign& Design,
        const FPiece& Anchor, int32 Quarters, bool bMirror)
    {
        if (!IndexMounts(Design,Mounts)) return EPlacement::Invalid;
        Ports.Init(nullptr,Design.Sockets.Num()+2);
        Ports[1] = &Anchor;
        if (Design.Sockets.IsEmpty()) return EPlacement::Ready;
        TMap<FIntVector,int32> Expected;
        for (const auto& S : Design.Sockets)
        {
            auto Cm = FVector(S.TopCm);
            if (bMirror) Cm.Y = -Cm.Y;
            FIntVector Position;
            if (!ExactCm(Geometry::Turn(Cm,Quarters),Position)) return EPlacement::Limit;
            Expected.Add(Position,S.Port);
        }
        // 只查询本次设计声明的位点，严格查找，不能把两端折到同一柱或滑到邻近柱。
        const FVector Origin = Top(Anchor);
        Ports[1] = nullptr;
        for (const auto& Host : World)
        {
            if (!Host.Fixed() || Host.Kind == EPart::Block || Host.Kind == EPart::Decor ||
                Host.Kind == EPart::Stairs || Host.Kind == EPart::Fence) continue;
            FIntVector Cm;
            if (!ExactCm(Anchor.Floor.InverseTransformVectorNoScale(Top(Host)-Origin),Cm)) continue;
            const auto* Port = Expected.Find(Cm);
            if (!Port || (*Port == 1 && Host.Id != Anchor.Id) ||
                FrameTurn(Host.Floor,Anchor.Floor) == INDEX_NONE) continue;
            if (Ports[*Port]) return EPlacement::Conflict;
            Ports[*Port] = &Host;
        }
        for (const auto& Pair : Expected)
            if (!Ports[Pair.Value]) return EPlacement::NeedSupport;
        return EPlacement::Ready;
    }

    EPlacement FMountTargets::Connect(const FPiece& Local, const FPiece& Anchor, int32 Quarters, bool bMirror,
        TConstArrayView<FPiece> Previous, FPiece& Out) const
    {
        if (Local.Id != Previous.Num()+1 || Local.Id > Mounts.Num() ||
            Local.HostId < 0 || Local.HostId > Previous.Num() ||
            Local.LinkId < 0 || Local.LinkId > Previous.Num()) return EPlacement::Invalid;
        const auto& Mount = Mounts[Local.Id-1];
        const FPiece& Main = Local.HostId ? Previous[Local.HostId-1] : *Ports[Mount.Main ? Mount.Main->Port : 1];
        const auto* Link = Local.LinkId ? &Previous[Local.LinkId-1] : (Mount.Link ? Ports[Mount.Link->Port] : nullptr);
        const bool bBridge = IsBridge(Local,Mount);
        const int32 Turn = FrameTurn(Anchor.Floor,Main.Floor);
        if (Turn == INDEX_NONE) return EPlacement::Uneven;
        Out.FloorId = Main.FloorId;
        Out.HostId = Main.Id;
        Out.LinkId = Link ? Link->Id : 0;
        Orient(Out,Anchor.Floor,Quarters,bMirror);
        const FVector Position = Top(Anchor) + Anchor.Floor.TransformVectorNoScale(FVector(Out.LocalCm));
        if (Turn) Orient(Out,FTransform::Identity,Turn,false);
        Out.Floor = Main.Floor;
        if (Local.Kind == EPart::Module)
        {
            if (!ExactCm(Main.Floor.InverseTransformPosition(Position),Out.LocalCm)) return EPlacement::Limit;
            // 额外接点可穿插引用蓝图内部件和现场外接端。解引用后逐个检查贴合的实体面。
            for (int32 J = 0; J < Local.ExtraSupports.Num(); ++J)
            {
                const int32 Id = Local.ExtraSupports[J];
                const auto& Lower = Id ? Previous[Id-1] : *Ports[Mount.Extra[J]->Port];
                Out.ExtraSupports[J] = Lower.Id;
                if (!Joined(Lower,Out)) return EPlacement::NeedSupport;
            }
            if (!Mount.Main && !Mount.Link && !Link) return EPlacement::Ready;
        }
        else if (bBridge)
        {
            Out.Level = Main.Level;
            Out.HostId = Main.HostId;
            if (!Link || !Sockets::BridgeSeat(Main,Out) || !Sockets::BridgeSeat(*Link,Out)) return EPlacement::NeedSupport;
        }
        else
        {
            if (Main.LinkId || (Main.Kind != EPart::Foundation && !IsDeck(Main.Kind))) return EPlacement::NeedFloor;
            if (Main.Kind == EPart::Foundation) Out.HostId = 0;
            Out.Level = Main.Level + int32(IsDeck(Main.Kind)) - int32(Out.Kind == EPart::Stairs);
            if (!ValidLevel(Out.Kind,Out.Level)) return EPlacement::Limit;
            if (Out.Kind == EPart::Stairs && Main.Kind != EPart::StairDeck) return EPlacement::NeedSupport;
            return EPlacement::Ready;
        }
        if (!Main.Supports(Out) || (Link && (Link->Id == Main.Id || !Link->Supports(Out)))) return EPlacement::NeedSupport;
        return EPlacement::Ready;
    }
}
