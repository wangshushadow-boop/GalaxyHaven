#pragma once

#include "CoreMinimal.h"

namespace GH::Interaction
{
    // 同一角色上的可靠施工 RPC 按序到达。每个工具独立计号，重放只能读取首次结果。
    template<class RequestType, class ReplyType>
    struct TEditHistory
    {
        static constexpr int32 Capacity = 64;
        struct FEntry { RequestType Request; ReplyType Reply; };
        int32 Last = 0;
        TMap<int32, FEntry> Receipts;

        void Reset() { Last = 0; Receipts.Reset(); }
        bool Begin(int32 Operation)
        {
            if (Last == MAX_int32 || Operation != Last + 1) return false;
            Last = Operation; // 拒绝也占号，不能等冷却结束或材料补齐后再执行。
            return true;
        }
        void Record(const RequestType& Request, const ReplyType& Reply)
        {
            Receipts.Add(Reply.Operation, FEntry{Request, Reply});
            Receipts.Remove(Reply.Operation - Capacity);
        }
    };
}
