#include "Building/GHBlueprintComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHAssemblyEdit.h"
#include "Building/GHPartShape.h"
#include "BuildingNetworkChecks.h"
#include "Components/CapsuleComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Journey/GHJourney.h"
#include "Players/GHInventoryReservations.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHHomeScene.h"
#include "Tests/AutomationCommon.h"
#include "Tests/GHSlateTest.h"
#include "UnrealClient.h"

namespace GH::Building::HouseTest
{
    // 贴地时任一底梁都可能成为落点。用首梁还原整屋坐标，沿用设计里的窗框、通道和门楣位置。
    static FTransform HouseLocal(const TArray<FPiece>& Parts)
    {
        const auto Spin = Module::Orientation(Parts[0])*Module::Orientation(2).Inverse();
        return FTransform(Spin,FVector(Parts[0].LocalCm)+Parts[0].SubCm-FVector(0,0,10));
    }

    static FTransform HouseFrame(const TArray<FPiece>& Parts)
    {
        return HouseLocal(Parts)*Parts[0].Floor;
    }

    static TArray<int32> FrameIds(const TArray<FPiece>& Parts,int32 X)
    {
        TArray<int32> Ids;
        const auto Frame = HouseLocal(Parts);
        for (const auto& P : Parts)
        {
            const auto At = Frame.InverseTransformPosition(FVector(P.LocalCm)+P.SubCm).GridSnap(1.);
            if (At.X==X && At.Y>=-60 && At.Y<=80 && At.Z>=60 && At.Z<260) Ids.Add(P.Id);
        }
        return Ids;
    }

    // 两端各自采集落地后的左窗，经过真实保存编码和读取，再与对面的复用件逐件核对。
    static bool CheckWindow(const TArray<FPiece>& Parts)
    {
        const auto Left = FrameIds(Parts,-190);
        const auto Right = FrameIds(Parts,190);
        if (Left.Num()!=14 || Right.Num()!=14) return false;
        FBlueprintDesign Frame, Read;
        TArray<int32> Source;
        TArray<uint8> Bytes;
        if (CaptureBlueprint(Parts,Left,Left[0],Frame,&Source)!=EPlacement::Ready ||
            !EncodeBlueprint(Frame,Bytes) || !DecodeBlueprint(Bytes,Read) || Read.Parts.Num()!=14) return false;
        for (int32 I=0; I<Right.Num(); ++I)
        {
            const auto& Copy = Parts[Right[I]-1];
            const auto& Original = Read.Parts[I];
            auto Pose = Original.Pose();
            Pose.AddToTranslation(HouseLocal(Parts).TransformVectorNoScale(FVector(380.,0.,0.)));
            if (Copy.Spec!=Original.Spec || !(Pose*Parts[Source[0]].Floor).Equals(Copy.Pose(),.01)) return false;
        }
        return true;
    }

