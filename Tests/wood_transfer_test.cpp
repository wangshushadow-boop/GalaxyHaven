#include "Inventory/WoodTransfer.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <limits>

// 采用接近满箱的样例验证部分转移。游戏中新建的箱子为空。
static constexpr std::int32_t InitialChest = 8;

// 无需 UE 的手动验收，同样使用游戏的预览和提交函数。
static void Play()
{
    using namespace GH::Inventory;
    auto Bag = InitialBag;
    auto Chest = InitialChest;
    std::int32_t Revision = 1;
    char Command[32];
    for (;;)
    {
        std::printf("Bag %d/%d    Chest %d/%d    Total %d    Revision %d\n",
                    Bag, Capacity, Chest, Capacity, Bag + Chest, Revision);
        std::printf("[s] Store %d    [t] Take %d    [q] Quit > ",
                    Preview(Bag, Chest, BatchSize), Preview(Chest, Bag, BatchSize));
        std::fflush(stdout);
        if (!std::fgets(Command, sizeof(Command), stdin) || Command[0] == 'q')
        {
            break;
        }
        if (Command[0] != 's' && Command[0] != 't')
        {
            continue;
        }
        const bool Store = Command[0] == 's';
        const int Moved = TryMove(Store ? Bag : Chest, Store ? Chest : Bag, Revision, Revision, BatchSize);
        std::printf("Moved %d\n\n", Moved);
    }
}

int main(int argc, char** argv)
{
    using namespace GH::Inventory;
    int Failures = 0;
    const auto Check = [&](bool Passed, int Line)
    {
        if (!Passed)
        {
            std::fprintf(stderr, "wood_transfer_test.cpp:%d\n", Line);
            ++Failures;
        }
    };

    auto Bag = InitialBag;
    auto Chest = InitialChest;
    std::int32_t Revision = 1;
    Check(Preview(Bag, Chest, BatchSize) == 2, __LINE__);
    Check(TryMove(Bag, Chest, Revision, 1, BatchSize) == 2, __LINE__);
    Check(Bag == 3 && Chest == 10 && Revision == 2, __LINE__);
    Check(TryMove(Bag, Chest, Revision, 2, BatchSize) == 0, __LINE__);
    Check(TryMove(Chest, Bag, Revision, 2, BatchSize) == 3, __LINE__);
    Check(Bag == 6 && Chest == 7 && Revision == 3, __LINE__);

    // 目标再次有空间后重放旧请求也不能重复扣除。
    Check(TryMove(Bag, Chest, Revision, 1, BatchSize) == 0, __LINE__);
    Check(TryMove(Bag, Bag, Revision, 3, 1) == 0, __LINE__);
    Check(Bag == 6 && Chest == 7 && Revision == 3, __LINE__);
    for (auto Version : {0, std::numeric_limits<std::int32_t>::max()})
    {
        Revision = Version;
        Check(TryMove(Bag, Chest, Revision, Version, 1) == 0, __LINE__);
        Check(Bag == 6 && Chest == 7 && Revision == Version, __LINE__);
    }

    // 覆盖所有合法槽位组合及其两侧的非法边界，拒绝操作必须保持状态不变。
    for (int A = -1; A <= Capacity + 1; ++A)
    for (int B = -1; B <= Capacity + 1; ++B)
    for (int N = -1; N <= BatchSize + 1; ++N)
    {
        Bag = A;
        Chest = B;
        Revision = 1;
        const bool Valid = A > 0 && A <= Capacity && B >= 0 && B < Capacity && N > 0 && N <= BatchSize;
        const int Expected = Valid ? std::min({A, Capacity - B, N}) : 0;
        Check(Preview(Bag, Chest, N) == Expected, __LINE__);
        Check(TryMove(Bag, Chest, Revision, 1, N) == Expected, __LINE__);
        Check(Bag == A - Expected && Chest == B + Expected, __LINE__);
        Check(Bag + Chest == A + B && Revision == (Expected ? 2 : 1), __LINE__);
    }
    if (!Failures && argc == 2 && std::strcmp(argv[1], "--play") == 0)
    {
        Play();
    }
    return Failures ? 1 : 0;
}
