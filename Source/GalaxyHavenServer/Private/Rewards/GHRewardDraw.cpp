#include "Rewards/GHRewardDraw.h"
#include "Rewards/GHRewardQueue.h"
#include "Misc/AutomationTest.h"

THIRD_PARTY_INCLUDES_START
#include <Random123/philox.h>
THIRD_PARTY_INCLUDES_END

namespace GH::Rewards
{
    using FPhilox = r123::Philox4x32_R<10>;
    static TOptional<uint32> Bounded(uint32 Weight, TFunctionRef<uint32(uint32)> Sample)
    {
        if (!Weight) return {};
        const uint64 Limit = (uint64(1) << 32) / Weight * Weight;
        for (uint32 Attempt = 0;; ++Attempt)
        {
            const uint32 X = Sample(Attempt);
            if (X < Limit) return X % Weight;
            if (Attempt == MAX_uint32) return {};
        }
    }

    TOptional<uint32> Ticket(uint64 Seed, uint64 DrawId, uint32 Purpose, uint32 Weight)
    {
        const FPhilox::key_type Key{{uint32(Seed), uint32(Seed >> 32)}};
        return Bounded(Weight, [=](uint32 Attempt)
        {
            const FPhilox::ctr_type Counter{{uint32(DrawId), uint32(DrawId >> 32), Purpose, Attempt}};
            return FPhilox{}(Counter, Key)[0];
        });
    }

#if WITH_DEV_AUTOMATION_TESTS
    IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHPhiloxTest, "GalaxyHaven.Server.Philox",
        EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)
    bool FGHPhiloxTest::RunTest(const FString&)
    {
        const auto Vector = FPhilox{}(FPhilox::ctr_type{}, FPhilox::key_type{});
        TestTrue(TEXT("官方零向量"), Vector[0] == 0x6627e8d5 && Vector[1] == 0xe169c58d &&
            Vector[2] == 0xbc57ac4c && Vector[3] == 0x9b00dbd8);
        TestTrue(TEXT("拒绝偏差区再取样"), Bounded(3, [](uint32 N) { return N ? 5u : MAX_uint32; }) == 2u);
        TestTrue(TEXT("单项"), Ticket(12, 34, 1, 1) == 0u);
        TestFalse(TEXT("零权重"), Ticket(1, 2, 3, 0).IsSet());
        const uint64 First = MakeDrawId(1, 13), Second = MakeDrawId(1, 14);
        TestTrue(TEXT("遭遇与角色隔离"), First != Second && First != MakeDrawId(2, 13));
        const auto A = Ticket(2026, First, 1, 10);
        const auto B = Ticket(2026, Second, 1, 10);
        TestTrue(TEXT("逆序复算"), B == Ticket(2026, Second, 1, 10) && A == Ticket(2026, First, 1, 10));
        return true;
    }
#endif
}