    // 只生成个人组合数据，绝不改世界。生成后同玩家设计一样上传，登记、预览和付款。
    static FBlueprintDesign House()
    {
        FBlueprintDesign Design;
        const auto Add = [&](int32 X,int32 Y,int32 Z,int32 Length,uint8 Rotation,uint8 Material = 5)
        {
            FPiece& Piece = Design.Parts.AddDefaulted_GetRef();
            Piece.Id = Design.Parts.Num();
            Piece.Kind = EPart::Module;
            Piece.LocalCm = FIntVector(X,Y,Z);
            Piece.Rotation = Rotation;
            Piece.Spec.Material = Material;
            Piece.Spec.Shape = Length == 20 ? EGHShape::Cube : Length <= 100 ? EGHShape::Rod1 :
                Length <= 200 ? EGHShape::Rod2 : EGHShape::Rod4;
            if (Length < Module::StockCm(Piece.Spec.Shape)) Piece.Spec.EndCm = Length;
        };
        const auto Group = [&](int32 Before)
        {
            auto& Set = Design.Groups.AddDefaulted_GetRef();
            for (int32 I=Before; I<Design.Parts.Num(); ++I) Set.Members.Add(I+1);
        };
        constexpr uint8 XAxis = 2, YAxis = 4, Upright = 0;
        // 轴向格心距端头 10 cm。底梁以原点居中，接头的 X 从 -190、Y 从 -180 起每隔 20 cm 对齐。
        for (int32 Y : {0,-20,20,-40,40,-60,60,-80,80}) Add(0,Y,10,400,XAxis,9);
        for (int32 X=-190; X<200; X+=20) Add(X,10,30,400,YAxis);
        Group(0);
        const int32 FirstLevel = Design.Parts.Num();
        for (int32 I=-190; I<200; I+=20)
        {
            const int32 X = I, Y = I+10;
            if (I < -100 || I > 160) Add(X,-180,150,220,Upright);
            if (FMath::Abs(I) >= 60) Add(X,200,150,220,Upright);
            else
            {
                Add(X,200,80,80,Upright);
                Add(X,200,240,40,Upright);
            }
            if (FMath::Abs(I)>=180) continue;
            for (int32 Side : {-190,190})
            {
                // 墙脚垫块与立柱和地板格心对齐。
                Add(Side,Y,50,20,XAxis);
                if (Side==190 && Y>-60 && Y<=80) continue; // 右窗只留下基准柱。
                if (FMath::Abs(I) >= 60) Add(Side,Y,160,200,Upright);
                else
                {
                    Add(Side,Y,90,60,Upright);
                    Add(Side,Y,240,40,Upright);
                }
            }
        }
        for (int32 X=-90; X<=150; X+=20) Add(X,-180,250,20,Upright,1);
        Group(FirstLevel);
        // 生产编辑器的“另存选区”和“替换子组”。保留左右两边实际付款的零件。
        const auto Left = FrameIds(Design.Parts,-190);
        const auto Right = FrameIds(Design.Parts,190);
        FBlueprintDesign Window;
        int32 Target = 0;
        if (Left.Num()!=14 || Right.Num()!=1 ||
            Assembly::Subset(Design,Left,Left[0],Window)!=EPlacement::Ready ||
            Assembly::Group(Design,Right,Target)!=EPlacement::Ready ||
            Assembly::Replace(Design,Target,Window)!=EPlacement::Ready) return {};
        // 梯段每级高 20 cm，顶层留 140 cm 宽的楼梯洞口，留出球面重力与房屋切平面的偏角。
        const int32 Stair = Design.Parts.Num();
        for (int32 I=0; I<11; ++I)
        {
            const int32 Y = -100+20*I;
            if (I) Add(90,Y,40+I*10,I*20,Upright);
            Add(90,Y,50+I*20,140,XAxis,1);
        }
        for (int32 Y=-180; Y<=200; Y+=20)
        {
            if (Y <= -140 || Y > 100) Add(0,Y,270,400,XAxis);
            else
            {
                Add(-90,Y,270,220,XAxis);
                Add(180,Y,270,40,XAxis);
            }
        }
        Group(Stair);
        const int32 Roof = Design.Parts.Num();
        for (int32 I=-190; I<200; I+=20)
        {
            if (FMath::Abs(I) >= 140 || FMath::Abs(I) <= 20)
                for (int32 Y : {-180,200}) Add(I,Y,390,220,Upright,1);
            if (FMath::Abs(I) < 180 && (FMath::Abs(I) >= 120 || FMath::Abs(I) <= 20))
                for (int32 X : {-190,190}) Add(X,I+10,390,220,Upright,1);
            Add(I,10,510,400,YAxis,FMath::Abs(I)<=20 ? 7 : 5);
        }
        auto& Brace = Design.Parts.AddDefaulted_GetRef();
        Brace.Id = Design.Parts.Num();
        Brace.Kind = EPart::Module;
        Brace.Spec.Shape = EGHShape::Rod4;
        Brace.Spec.Material = 1;
        if (!Module::Span(Brace,FVector(-130,-160,280),FVector(50,-160,500),
            FVector::UpVector,-FVector::UpVector,FVector::RightVector)) return {};
        Group(Roof);
        return Design;
    }

