#include "Inventory/WoodTransfer.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <limits>

// 固定测试样例，游戏中的容量与每次转移上限由调用方从当前世界读取。
static constexpr std::int32_t Capacity = 10;
static constexpr std::int32_t BatchSize = 3;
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
        const auto Deposit = Preview(Bag, Chest, Capacity, BatchSize);
        const auto Withdraw = Preview(Chest, Bag, Capacity, BatchSize);
        std::printf("[s] Store %d    [t] Take %d    [q] Quit > ",
                    Deposit, Withdraw);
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
        const int Moved = TryMove(Store ? Bag : Chest, Store ? Chest : Bag, Revision, Revision,
                                  Store ? Deposit : Withdraw, Capacity);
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
    // 相同请求随调用方提供的容量和批量变化，预览不会改动库存。
    Check(Preview(Bag, Chest, 12, 4) == 4, __LINE__);
    Check(Preview(Bag, Chest, 12, BatchSize) == 3, __LINE__);
    const int Amount = Preview(Bag, Chest, Capacity, BatchSize);
    Check(Amount == 2 && !TryMove(Bag, Chest, Revision, 1, BatchSize, Capacity), __LINE__);
    Check(TryMove(Bag, Chest, Revision, 1, Amount, Capacity) == 2, __LINE__);
    Check(Bag == 3 && Chest == 10 && Revision == 2, __LINE__);
    Check(!TryMove(Bag, Chest, Revision, 2, BatchSize, Capacity), __LINE__);
    Check(TryMove(Chest, Bag, Revision, 2, BatchSize, Capacity) == 3, __LINE__);
    Check(Bag == 6 && Chest == 7 && Revision == 3, __LINE__);

    // 目标再次有空间后重放旧请求也不能重复扣除。
    Check(TryMove(Bag, Chest, Revision, 1, BatchSize, Capacity) == 0, __LINE__);
    Check(TryMove(Bag, Bag, Revision, 3, 1, Capacity) == 0, __LINE__);
    Check(Bag == 6 && Chest == 7 && Revision == 3, __LINE__);
    for (auto Version : {0, std::numeric_limits<std::int32_t>::max()})
    {
        Revision = Version;
        Check(TryMove(Bag, Chest, Revision, Version, 1, Capacity) == 0, __LINE__);
        Check(Bag == 6 && Chest == 7 && Revision == Version, __LINE__);
    }

    // 取货前有四份谷物成熟，仍只取按钮确认的一份。结算后存量不足时拒绝整笔。
    Bag = 0;
    Chest = Revision = 1;
    const int Quote = Preview(Chest, Bag, Capacity, 64);
    Chest += 4;
    Check(Quote == 1 && TryMove(Chest, Bag, Revision, 1, Quote, Capacity) == 1, __LINE__);
    Check(Bag == 1 && Chest == 4 && Revision == 2, __LINE__);
    const int Next = Preview(Chest, Bag, Capacity, 64);
    Chest -= 2;
    Check(!TryMove(Chest, Bag, Revision, 2, Next, Capacity), __LINE__);
    Check(Bag == 1 && Chest == 2 && Revision == 2, __LINE__);

    // 覆盖所有合法槽位组合及其两侧的非法边界，拒绝操作必须保持状态不变。
    for (int A = -1; A <= Capacity + 1; ++A)
    for (int B = -1; B <= Capacity + 1; ++B)
    for (int N = -1; N <= BatchSize + 1; ++N)
    {
        Bag = A;
        Chest = B;
        Revision = 1;
        const bool Valid = A > 0 && A <= Capacity && B >= 0 && B < Capacity && N > 0;
        const int Offered = Valid ? std::min({A, Capacity - B, N}) : 0;
        const int Expected = Offered == N ? N : 0;
        Check(Preview(Bag, Chest, Capacity, N) == Offered, __LINE__);
        Check(TryMove(Bag, Chest, Revision, 1, N, Capacity) == Expected, __LINE__);
        Check(Bag == A - Expected && Chest == B + Expected, __LINE__);
        Check(Bag + Chest == A + B && Revision == (Expected ? 2 : 1), __LINE__);
    }
    if (!Failures && argc == 2 && std::strcmp(argv[1], "--play") == 0)
    {
        Play();
    }
    return Failures ? 1 : 0;
}
