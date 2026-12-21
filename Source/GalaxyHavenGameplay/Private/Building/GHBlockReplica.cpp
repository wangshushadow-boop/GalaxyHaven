#include "Building/GHBlockReplica.h"

namespace GH::Building::Block
{
    namespace
    {
        constexpr uint32 Dense = 1u << 31;

        int32 NextSection(TConstArrayView<uint8> Cells, int32 Offset)
        {
            return Offset < Cells.Num() ? SectionOf(KeyAt(Cells,Offset)) : MAX_int32;
        }

        // 从排序格表中提取一个段，跳过未出现的高度。
        void ReadSection(TConstArrayView<uint8> Cells, int32& Offset, int32 Number, TArray<uint8>& Values)
        {
            Values.Init(0, SectionCells);
            while (NextSection(Cells,Offset) == Number)
            {
                Values[LocalIndex(KeyAt(Cells,Offset))] = MatAt(Cells,Offset);
                Offset += Stride;
            }
        }
    }

    void Pack(TConstArrayView<uint8> Before, TConstArrayView<uint8> After, TArray<uint32>& Data)
    {
        Data.Reset();
        if (!ValidEncoding(Before) || !ValidEncoding(After)) return;
        TArray<uint8> Old, Current;
        int32 A = 0, B = 0;
        while (A < Before.Num() || B < After.Num())
        {
            const int32 Number = FMath::Min(NextSection(Before,A),NextSection(After,B));
            const int32 First = B;
            ReadSection(Before,A,Number,Old);
            ReadSection(After,B,Number,Current);
            if (Old == Current) continue;
            Data.Add(uint32(Number));
            const int32 Header = Data.Add(0);
            if (B == First) continue;

            // 增量比完整段更省时才保留增量，最坏单段 6408 字节。
            for (int32 I = 0; I < SectionCells; ++I)
            {
                if (Old[I] == Current[I]) continue;
                Data.Add(uint32(I) | (uint32(Current[I]) << SectionBits));
                if (Data.Num() - Header - 1 == DenseWords) break;
            }
            const int32 Count = Data.Num() - Header - 1;
            Data[Header] = uint32(Count);
            if (Count < DenseWords) continue;
            Data[Header] |= Dense;
            for (int32 I = 0; I < DenseWords; ++I)
            {
                const auto* M = Current.GetData() + I * 4;
                Data[Header + 1 + I] = M[0] | (uint32(M[1]) << 8) | (uint32(M[2]) << 16) | (uint32(M[3]) << 24);
            }
        }
    }

    bool Unpack(TConstArrayView<uint8> Before, TConstArrayView<uint32> Data, TArray<uint8>& After)
    {
        if (Data.Num() > MaxWords || !ValidEncoding(Before)) return false;
        TArray<uint8> Pending, Values;
        int32 Offset = 0, Last = MIN_int32;
        const auto CopyUntil = [&](int32 Number)
        {
            const int32 Start = Offset;
            while (NextSection(Before,Offset) < Number) Offset += Stride;
            if (Offset > Start) Pending.Append(Before.GetData() + Start, Offset - Start);
            return Pending.Num() <= MaxCells * Stride;
        };
        for (int32 J = 0; J < Data.Num();)
        {
            if (Data.Num() - J < 2) return false;
            const int32 Number = int32(Data[J++]);
            const uint32 Header = Data[J++];
            const int32 Count = int32(Header & ~Dense);
            if (!ValidSection(Number) || Number <= Last || Count > Data.Num() - J ||
                ((Header & Dense) ? Count != DenseWords : Count >= DenseWords)) return false;
            Last = Number;
            if (!CopyUntil(Number)) return false;
            const int32 First = Offset;
            ReadSection(Before,Offset,Number,Values);
            if (!Count)
            {
                if (First == Offset) return false;
                continue;
            }
            if (Header & Dense)
            {
                for (int32 I = 0; I < SectionCells; ++I)
                    Values[I] = uint8(Data[J + I/4] >> (8 * (I%4)));
            }
            else
            {
                int32 Previous = INDEX_NONE;
                for (int32 I = 0; I < Count; ++I)
                {
                    const uint32 Word = Data[J + I];
                    const int32 Local = LocalIndex(Word);
                    const uint32 Material = Word >> SectionBits;
                    if (Local >= SectionCells || Local <= Previous || Material > MAX_uint8 || Values[Local] == Material)
                        return false;
                    Previous = Local;
                    Values[Local] = uint8(Material);
                }
            }
            J += Count;
            const int32 Start = Pending.Num();
            for (int32 I = 0; I < SectionCells; ++I)
            {
                if (!Values[I]) continue;
                if (!IsSolidMaterial(Values[I]) || Pending.Num() >= MaxCells * Stride) return false;
                Append(Pending,SectionStart(Number) + I,Values[I]);
            }
            if (Pending.Num() == Start) return false; // 清段只能使用零长度记录。
        }
        if (!CopyUntil(MAX_int32)) return false;
        After = MoveTemp(Pending);
        return true;
    }
}
