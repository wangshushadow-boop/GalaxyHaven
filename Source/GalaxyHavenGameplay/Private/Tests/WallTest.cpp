#include "Building/GHWall.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHHomeBuilding.h"
#include "Misc/AutomationTest.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHWallTest, "GalaxyHaven.GameTools.Wall",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHWallTest::RunTest(const FString&)
{
    using namespace GH::Building::Wall;
    GH::Building::FPiece WallPiece;
    WallPiece.Kind = GH::Building::EPart::Wall;
    const auto FullBoxes = Boxes({});
    TestTrue(TEXT("原墙的接头、质量和碰撞尺寸不变"), Valid({}) && Base({}) && Top({}) &&
        Fraction({}) == 1. && Centroid({}).IsZero() && FullBoxes.Num() == 1 &&
        FullBoxes[0].Center.IsZero() && FullBoxes[0].Extent.Equals(WallPiece.Extent()));

    // 用每个格心独立检查覆盖次数，实心格恰有一个盒子，挖掉的格子必须没有。
    const auto Covered = [](const TArray<uint8>& Cells)
    {
        if (Cells.Num() != Count) return false;
        const auto Parts = Boxes(Cells);
        double Area = 0.;
        for (const auto& Box : Parts)
        {
            if (Box.Center.X != 0. || Box.Extent.X != 10. || Box.Extent.Y <= 0. || Box.Extent.Z <= 0.) return false;
            Area += 4. * Box.Extent.Y * Box.Extent.Z;
        }
        for (int32 I = 0; I < Count; ++I)
        {
            const double Y = (I % Columns - 17.5) * CellWidth;
            const double Z = (I / Columns + .5) * CellHeight - 130.;
            int32 Hits = 0;
            for (const auto& Box : Parts)
                if (FMath::Abs(Y - Box.Center.Y) < Box.Extent.Y && FMath::Abs(Z - Box.Center.Z) < Box.Extent.Z)
                    ++Hits;
            if (Hits != Cells[I]) return false;
        }
        return FMath::IsNearlyEqual(Area, 400. * 260. * Fraction(Cells), 1.e-6);
    };

    TArray<uint8> Changed;
    TArray<TArray<uint8>> Parts;
    const auto Reject = [&](const TCHAR* Label, const TArray<uint8>& Cells, FVector A, FVector B, EStroke Stroke)
    {
        const auto Before = Cells;
        const auto PreviousChange = Changed;
        const auto PreviousParts = Parts;
        TestTrue(Label, !Edit(Cells, A, B, Stroke, Changed, Parts) &&
            Cells == Before && Changed == PreviousChange && Parts == PreviousParts);
    };

    const FVector Foot(10,0,-120), Head(-10,0,40);
    if (!TestTrue(TEXT("一次连续扫掠打开门洞，保留顶部连接"),
        Edit({}, Foot, Head, EStroke::Cut, Changed, Parts) && Parts.Num() == 1 && Valid(Parts[0]) &&
        Changed.Num() == Count && Parts[0].Num() == Count)) return false;
    const auto Door = Parts[0];
    const auto Hole = Changed;
    TestTrue(TEXT("门洞从底边到肩高贯通，保留墙脚和梁接头"), Base(Door) && Top(Door) &&
        FMath::IsNearlyEqual(Fraction(Hole), 64. / OriginalCount) &&
        FMath::IsNearlyEqual(Fraction(Door), 196. / OriginalCount) && Covered(Door) && Covered(Hole));
    bool bClear = true;
    for (int32 Row = 0; Row < 10; ++Row)
        for (int32 Col = 15; Col <= 20; ++Col)
            if (Door[Row * Columns + Col] || !Hole[Row * Columns + Col]) bClear = false;
    TestTrue(TEXT("门内至少六列十行无阻挡"), bClear);
    Reject(TEXT("重复挖洞没有变化"), Door, Foot, Head, EStroke::Cut);
    Reject(TEXT("完整墙不再填充"), {}, Foot, Head, EStroke::Patch);
    TestTrue(TEXT("反向从墙另一侧补洞只填入缺失格"),
        Edit(Door, FVector(10,0,40), FVector(10,0,-120), EStroke::Patch, Changed, Parts) &&
        Changed == Hole && Parts.Num() == 1 && Valid(Parts[0]) && Fraction(Parts[0]) == 1. &&
        Boxes(Parts[0]).Num() == 1 && Covered(Parts[0]));

    const FVector Left(0,-200,0), Right(0,200,0);
    if (!TestTrue(TEXT("跨块横切得到上下两片"),
        Edit({}, Left, Right, EStroke::Cut, Changed, Parts) && Parts.Num() == 2 && Valid(Parts[0]) && Valid(Parts[1])))
        return false;
    TestTrue(TEXT("下片连地基，上片保留顶接头，形心与切除量正确"),
        Base(Parts[0]) && !Top(Parts[0]) && !Base(Parts[1]) && Top(Parts[1]) &&
        Centroid(Parts[0]).Equals(FVector(0,0,-90)) && Centroid(Parts[1]).Equals(FVector(0,0,90)) &&
        FMath::IsNearlyEqual(Fraction(Changed), 100. / OriginalCount) && Boxes(Parts[0]).Num() == 1 && Boxes(Parts[1]).Num() == 1 &&
        Covered(Parts[0]) && Covered(Parts[1]));
    if (!TestTrue(TEXT("横切门洞剩下两脚和一片顶部，重复穿过空格不计变化"),
        Edit(Door, Left, Right, EStroke::Cut, Changed, Parts) && Parts.Num() == 3 &&
        FMath::IsNearlyEqual(Fraction(Changed), 70. / OriginalCount) && Covered(Changed))) return false;
    auto Sum = Changed;
    for (const auto& Part : Parts)
    {
        if (!TestTrue(TEXT("各片独立连通且盒子严密覆盖"), Valid(Part) && Covered(Part))) return false;
        for (int32 I = 0; I < Count; ++I) Sum[I] += Part[I];
    }
    TestTrue(TEXT("移交的格和切掉的格各只出现一次"), Sum == Door);

    const FVector Bottom(0,0,-130), Ceiling(0,0,130);
    if (!TestTrue(TEXT("竖切留下左右两个有地基的静态墙片"),
        Edit({}, Bottom, Ceiling, EStroke::Cut, Changed, Parts) && Parts.Num() == 2 &&
        Valid(Parts[0]) && Valid(Parts[1]) && Base(Parts[0]) && Base(Parts[1]))) return false;
    auto Sides = Parts[0];
    for (int32 I = 0; I < Count; ++I) Sides[I] |= Parts[1][I];
    const auto Gap = Changed;
    const auto RightSide = Parts[1];
    const FVector ExtendLeft(0,-40,0);
    TestTrue(TEXT("只修左侧可保持两片，右墙形状不变"), !Valid(Sides) &&
        Edit(Sides, ExtendLeft, ExtendLeft, EStroke::Patch, Changed, Parts) && Parts.Num() == 2 &&
        Valid(Parts[0]) && Parts[1] == RightSide);
    TestTrue(TEXT("修补两片间的缺口可恢复一整面墙"),
        Edit(Sides, Bottom, Ceiling, EStroke::Patch, Changed, Parts) && Changed == Gap &&
        Parts.Num() == 1 && Valid(Parts[0]) && Fraction(Parts[0]) == 1.);
    TestTrue(TEXT("可在同墙多片并集上横切"), Edit(Sides, Left, Right, EStroke::Cut, Changed, Parts) &&
        Parts.Num() == 4 && FMath::IsNearlyEqual(Fraction(Changed), 70. / OriginalCount));

    TArray<uint8> BottomCell;
    BottomCell.Init(0, Count);
    BottomCell[Columns / 2] = 1;
    const FVector Edge(0,10,-65), Outside(0,10,-64.999);
    TestTrue(TEXT("单点恰好相距五十五厘米也命中底边一格"),
        Edit(BottomCell, Edge, Edge, EStroke::Cut, Changed, Parts) && Changed == BottomCell && Parts.IsEmpty());
    Reject(TEXT("略超半径不命中"), BottomCell, Outside, Outside, EStroke::Cut);
    FVector Bad = Foot;
    Bad.Y = std::numeric_limits<double>::infinity();
    Reject(TEXT("拒绝非有限端点"), {}, Head, Bad, EStroke::Cut);
    Reject(TEXT("材料数组太短"), {1}, Foot, Head, EStroke::Cut);
    TArray<uint8> Cells;
    Cells.Init(0, Count);
    TestTrue(TEXT("无格残片不属于有效构件"), !Valid(Cells) && Boxes(Cells).IsEmpty());
    Reject(TEXT("补洞不能从零格重建新墙"), Cells, Foot, Head, EStroke::Patch);
    Cells[8] = 2;
    Reject(TEXT("拒绝非二值材料"), Cells, Foot, Head, EStroke::Cut);
    Cells[8] = Cells[Columns + 9] = 1;
    TestFalse(TEXT("仅角点接触不能当作同一片"), Valid(Cells));
    Reject(TEXT("多片并集上补洞也不能新增悬空岛"), Cells, Left, Right, EStroke::Patch);
    Cells[Columns + 9] = 0;
    Reject(TEXT("补洞不能凭空新增悬空岛"), Cells, Head, Head, EStroke::Patch);
    const FVector Corner(0,-200,-130);
    TestTrue(TEXT("切掉最后一格，允许没有剩余片段"), Valid(Cells) && Base(Cells) &&
        Edit(Cells, Corner, Corner, EStroke::Cut, Changed, Parts) && Changed == Cells && Parts.IsEmpty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHWallStrokeTest, "GalaxyHaven.GameTools.WallStroke",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHWallStrokeTest::RunTest(const FString&)
{
    using namespace GH::Building::Wall;
    const auto At = [](int32 Col, int32 Row) { return CellCenter(Row * Columns + Col); };
    TArray<uint8> Blank;
    Blank.Init(0, Count);
    auto Initial = Blank;
    for (int32 Row = 0; Row <= 12; ++Row)
        for (int32 Col = 8; Col <= 27; ++Col)
            Initial[Row * Columns + Col] = 1;
    bool bOriginal = !Original(-1) && !Original(Count);
    for (int32 I = 0; I < Count; ++I) bOriginal &= Original(I) == (Initial[I] != 0);
    TestTrue(TEXT("扩展范围沿用原墙原点、尺寸和质量"), bOriginal && Count == 756 && OriginalCount == 260 &&
        ChunkSize == 8 && Valid(Initial) && Base(Initial) && Top(Initial) && Fraction(Initial) == 1. &&
        At(17,6).Equals(FVector(0,-10,0)) && At(18,6).Equals(FVector(0,10,0)) &&
        At(8,6).Equals(FVector(0,-190,0)) && At(27,6).Equals(FVector(0,190,0)) &&
        At(35,20).Equals(FVector(0,350,280)) &&
        Centroid(Initial).IsNearlyZero() && Boxes(Initial).Num() == 1);
    TestTrue(TEXT("只有铺设、填充和补墙新增材料"), Adds(EStroke::Line) && Adds(EStroke::Fill) &&
        Adds(EStroke::Patch) && !Adds(EStroke::Cut) && !Adds(EStroke::Erase));

    TArray<uint8> Changed;
    TArray<TArray<uint8>> Parts;
    const auto Reject = [&](const TCHAR* Label, const TArray<uint8>& Before, FVector A, FVector B, EStroke Stroke)
    {
        const auto Saved = Before;
        const auto Previous = Parts;
        const auto Last = Changed;
        TestTrue(Label, !Edit(Before,A,B,Stroke,Changed,Parts) &&
            Before == Saved && Changed == Last && Parts == Previous);
    };

    // 斜线每次恰好经过格角。角点两侧必须有一个过渡格，不能留下仅角接触的独立片段。
    const FVector Start = At(7,0), End = At(27,20);
    auto Stair = Blank;
    for (int32 Row = 0; Row <= 20; ++Row)
    {
        Stair[Row * Columns + 7 + Row] = 1;
        if (Row < 20) Stair[Row * Columns + 8 + Row] = 1;
    }
    TestTrue(TEXT("全零包络可从地基开始跨块斜铺一格宽的连通路径"),
        Edit(Blank,Start,End,EStroke::Line,Changed,Parts) && Changed == Stair && Parts.Num() == 1 &&
        Parts[0] == Stair && Valid(Stair) && Base(Stair) && !Top(Stair));
    TestTrue(TEXT("斜线反拖经过相同的转角格"),
        Edit(Blank,End,Start,EStroke::Line,Changed,Parts) && Changed == Stair && Parts.Num() == 1 && Parts[0] == Stair);
    Reject(TEXT("拖过同一条线不重复计量"), Stair, Start, End, EStroke::Line);
    Reject(TEXT("左侧地基外点建拒绝"), Blank, At(6,0), At(6,0), EStroke::Line);
    Reject(TEXT("右侧地基外框选拒绝"), Blank, At(28,0), At(35,3), EStroke::Fill);
    Reject(TEXT("离开地基的首笔框选拒绝"), Blank, At(7,1), At(25,2), EStroke::Fill);
    Reject(TEXT("空白地基不能用补墙起笔"), Blank, At(16,0), At(16,0), EStroke::Patch);
    Reject(TEXT("角接触不能从旧墙延伸"), {}, At(28,13), At(28,13), EStroke::Line);
    Reject(TEXT("非法操作不产生局部变化"), {}, Start, End, EStroke(255));
    const FVector Offset = At(27,0) + FVector(20,CellWidth * .49,9.9);
    if (!TestTrue(TEXT("点建量化到地基最右一格，允许从有厚度的表面起笔"),
        Edit(Blank,Offset,Offset,EStroke::Line,Changed,Parts) && Parts.Num() == 1 && Changed[27] &&
        FMath::IsNearlyEqual(Fraction(Changed),1. / OriginalCount))) return false;
    const auto RightFoot = Parts[0];
    TestTrue(TEXT("可从另一处地基向上加独立支撑"),
        Edit(RightFoot,At(8,20),At(8,0),EStroke::Line,Changed,Parts) && Parts.Num() == 2 &&
        Base(Parts[0]) && Base(Parts[1]) && Parts[1] == RightFoot && Valid(Parts[0]));
    Reject(TEXT("补墙不能远离旧墙脚另起一片"), RightFoot, At(9,0), At(9,0), EStroke::Patch);

    // 右侧延伸穿过第 24、32 列的分块边界，重合的墙顶不计入新增量。
    if (!TestTrue(TEXT("从旧墙向右连续铺设至包络末列"),
        Edit({},At(23,12),At(35,12),EStroke::Line,Changed,Parts) && Parts.Num() == 1 &&
        FMath::IsNearlyEqual(Fraction(Changed),8. / OriginalCount) && !Changed[12 * Columns + 24] &&
        FMath::IsNearlyEqual(Fraction(Parts[0]),268. / OriginalCount))) return false;
    const auto Extended = Parts[0];
    auto Steps = Initial;
    for (int32 Col = 28; Col <= 35; ++Col)
    {
        const FVector Point = At(Col,12);
        if (!TestTrue(TEXT("从支撑端逐格点建，每步只增一格"),
            Edit(Steps,Point,Point,EStroke::Line,Changed,Parts) && Parts.Num() == 1 &&
            Changed[12 * Columns + Col] && FMath::IsNearlyEqual(Fraction(Changed),1. / OriginalCount))) return false;
        Steps = Parts[0];
    }
    TestTrue(TEXT("跨块拖建与依次点建得到相同格表"), Steps == Extended);
    TestTrue(TEXT("切墙工具可删延伸格"),
        Edit(Extended,At(35,12),At(35,12),EStroke::Cut,Changed,Parts) &&
        FMath::IsNearlyEqual(Fraction(Changed),3. / OriginalCount));
    Reject(TEXT("补墙扫过满墙边缘也不填扩展格"), {}, At(24,12), At(24,12), EStroke::Patch);

    const FVector A = At(15,0), B = At(25,16);
    if (!TestTrue(TEXT("从地基反向框选包含首尾两格的矩形"),
        Edit(Blank,B,A,EStroke::Fill,Changed,Parts) && Parts.Num() == 1 && Parts[0] == Changed &&
        FMath::IsNearlyEqual(Fraction(Changed),187. / OriginalCount) && Boxes(Changed).Num() == 1)) return false;
    const auto Panel = Parts[0];
    if (!TestTrue(TEXT("交叉方向闭框擦除，留下连通底边"),
        Edit(Panel,At(16,16),At(22,1),EStroke::Erase,Changed,Parts) && Parts.Num() == 1 &&
        FMath::IsNearlyEqual(Fraction(Changed),112. / OriginalCount) && Valid(Parts[0]))) return false;
    const auto Gap = Changed;
    const auto Frame = Parts[0];
    TestTrue(TEXT("框选覆盖旧材料时只回填缺口"),
        Edit(Frame,A,B,EStroke::Fill,Changed,Parts) && Changed == Gap && Parts.Num() == 1 && Parts[0] == Panel);
    Reject(TEXT("重复擦除空区无变化"), Frame, At(22,1), At(16,16), EStroke::Erase);
    const FVector Low(0,-Columns * CellWidth * .5,-130), High(0,Columns * CellWidth * .5,290);
    if (!TestTrue(TEXT("可选中包络两端极限，全部格子合成单盒"),
        Edit(Blank,Low,High,EStroke::Fill,Changed,Parts) && Parts.Num() == 1 &&
        FMath::IsNearlyEqual(Fraction(Changed),double(Count) / OriginalCount) &&
        Boxes(Changed).Num() == 1 && Centroid(Changed).Equals(FVector(0,0,80)))) return false;
    const auto Solid = Parts[0];
    Reject(TEXT("框选超出末列整笔拒绝"), Solid, Low, High + FVector(0,.001,0), EStroke::Erase);
    Reject(TEXT("框选低于首行整笔拒绝"), Blank, Low - FVector(0,0,.001), High, EStroke::Fill);
    Reject(TEXT("铺设超过最高行整笔拒绝"), Blank, Start, High + FVector(0,0,.001), EStroke::Line);
    Reject(TEXT("切割起点越界整笔拒绝"), Solid, Low - FVector(0,.001,0), End, EStroke::Cut);
    TestTrue(TEXT("反向框选可整面清空"), Edit(Solid,High,Low,EStroke::Erase,Changed,Parts) &&
        Changed == Solid && Parts.IsEmpty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHOpeningTest, "GalaxyHaven.GameTools.WallOpenings",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHOpeningTest::RunTest(const FString&)
{
    using namespace GH::Building::Wall;
    TArray<uint8> Changed;
    TArray<TArray<uint8>> Parts;
    const auto Check = [&](EOpening Opening, FVector Aim, int32 Bottom, std::initializer_list<int32> Widths)
    {
        if (!TestTrue(TEXT("预设切除后保留一片连通、落地且有顶的墙"),
            Edit({}, Aim, Aim, EStroke::Cut, Changed, Parts, Opening) && Parts.Num() == 1 &&
            Valid(Parts[0]) && Base(Parts[0]) && Top(Parts[0]))) return;
        for (int32 I = 0; I < Count; ++I)
        {
            const int32 Row = I / Columns - Bottom;
            const int32 Width = Row >= 0 && Row < int32(Widths.size()) ? Widths.begin()[Row] : 0;
            const bool bHole = FMath::Abs(2 * (I % Columns) + 1 - Columns) < Width;
            if (!TestTrue(TEXT("每一行左右对称，实际碰撞材料与预览互补"),
                bool(Changed[I]) == bHole && bool(Parts[0][I]) == (Original(I) && !bHole))) return;
        }
    };
    Check(EOpening::Door, FVector(0,0,90), 0, {8,8,8,8,8,8,8,8,8,8,8});
    Check(EOpening::Arch, FVector(0,0,-90), 0, {8,8,8,8,8,8,8,8,8,8,6,4});
    Check(EOpening::Round, FVector::ZeroVector, 2, {4,6,8,8,8,8,6,4});
    Check(EOpening::Window, FVector(0,0,120), 7, {8,8,8,8,8});
    const FVector Edge(0,160,-120);
    if (!TestTrue(TEXT("边角方窗整体内移且不截断"),
        Edit({}, Edge, Edge, EStroke::Cut, Changed, Parts, EOpening::Window) && Parts.Num() == 1 &&
        Boxes(Changed).Num() == 1 && Boxes(Changed)[0].Extent.Equals(FVector(10,CellWidth * 4,50)) &&
        Centroid(Changed).Equals(FVector(0,5 * CellWidth,-60)))) return false;
    const auto Before = Parts;
    const auto Mask = Changed;
    TestTrue(TEXT("缺料、错误工具、拖动和未知形状不能产生残缺洞口，拒绝时输出不变"),
        !Edit(Before[0], Edge, Edge, EStroke::Cut, Changed, Parts, EOpening::Window) &&
        !Edit({}, Edge, Edge, EStroke::Patch, Changed, Parts, EOpening::Door) &&
        !Edit({}, Edge, FVector::ZeroVector, EStroke::Cut, Changed, Parts, EOpening::Door) &&
        !Edit({}, Edge, Edge, EStroke::Cut, Changed, Parts, EOpening(255)) &&
        Parts == Before && Changed == Mask);
    return true;
}
#endif