    static bool Passage(const AGHPlanetCharacter& Pawn,const FTransform& Floor,bool bStair)
    {
        // 按当前玩家真实胶囊尺寸，沿过门和上楼路径连续扫掠。台阶预留一次合法抬脚高度。
        const auto* Body = Pawn.GetCapsuleComponent();
        const auto Shape = FCollisionShape::MakeCapsule(Body->GetScaledCapsuleRadius(),Body->GetScaledCapsuleHalfHeight());
        FCollisionQueryParams Query(SCENE_QUERY_STAT(StockHouse),false,&Pawn);
        const auto Coordinates = GH::Planet::FrameFor(Pawn.GetWorld());
        const auto Clear = [&](FVector From,FVector To)
        {
            // 角色沿真实星球径向站立，房屋却随局部地面倾斜。
            const FVector Up = Coordinates.UpAt(Floor.TransformPosition((From+To)*.5));
            FHitResult Hit;
            if (!Pawn.GetWorld()->SweepSingleByChannel(Hit,Floor.TransformPosition(From),Floor.TransformPosition(To),
                FQuat::FindBetweenNormals(FVector::UpVector,Up),ECC_Pawn,Shape,Query)) return true;
            if (bStair)
                UE_LOG(LogTemp,Display,TEXT("House sweep from=%s to=%s hit=%s position=%s normal=%s penetrating=%d"),
                    *From.ToString(),*To.ToString(),*GetNameSafe(Hit.GetComponent()),
                    *Floor.InverseTransformPosition(Hit.ImpactPoint).ToString(),
                    *Floor.InverseTransformVectorNoScale(Hit.ImpactNormal).ToString(),int32(Hit.bStartPenetrating));
            return false;
        };
        const double H = Body->GetScaledCapsuleHalfHeight();
        if (!bStair)
            return Clear({-40,-230,42+H},{-40,30,42+H}) && !Clear({-120,-230,42+H},{-120,30,42+H});
        // 踏面中心到下一阶前缘为 10 cm。沿 45° 走线扫掠时，胶囊底部还需留出球冠与棱角的切线距离。
        const auto GravityAxis = Floor.InverseTransformVectorNoScale(Coordinates.UpAt(Floor.GetLocation()));
        const double Radius = Body->GetScaledCapsuleRadius();
        const double Lift = 10.+Radius*(FMath::Sqrt(2.)-1.)+(H-Radius)*FMath::Abs(GravityAxis.Y)+2.;
        if (Pawn.GetCharacterMovement()->MaxStepHeight < Lift) return false;
        for (int32 I=0; I<11; ++I)
        {
            const double Y = -100.+I*20;
            const double Z = 60.+I*20+H+Lift;
            if (!Clear({90,Y,Z},{90,Y+20,Z+20})) return false;
        }
        const double Top = 280.+H+Lift;
        return Clear({90,120,Top},{90,140,Top}) && Clear({90,140,Top},{0,140,Top});
    }
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FGHStockHouseFullTest,"GalaxyHaven.Network",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

void FGHStockHouseFullTest::GetTests(TArray<FString>& Names,TArray<FString>& Commands) const
{
    Names.Add(TEXT("StockHouseFull"));
    Names.Add(TEXT("StockHouseCraft"));
    Commands = Names;
}

bool FGHStockHouseFullTest::RunTest(const FString& Scenario)
{
    using namespace GH::Building;
    struct FRun
    {
        FBlueprintDesign Design = HouseTest::House();
        double Begin = FPlatformTime::Seconds(), Next = 0.;
        FString Frames;
        int32 Step = 0, Upload = 0, Attempts = 0, Operation = 0;
        bool bBuilder = false, bCraft = false, bStarted = false, bPeerUp = false, bOpened = false;
        int32 Request = 0, Made = 0, Harvested = 0, Goal = 0;
        double GoalSince = 0.;
        bool bLookDown = false;
        int32 Lintel = INDEX_NONE, Seen = 1, Wood = 0, BeforeRepair = 0;
        TArray<FVector> Route;
        FString Case;
        TArray<int32> Expected;
        EPlacement Status = EPlacement::Miss;
    };
    auto Run = MakeShared<FRun>();
    Run->Case = Scenario;
    Run->bCraft = Scenario == TEXT("StockHouseCraft");
    if (Run->bCraft)
        for (auto& P : Run->Design.Parts) P.Spec.Material = 1;
    FParse::Value(FCommandLine::Get(),TEXT("GHBuildFrames="),Run->Frames);
    if (!TestTrue(TEXT("完整双层房屋应有 265 件"),Run->Design.Parts.Num()==265)) return false;
    const auto Layout = ValidateBlueprint(Run->Design);
    if (!TestTrue(*FString::Printf(TEXT("整屋组合合法，状态 %d"),int32(Layout)),Layout == EPlacement::Ready))
        return false;
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,Run]
    {
        const double Now = FPlatformTime::Seconds();
        const auto Fail = [&](const TCHAR* Detail)
        {
            AddError(FString::Printf(TEXT("整屋验证失败，步骤 %d，候选 %d，状态 %d，%s"),
                Run->Step,Run->Attempts,int32(Run->Status),Detail));
            return true;
        };
        if (Now-Run->Begin>170.) return Fail(*FString::Printf(TEXT("超时，已采 %d 次，制作 %d 根，路线第 %d 点"),Run->Harvested,Run->Made,Run->Goal));
        if (Now<Run->Next || FScreenshotRequest::IsScreenshotRequested()) return false;
        auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
        auto* Bag = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
        auto* Library = PC ? PC->FindComponentByClass<UGHBlueprintComponent>() : nullptr;
        const auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        const auto View = GH::SlateTests::PlanetView();
        if (!Pawn || !Bag || !Bag->GetSnapshot().Revision || !State || !State->Planet().Structures().IsReady() ||
            !View || !View->Camera.OnSurface() || !Pawn->GetPlayerState() || !Library ||
            (Run->Step < 4 && !Pawn->GetCharacterMovement()->IsMovingOnGround())) return false;
        AGHPlanetCharacter* Peer = nullptr;
        for (auto* P : TActorRange<AGHPlanetCharacter>(World))
            if (P->GetLocalRole() == ROLE_SimulatedProxy) Peer = P;
        if (!Run->Step)
        {
            if (!Peer || !Peer->GetPlayerState()) return false;
            Run->bBuilder = Pawn->GetPlayerState()->GetPlayerId() < Peer->GetPlayerState()->GetPlayerId();
        }
        const bool bBuild = Run->bBuilder;
        const int32 Total = Run->Design.Parts.Num();
        const auto& Stock = Bag->GetSnapshot().Stock;
        const auto& Parts = State->Planet().Structures().Pieces();
        if (!Run->Step)
        {
            const auto& Inv = Bag->GetSnapshot();
            if (Run->bCraft && !Run->bStarted)
            {
                if (Inv.Quantity(GH::Inventory::Wood)!=5 || Inv.bFreeTerrain ||
                    Stock.ContainsByPredicate([](int32 Amount){ return Amount != 0; }))
                    return Fail(TEXT("采集加工必须从 5 木料、零成品开始"));
                Run->bStarted = true;
            }
            if (!bBuild) { Run->Expected = Stock; Run->Step = 3; return false; }
            if (Run->bCraft)
            {
                auto* Journey = PC->FindComponentByClass<UGHJourney>();
                if (!Journey) return false;
                const auto& Journal = Journey->State();
                if (Run->Request)
                {
                    const auto& Receipt = Journey->Last();
                    if (Receipt.Id!=Run->Request || Journal.Revision<Receipt.Revision ||
                        Inv.Revision<Receipt.Inventory || Inv.Layout.Version<Receipt.Layout) return false;
                    Run->Request = 0;
                    if (Receipt.Result!=EGHResult::Success)
                    {
                        if (Receipt.Result==EGHResult::Busy || Receipt.Result==EGHResult::Stale ||
                            Receipt.Result==EGHResult::Cooldown || Receipt.Result==EGHResult::Depleted)
                        {
                            Run->Next = Now+.25;
                            return false;
                        }
                        return Fail(*FString::Printf(TEXT("营地拒绝，操作 %d，结果 %d"),int32(Receipt.Action),int32(Receipt.Result)));
                    }
                    if (Receipt.Action == EGHAction::Open) Run->bOpened = true;
                    if (Receipt.Action == EGHAction::Harvest) ++Run->Harvested;
                    if (Receipt.Action == EGHAction::StockCraft) Run->Made += Journey->LastRequest().Stock.Count;
                }
                if (!IsValid(Journal.Camp))
                {
                    if (Run->bOpened) return false;
                    Run->Request = Journey->Send(EGHAction::Open);
                    Run->Next = Now+.25;
                    return false;
                }
                // 按组合实际使用的四档逐批加工。只有生产营地的成功回执才计入用量。
                for (const auto& Def : Module::Catalog())
                {
                    int32 Need = -Inv.StockCount(1,Def.Shape);
                    for (const auto& P : Run->Design.Parts) Need += int32(P.Spec.Shape == Def.Shape);
                    if (Need <= 0) continue;
                    const auto Quote = Inv.QuoteStockCraft(1, Def.Shape, Need, GH::Players::PendingGrants(Journal));
                    const int32 Count = FMath::Min(Need, Quote.Maximum);
                    if (Count > 0) Run->Request = Journey->SendStockCraft(1,Def.Shape,Count);
                    else if (Journal.Camp->Wood > 0) Run->Request = Journey->Send(EGHAction::Harvest);
                    Run->Next = Now+.15;
                    return false;
                }
                if (Run->Made != Total || !Run->Harvested) return Fail(TEXT("开工前未按实际采集和加工数量备料"));
                UE_LOG(LogTemp,Display,TEXT("StockHouseCraft harvested=%d crafted=%d woodLeft=%d"),
                    Run->Harvested,Run->Made,Inv.Quantity(GH::Inventory::Wood));
            }
            Run->Expected = Stock;
            Run->Upload = Library->Register(Run->Design);
            if (!Run->Upload) return Fail(TEXT("登记失败"));
            Run->Step = 1;
            return false;
        }
        if (Run->Step == 1)
        {
            if (Library->Completed()<Run->Upload) return false;
            Run->Status = Library->Result();
            if (Run->Status != EPlacement::Ready) return Fail(TEXT("专服拒绝设计"));
            Run->Step = 2;
        }
        if (Run->Step == 2)
        {
            const auto Up = Pawn->GetActorUpVector();
            const auto Eye = Pawn->GetActorLocation()+Up*50.;
            const FVector Forward = FRotationMatrix::MakeFromZX(Up,FMath::Abs(Up.Z)<.99 ?
                FVector::UpVector : FVector::ForwardVector).GetUnitAxis(EAxis::Y);
            for (int32 I=0; I<3; ++I)
            {
                if (Run->Attempts >= 384) return Fail(TEXT("附近无可放置的完整房屋选址"));
                const int32 N = Run->Attempts++;
                const int32 Angle = N/12;
                const auto Offset = Forward.RotateAngleAxis(((Angle+1)/2)*(Angle%2==0 ? 11.25 : -11.25),Up)*(340.+(N%12)*40.);
                // 先量出当地地面高度，再从玩家肩部瞄准；仍须经过正式射线和逐件可达性检查。
                FHitResult Site;
                const auto At = Pawn->GetActorLocation()+Offset;
                if (!World->LineTraceSingleByObjectType(Site,At+Up*350.,At-Up*500.,
                    FCollisionObjectQueryParams(ECC_WorldStatic),FCollisionQueryParams(SCENE_QUERY_STAT(HouseSite),true))) continue;
                const auto Aim = (Site.ImpactPoint-Eye).GetSafeNormal();
                FGHBuildRequest Request;
                FConstructionPlan Plan;
                Run->Status = Library->Preview(Eye,Aim,(N+3)%4,false,Plan,Request);
                if (Run->Status != EPlacement::Ready || Plan.bRisk)
                {
                    if (N<12 || N%12==0 || Plan.bRisk) UE_LOG(LogTemp,Display,TEXT("House site=%d status=%d risk=%d skipped=%d shortage=%d"),
                        N,int32(Run->Status),int32(Plan.bRisk),Plan.SkippedCount,Plan.Shortage);
                    continue;
                }
                if (Plan.Added.Num()!=Total) return Fail(TEXT("大组合被拆开"));
                const auto Base = HouseTest::HouseFrame(Plan.Added);
                const auto Vertical = Base.InverseTransformVectorNoScale(State->Planet().Frame().UpAt(Base.GetLocation()));
                // 选择楼梯走向平缓的地点，避免 45° 梯段叠加纵坡后超过角色的可行走角度。
                if (FMath::Abs(Vertical.Y)>.1 || FMath::Abs(Vertical.X)>.4) continue;
                // 结构能落地不保证迎门一侧能走上去。检查门外地面，仍由两个角色分别实走。
                const FVector Door = Base.TransformPosition(FVector(-40,-225,40));
                const FVector Axis = Base.GetUnitAxis(EAxis::Z);
                FHitResult Approach;
                if (!World->LineTraceSingleByObjectType(Approach,Door+Axis*100.,Door-Axis*200.,
                    FCollisionObjectQueryParams(ECC_WorldStatic),FCollisionQueryParams(SCENE_QUERY_STAT(HouseEntry),true))) continue;
                const double StepHeight = (Door-Approach.ImpactPoint).Dot(Axis);
                if (StepHeight > Pawn->GetCharacterMovement()->MaxStepHeight || StepHeight < 0.) continue;
                // 将两人都留在门前，避免第一人绕屋时被等待中的队友挡住。
                if (!Peer) return false;
                const auto Start = Base.InverseTransformPosition(Pawn->GetActorLocation());
                const auto Wait = Base.InverseTransformPosition(Peer->GetActorLocation());
                if (Start.Y > -320. || Wait.Y > -320.) continue;
                const auto Flat = [](FVector P){ return FVector(P.X,P.Y,0.); };
                if (FMath::PointDistToSegment(Flat(Wait),Flat(Start),FVector(-40,-270,0)) < 100.) continue;
                UE_LOG(LogTemp,Display,TEXT("House site=%d localUp=%s entry=%.2f"),N,*Vertical.ToString(),StepHeight);
                for (const auto& Part : Plan.Added)
                    --Run->Expected[GH::Stock::Index(Part.Spec.Material,Part.Spec.Shape)];
                View->Camera.Heading = Offset.GetSafeNormal();
                View->Camera.Elevation = 5.;
                View->Camera.TargetDistance = 760.;
                Run->Operation = View->SubmitPlacement(Request);
                if (!Run->Operation) return Fail(TEXT("无法提交"));
                Run->Step = 3;
                return false;
            }
            return false;
        }
        if (Run->Step == 3)
        {
            if (View->Placements.Pending()) return false;
            if (bBuild && Pawn->Construction().GetBuildReply().Operation == Run->Operation &&
                Pawn->Construction().GetBuildReply().Result != EPlacement::Ready) return Fail(TEXT("专服未接受整屋"));
            if (!State->Planet().Structures().Revision()) return false;
            if (State->Planet().Structures().Revision()!=1 || Parts.Num()!=Total || Stock!=Run->Expected)
                return Fail(TEXT("一次提交后的成员数、场景版本或私人库存不符"));
            const auto Local = HouseTest::HouseLocal(Parts);
            int32 FloorCount = 0;
            for (const auto& P : Parts)
            {
                if (!P.Fixed() || !P.Body.IsValid() || P.Kind!=EPart::Module || P.AssemblyPath.IsEmpty())
                    return Fail(TEXT("成员、碰撞或组合身份缺失"));
                const auto At = Local.InverseTransformPosition(FVector(P.LocalCm)+P.SubCm);
                if (FMath::IsNearlyEqual(At.Z,30.,.01) && P.Spec.Shape==EGHShape::Rod4) ++FloorCount;
            }
            if (FloorCount!=20) return Fail(TEXT("4 × 4 m 地板缺件"));
            if (!NetworkChecks::StaticScene(*State,Total)) return Fail(TEXT("整屋外观与逐件几何或碰撞不符"));
            if (!HouseTest::CheckWindow(Parts)) return Fail(TEXT("现场左窗框保存回读后与复用的右窗不符"));
            const auto Lintel = Local.TransformPosition(FVector(-90,-180,250));
            Run->Lintel = Parts.IndexOfByPredicate([Lintel](const FPiece& P)
                { return (FVector(P.LocalCm)+P.SubCm).Equals(Lintel,.01) && P.Spec.Shape==EGHShape::Cube && P.Spec.Material==1; });
            if (Run->Lintel==INDEX_NONE) return Fail(TEXT("缺少门楣短料"));
            Run->BeforeRepair = Bag->GetSnapshot().Revision;
            Run->Wood = Bag->GetSnapshot().Quantity(GH::Inventory::Wood);
            Run->Operation = 0;
            const auto Base = HouseTest::HouseFrame(Parts);
            if (!HouseTest::Passage(*Pawn,Base,false)) return Fail(TEXT("门洞或墙壁碰撞错误"));
            if (!HouseTest::Passage(*Pawn,Base,true)) return Fail(TEXT("楼梯口胶囊扫掠受阻"));
            Run->Step = 4;
            Run->Next = Now + 1.;
            return false;
        }
        if (Parts.Num()<Total || ((Run->Step<6 || Run->bCraft) &&
            (State->Planet().Structures().Revision()!=1 || Parts.Num()!=Total || Stock!=Run->Expected)))
            return Fail(TEXT("落地后出现二次扣费或异常坍塌"));
        const auto Base = HouseTest::HouseFrame(Parts);
        const FVector Here = Base.InverseTransformPosition(Pawn->GetActorLocation());
        const double Feet = Here.Z-Pawn->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
        const FVector Other = Peer ? Base.InverseTransformPosition(Peer->GetActorLocation()) : FVector::ZeroVector;
        if (Peer && FMath::Abs(Other.X)<60. && Other.Y>95. && Other.Y<180. && Other.Z>335.) Run->bPeerUp = true;
        const bool bPeerReturned = Peer && Run->bPeerUp && Other.Y < -260. && FMath::Abs(Other.X)>85.;
        if (Run->Step == 4)
        {
            if (bBuild && !Run->Frames.IsEmpty())
                FScreenshotRequest::RequestScreenshot(Run->Frames+TEXT("-house.png"),true,false);
            Run->Step = 5;
            return false;
        }
        if (Run->Step == 5 && Run->Route.IsEmpty())
        {
            // 两人通过复制角色观察彼此上楼和返回，避免同时挤在 1 m 的楼梯上。
            if (!bBuild && !bPeerReturned) return false;
            View->Camera.TargetDistance = 45.;
            View->Camera.Elevation = -8.;
            auto& Route = Run->Route;
            const double Side = Here.X >= 0. ? 290. : -290.;
            if (Here.Y > -250.)
            {
                if (Here.Y > 230.) Route.Add(FVector(Side,290.,0.));
                else Route.Add(FVector(Side,Here.Y,0.));
                Route.Add(FVector(Side,-285.,0.));
            }
            Route.Add(FVector(-40.,-270.,0.));
            Route.Add(FVector(-40.,-160.,40.));
            Route.Add(FVector(90.,-160.,40.));
            Route.Add(FVector(90.,138.,280.));
            Route.Add(FVector(0.,138.,280.));
            Route.Add(FVector(90.,138.,280.));
            Route.Add(FVector(90.,-160.,40.));
            Route.Add(FVector(-40.,-160.,40.));
            Route.Add(FVector(-40.,-260.,0.));
            Route.Add(FVector(bBuild ? 155. : -155.,-305.,0.));
            Run->GoalSince = Now;
        }
        if (Run->Step == 5)
        {
            const FVector Target = Run->Route[Run->Goal];
            const FVector Delta(Target.X-Here.X,Target.Y-Here.Y,0.);
            auto* Motion = Pawn->GetCharacterMovement();
            const bool bLevel = !Target.Z || FMath::Abs(Feet-Target.Z)<14.;
            if (Now-Run->GoalSince > 12.)
                return Fail(*FString::Printf(TEXT("通行卡住，玩家 %d，路线 %d，目标 %s，实际 %s，脚高 %.1f，速度 %s，移动模式 %d"),
                    bBuild ? 1 : 2,Run->Goal,*Target.ToString(),*Here.ToString(),Feet,*Pawn->GetVelocity().ToString(),
                    int32(Motion->MovementMode)));
            if (Delta.Size()<8. && Motion->IsMovingOnGround() && bLevel)
            {
                if (Target.Z==280. && !Target.X && bBuild && !Run->Frames.IsEmpty() && !Run->bLookDown)
                {
                    // 从二层平台回望梯井，用正常贴身镜头避免人物背包遮住楼梯。
                    View->Camera.Heading = Base.TransformVectorNoScale(FVector(.44,-1.,0.)).GetSafeNormal();
                    View->Camera.Elevation = -42.;
                    Run->bLookDown = true;
                    Run->Next = Now+.4;
                    return false;
                }
                UE_LOG(LogTemp,Display,TEXT("House walk player=%d waypoint=%d local=%s feet=%.1f"),
                    bBuild ? 1 : 2,Run->Goal,*Here.ToString(),Feet);
                if (Target.Z==280. && !Target.X)
                {
                    Run->Next = Now+1.;
                    if (bBuild && !Run->Frames.IsEmpty())
                        FScreenshotRequest::RequestScreenshot(Run->Frames+TEXT("-upstairs.png"),true,false);
                }
                if (++Run->Goal==Run->Route.Num())
                {
                    Run->Step = 6;
                    Run->Next = Now+.8;
                }
                Run->GoalSince = Now;
                return false;
            }
            // 仅向生产角色移动组件提供方向和输入幅度。门槛、爬阶、落地、网络校正全部使用正常游戏逻辑。
            FVector Direction = Delta;
            if (Run->Goal && Target.X==90. && Run->Route[Run->Goal-1].X==90. && Target.Z!=Run->Route[Run->Goal-1].Z)
            {
                // 沿楼梯走线看前方约一级半，及时修正斜面上抬脚时的横向位移。
                Direction.Y = FMath::Clamp(Delta.Y,-30.,30.);
                const double Rise = FMath::Abs(Direction.Y);
                Direction.Z = FMath::Clamp(Target.Z-Feet,-Rise,Rise);
            }
            const FVector WorldDelta = Base.TransformVectorNoScale(Direction);
            const FVector Along = FVector::VectorPlaneProject(WorldDelta,-Motion->GetGravityDirection());
            const double Speed = FMath::Clamp(Delta.Size()*3.,30.,165.);
            const double Strength = FMath::Min(1.,Speed/FMath::Max(1.,double(Motion->GetMaxSpeed())));
            if (!Along.IsNearlyZero())
            {
                const auto Forward = Along.GetSafeNormal();
                View->Camera.Heading = Forward;
                Pawn->AddMovementInput(Forward,float(Strength));
            }
            return false;
        }
        if (bBuild && !bPeerReturned) return false;
        // 两人走完全程后，二号从门外拆补一块短料。一号确认看见真实空缺后才发出补回信号。
        if (!Run->bCraft)
        {
            if (!Peer) return false;
            const int32 Rev = State->Planet().Structures().Revision();
            const auto& Inv = Bag->GetSnapshot();
            const auto& Old = Parts[Run->Lintel];
            if (Run->Operation)
            {
                const auto& Reply = Pawn->Construction().GetBuildReply();
                if (Reply.Operation!=Run->Operation) return false;
                if (Reply.Result!=EPlacement::Ready || Reply.Revision!=Run->Seen+1 ||
                    Reply.PieceId!=(Run->Seen==1 ? Old.Id : Total+1))
                    return Fail(*FString::Printf(TEXT("门楣操作拒绝，结果 %d 版本 %d 件 %d"),
                        int32(Reply.Result),Reply.Revision,Reply.PieceId));
                if (Rev<Reply.Revision || Inv.Revision<Reply.InventoryRevision) return false;
                Run->Operation = 0;
            }
            if (Rev<Run->Seen || Rev>Run->Seen+1 || Rev>3 || Parts.Num()!=Total+int32(Rev==3))
                return Fail(TEXT("门楣拆补版本或记录总数不符"));
            if (Rev!=Run->Seen)
            {
                if (!Old.bRemoved || Old.Body.IsValid()) return Fail(TEXT("拆下的旧门楣仍有实体"));
                if (!NetworkChecks::StaticScene(*State,Parts.Num()-1)) return Fail(TEXT("门楣拆补后外观或碰撞未同步"));
                for (const auto& P : Parts)
                    if (P.Id!=Old.Id && (!P.Fixed() || !P.Body.IsValid()))
                        return Fail(TEXT("拆门楣造成其他零件脱落"));
                if (Rev==3)
                {
                    const auto& Restored = Parts.Last();
                    if (Restored.Spec!=Old.Spec || !Restored.Pose().Equals(Old.Pose(),.01) ||
                        !HouseTest::Passage(*Pawn,Base,false)) return Fail(TEXT("补回后姿态、用料或通行发生变化"));
                    if (!bBuild) --Run->Expected[GH::Stock::Index(1,EGHShape::Cube)];
                }
                Run->Seen = Rev;
            }
            if (Stock!=Run->Expected || Inv.Quantity(GH::Inventory::Wood)!=Run->Wood+int32(!bBuild && Rev>=2) ||
                Inv.Revision!=Run->BeforeRepair+(bBuild ? 0 : Rev-1)) return Fail(TEXT("拆补返料、扣费或私人库存版本错误"));
            if (Rev<3)
            {
                const auto Signal = Rev==2 ? GH::Pack::EEntry::Tunnel : GH::Pack::EEntry::Empty;
                if (bBuild)
                {
                    if (Pawn->Hands().HeldEntry()!=uint8(Signal)) Pawn->Hands().EquipEntry(Signal);
                    return false;
                }
                if (Peer->Hands().HeldEntry()!=uint8(Signal)) return false;
                FGHBuildRequest Intent, Request;
                FConstructionPlan Plan;
                Intent.Action = Rev==1 ? EGHBuildAction::Dismantle : EGHBuildAction::Place;
                Intent.Eye = Pawn->GetActorLocation()+Pawn->GetActorUpVector()*50.;
                const FVector Face = Rev==1 ? FVector(-90,-190,250) : FVector(-90,-180,260);
                Intent.Aim = (Base.TransformPosition(Face)-Intent.Eye).GetSafeNormal();
                Intent.Spec = Old.Spec;
                if (Rev==2)
                {
                    Intent.Twist = Module::Orientation(Old);
                    Intent.Grip.bManual = true; // 门楣短料只有一格，抓点就是局部中心。
                }
                Run->Status = Pawn->Construction().PreviewStock(Intent,Plan,Request);
                if (Run->Status!=EPlacement::Ready || Plan.bRisk ||
                    (Rev==1 && (Request.TargetId!=Old.Id || Plan.Retired.Num()!=1 || Plan.Retired[0]!=Run->Lintel)) ||
                    (Rev==2 && (Plan.Added.Num()!=1 || !Plan.Added[0].Pose().Equals(Old.Pose(),.01))))
                    return Fail(*FString::Printf(TEXT("门楣预览失败，版本 %d 目标 %d 命中 %s 风险 %d"),
                        Rev,Request.TargetId,*Base.InverseTransformPosition(Request.Hit).ToString(),int32(Plan.bRisk)));
                Run->Operation = Pawn->Construction().SubmitBuild(Request);
                if (!Run->Operation) return Fail(TEXT("门楣请求未发出"));
                return false;
            }
        }
        UE_LOG(LogTemp,Display,TEXT("Network%s OK player=%d rev=%d parts=%d paid=%d floor=20 door=1 stair=1 walk=1 return=1 window=14 replaced=%d"),
            *Run->Case,bBuild ? 1 : 2,State->Planet().Structures().Revision(),Parts.Num(),bBuild ? Total : int32(!Run->bCraft),int32(!Run->bCraft));
        return true;
    }));
    return true;
}
#endif
