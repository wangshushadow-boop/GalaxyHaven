#include "Building/GHBlockReplica.h"

namespace GH::Building::Block
{
    namespace
    {
        constexpr int32 PayloadBits = 20;
        constexpr uint32 Radix = Copper + 1;
        constexpr uint32 Weight[] = {1,5,25,125,625,3125,15625,78125};
        static_assert(Radix == 5 && UE_ARRAY_COUNT(Weight) == CellsPerWord &&
            Weight[CellsPerWord-1] * Radix <= (1u << PayloadBits));

        bool ValidEncoding(TConstArrayView<uint8> Cells)
        {
            if (Cells.Num() % 2 || Cells.Num() > Count * 2) return false;
            int32 Previous = INDEX_NONE;
            for (int32 Offset = 0; Offset < Cells.Num(); Offset += 2)
            {
                const int32 I = KeyAt(Cells, Offset);
                if (I <= Previous || I >= Count)
                    return false;
                Previous = I;
            }
            return true;
        }

        int32 NextWord(TConstArrayView<uint8> Cells, int32 Offset)
        {
            return Offset < Cells.Num() ? KeyAt(Cells, Offset) / CellsPerWord : MaxWords;
        }

        uint32 ReadWord(TConstArrayView<uint8> Cells, int32& Offset, int32 Word)
        {
            uint32 Bits = 0;
            while (NextWord(Cells, Offset) == Word)
            {
                Bits += uint32(MatAt(Cells, Offset)) * Weight[KeyAt(Cells, Offset) % CellsPerWord];
                Offset += 2;
            }
            return Bits;
        }
    }

    void Pack(TConstArrayView<uint8> Before, TConstArrayView<uint8> After, TArray<uint32>& Data)
    {
        Data.Reset();
        if (!ValidEncoding(Before) || !ValidEncoding(After)) return;
        // 两份格表都按格号升序，跳过两侧都为空的连续区段。
        int32 A = 0, B = 0;
        while (A < Before.Num() || B < After.Num())
        {
            const int32 Word = FMath::Min(NextWord(Before, A), NextWord(After, B));
            const uint32 Old = ReadWord(Before, A, Word);
            const uint32 Value = ReadWord(After, B, Word);
            if (Old != Value) Data.Add((uint32(Word) << PayloadBits) | Value);
        }
    }

    bool Unpack(TConstArrayView<uint8> Before, TConstArrayView<uint32> Data, TArray<uint8>& After)
    {
        if (Data.Num() > MaxWords || !ValidEncoding(Before)) return false;
        TArray<uint8> Pending;
        Pending.Reserve(FMath::Min(Count * 2, Before.Num() + Data.Num() * 2 * CellsPerWord));
        int32 Offset = 0;
        int32 Last = INDEX_NONE;
        for (uint32 Value : Data)
        {
            const int32 Word = int32(Value >> PayloadBits);
            Value &= (1u << PayloadBits) - 1;
            if (Word <= Last || Word >= MaxWords || Value >= Weight[CellsPerWord-1] * Radix) return false;
            Last = Word;

            // 没有变化的格子沿用基线，发送过来的字整体替换，包括被清空的位置。
            const int32 Start = Offset;
            while (NextWord(Before, Offset) < Word) Offset += 2;
            if (Offset != Start) Pending.Append(Before.GetData() + Start, Offset - Start);
            while (NextWord(Before, Offset) == Word) Offset += 2;
            for (int32 J = 0; J < CellsPerWord; ++J)
            {
                const uint8 Material = uint8(Value % Radix);
                if (Material) Append(Pending, Word * CellsPerWord + J, Material);
                Value /= Radix;
            }
        }
        if (Before.Num() > Offset) Pending.Append(Before.GetData() + Offset, Before.Num() - Offset);
        After = MoveTemp(Pending);
        return true;
    }
}
