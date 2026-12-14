// FieldProtocol boundary cases shared by the mock and real MicroBus builds.
#include <algorithm>
#include <array>
#include <cassert>
#include <cstring>
#include <vector>

#include "../src/fpDaemon.hpp"
#include "../src/fpNode.hpp"
#include "testBasic.hpp"

namespace {
using namespace fp;

void testFragmentation() {
    // Split a subrange at every possible element width. Check each fragment
    // against the original bytes, independently of the receiver's parser.
    for (unsigned width = 1; width <= kMaxFieldSize; ++width) {
        const unsigned perPacket = kMaxFpPacketDataSize / width;
        for (unsigned count : {1u, perPacket - 1, perPacket, perPacket + 1,
                               2 * perPacket, 2 * perPacket + 1, 5 * perPacket + 3}) {
            const unsigned start = 3;
            const unsigned span = start + count + 2;
            std::vector<uint8_t> input(span * width);
            std::vector<uint8_t> output(input.size(), 0xcc);
            for (size_t i = 0; i < input.size(); ++i) input[i] = (i * 13 + width) & 255;
            FieldEntry field{};
            field.ptr = input.data();
            field.span = span;
            field.size = width;
            field.flags = FieldFlags::Gettable | FieldFlags::Settable;
            FieldTable table{&field, 1};
            FieldTable* tables[] = {&table};
            FpBoard board{};
            board.tables = tables;
            board.numTables = 1;
            OutgoingResponseState state{};
            state.command = Command::GetFields;
            state.requestId = 255;
            state.startField = start;
            state.numFields = count;
            for (unsigned done = 0; done < count; done += perPacket) {
                RawBusFieldPacket packet{};
                uint16_t size = 0;
                field.ptr = input.data();
                sendFieldsTxPacket(false, board, state, packet, size, nullptr);
                const auto elements = std::min(count - done, perPacket);
                assert(packet.command == static_cast<uint8_t>(Command::SendingFields));
                assert(packet.requestId == 255 && packet.fieldIndex == start + done);
                assert(packet.numFields == elements && size == elements * width);
                assert(std::memcmp(packet.data, input.data() + (start + done) * width, size) == 0);
                field.ptr = output.data();
                assert(updateFields(false, &board, packet, size, nullptr));
            }
            assert(state.command == Command::None && state.numFields == 0);
            for (size_t i = 0; i < output.size(); ++i) {
                bool inside = i >= start * width && i < (start + count) * width;
                assert(output[i] == (inside ? input[i] : 0xcc));
            }
        }
    }
}

void testTableBoundaryAndPermissions() {
    uint8_t head[] = {1, 2, 3};
    uint8_t tail[] = {4, 5, 6, 7};
    FieldEntry first{head, "read", 3, FieldDataType::Uint, 1, FieldFlags::Gettable};
    FieldEntry second{tail, "write", 2, FieldDataType::Uint, 2, FieldFlags::Settable};
    FieldTable array[] = {{&first, 1}, {&second, 1}};
    FieldTable* tables[] = {&array[0], &array[1]};
    FpBoard board{};
    board.tables = tables;
    board.numTables = 2;
    OutgoingResponseState state{};
    state.startField = 1;
    state.numFields = 3;
    RawBusFieldPacket packet{};
    std::memset(packet.data, 0xff, sizeof(packet.data));
    uint16_t size = 0;
    sendFieldsTxPacket(false, board, state, packet, size, nullptr);
    const uint8_t expected[] = {2, 3, 0, 0};
    assert(size == sizeof(expected) && std::memcmp(packet.data, expected, size) == 0);
    std::memset(packet.data, 9, size);
    assert(updateFields(false, &board, packet, size, nullptr));
    assert(head[0] == 1 && head[1] == 2 && head[2] == 3);
    assert(tail[0] == 9 && tail[1] == 9 && tail[2] == 6 && tail[3] == 7);
}

// One queued input and an explicitly blocked or writable output.
struct Endpoint : FpInterface {
    RawBusFieldPacket input{};
    uint16_t bytes = 0;
    bool pending = false;
    bool writable = true;
    RawDaemonFieldPacket output{};
    std::vector<uint8_t> sent;
    uint8_t getNodeId() const override { return 1; }
    uint8_t* allocateTxPacket() override {
        return writable ? reinterpret_cast<uint8_t*>(&output) : nullptr;
    }
    void submitTxPacket(uint8_t, uint16_t size) override {
        assert(size <= sizeof(output));
        sent.push_back(output.bp.requestId);
    }
    uint8_t* peekRxPacket(uint16_t& size, uint8_t& src) override {
        size = bytes;
        src = 0;
        return pending ? reinterpret_cast<uint8_t*>(&input) : nullptr;
    }
    bool popRxPacket() override {
        assert(pending);
        pending = false;
        return true;
    }
};

void testNodeRetry() {
    Endpoint link;
    BoardInfo info{};
    uint8_t values[] = {1, 2, 3};
    FieldEntry field{values, "array", 3, FieldDataType::Uint, 1, FieldFlags::Settable};
    field.setFieldFn = [](FieldEntry* f, FieldIndex offset, FieldIndex n, uint8_t* bytes) {
        assert(offset == 1 && n == 1);
        auto* storage = static_cast<uint8_t*>(f->ptr);
        if (storage[0] == 1) return false;  // busy
        storage[offset] = bytes[0];
        return true;
    };
    FieldTable table{&field, 1};
    const FieldTable* tables[] = {&table};
    Node node;
    node.init(link, info, tables, 1);
    link.input.command = static_cast<uint8_t>(Command::SendingFields);
    link.input.fieldIndex = 1;
    link.input.numFields = 1;
    link.input.data[0] = 77;
    for (int length : {0, 1, kFpBusHeaderBytes - 1, kMaxBusPacketSize + 1}) {
        link.bytes = length;
        link.pending = true;
        node.processRxTx();
        assert(!link.pending && values[1] == 2);
    }
    link.bytes = kFpBusHeaderBytes + 1;
    link.pending = true;
    node.processRxTx();
    assert(link.pending && values[1] == 2);
    values[0] = 0;
    node.processRxTx();
    assert(!link.pending && values[1] == 77 && values[2] == 3);

    link.writable = false;
    node.sendFields(0, 3);
    node.processRxTx();
    assert(link.sent.empty());
    link.writable = true;
    node.processRxTx();
    node.processRxTx();
    assert(link.sent.size() == 1);
}

void testTeardownWithPendingRequests() {
    Daemon daemon;
    uint8_t result[2]{};
    for (unsigned i = 0; i < 2; ++i) {
        auto& board = daemon.board[i];
        board = std::make_unique<DaemonBoard>();
        board->nodeId = i == 0 ? kMasterNodeId : 63;
        daemon.requests[i].dstNodeId = board->nodeId;
        daemon.requests[i].returnData.data = &result[i];
        ++daemon.numUsedRequests;
    }
    daemon.deleteFieldProtocol();
    assert(daemon.numUsedRequests == 0);
    for (const auto& request : daemon.requests) assert(request.returnData.data == nullptr);
    daemon.deleteFieldProtocol();
    assert(daemon.numUsedRequests == 0);
}

void testCreditExhaustion() {
    Endpoint link;
    DaemonTxManager tx;
    tx.init(link);
    tx.setCredits(2, 2);  // two available after the handshake
    auto submit = [&](unsigned id) {
        DaemonFieldPacket packet{};
        tx.allocateTxPacket(packet);
        packet.p->bp.requestId = id;
        tx.submitAllocatedTxPacket(packet);
    };
    submit(0);
    submit(1);
    assert(tx.numCredits == 0 && link.sent.size() == 2);
    for (unsigned pass = 0; pass < 10; ++pass) {
        const auto before = link.sent.size();
        for (int i = 0; i < kTxBufferSize - 1; ++i) submit(before + i);
        assert(tx.txBufferFull() && link.sent.size() == before);
        tx.returnCredits(1, 0);
        assert(link.sent.size() == before);
        for (int i = 0; i < kTxBufferSize - 1; ++i) {
            tx.returnCredits(0, 1);
            assert(link.sent.size() == before + i + 1);
            assert(link.sent.back() == static_cast<uint8_t>(before + i));
        }
        assert(!tx.txBufferFull() && tx.numCredits == 0);
    }
}
}  // namespace

void testFieldBoundaries() {
    testFragmentation();
    testTableBoundaryAndPermissions();
    testNodeRetry();
    testCreditExhaustion();
    testTeardownWithPendingRequests();
}
