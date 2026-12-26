#include "Building/GHBlueprintTransfer.h"

namespace GH::Building::Blueprint
{
    bool ArchiveIds(FArchive& Ar, TArray<int32>& Values, int32& Remaining)
    {
        int32 Count = Values.Num();
        Ar << Count;
        if (Count < 0 || Count > Remaining || !HasBytes(Ar,int64(Count)*sizeof(int32))) return false;
        Remaining -= Count;
        if (Ar.IsLoading()) Values.SetNumUninitialized(Count);
        for (auto& Value : Values) Ar << Value;
        return !Ar.IsError();
    }

    ETransfer AppendPage(TArray<uint8>& Buffer, int32 Limit, int32 Length, uint32 Digest, int32 Offset,
        TConstArrayView<uint8> Bytes)
    {
        const auto Reject = [&]()
        {
            Buffer.Empty();
            return ETransfer::Invalid;
        };
        if (Length <= 0 || Length > Limit || Offset < 0 || Offset >= Length || Offset > Buffer.Num() ||
            Offset % PageBytes || Bytes.Num() != FMath::Min(PageBytes,Length-Offset)) return Reject();
        if (Offset < Buffer.Num())
        {
            if (Offset + Bytes.Num() > Buffer.Num() ||
                FMemory::Memcmp(Buffer.GetData()+Offset,Bytes.GetData(),Bytes.Num())) return Reject();
            return ETransfer::More;
        }
        Buffer.Append(Bytes.GetData(),Bytes.Num());
        if (Buffer.Num() < Length) return ETransfer::More;
        return FCrc::MemCrc32(Buffer.GetData(),Buffer.Num()) == Digest ? ETransfer::Complete : Reject();
    }

}
