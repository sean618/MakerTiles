/*
 * Copyright © 2024 - 2024 Sean Bremner. All rights reserved.>>
 */

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "../src/fpCommon.hpp"
#include "../src/fpDaemon.hpp"
#include "../src/fpNode.hpp"
#include "testFullSystem.hpp"

#include "networkSim.hpp"
#include "testCommon.hpp"

using namespace fp;

// =================================== //

static void testMasterNodeOnly(System& sys) {
    // Run until the (single) board is connected.
    uint32_t iteration = 0;
    while (sys.daemon.board[0] == nullptr) {
        sys.daemon.updateConnectedBoards();
        iteration++;
        if (iteration == 10000) {
            assert(0);
        }
    }

    checkBoardEquivalent(&sys.boardInfo[0], &sys.daemon.board[0]->boardInfo, &sys.tables[0], 1,
                         sys.daemon.board[0]->tables[0]);

    FieldIndex startFieldIndex = 0;
    for (uint32_t j = 0; j < sys.daemon.board[0]->boardInfo.numFields; j++) {
        FieldEntry* field = &sys.tables[0]->fields[j];
        if (isGettable(field->flags)) {
            uint32_t dataSize = field->span * field->size;
            uint8_t* data = static_cast<uint8_t*>(std::malloc(dataSize));
            sys.daemon.getFields(sys.daemon.board[0]->nodeId, startFieldIndex, field->span, data, dataSize);
            for (uint32_t z = 0; z < dataSize; z++) {
                assert(data[z] == static_cast<uint8_t*>(field->ptr)[z]);
            }
            std::free(data);
        }
        startFieldIndex += field->span;
    }
    sys.daemon.deleteFieldProtocol();
    assert(sys.daemon.numUsedRequests == 0);
}

// =============================================== //

// Returns the board state for the given nodeId. The master node (kMasterNodeId)
// is hosted by the Master object; every other node lives in the nodes array.
static FpBoard* getBoardForNodeId(System& sys, uint8_t nodeId) {
    if (nodeId == kMasterNodeId) {
        return &sys.master.board();
    }
    for (uint32_t n = 0; n < sys.numNodes + 1; n++) {
        if (sys.nodes[n].has_value() && sys.nodes[n]->board().nodeId == nodeId) {
            return &sys.nodes[n]->board();
        }
    }
    return nullptr;
}

static void runUntilAllBoardsDiscovered(System& sys) {
    for (uint32_t i = 0; i < sys.numNodes + 1; i++) {
        uint32_t iteration = 0;
        while (sys.daemon.board[i] == nullptr) {
            sys.daemon.updateConnectedBoards();
            iteration++;
            if (iteration == 10000) {
                assert(0);
            }
        }
    }
}

static void testFullSystem(System& sys) {
    runUntilAllBoardsDiscovered(sys);

    for (uint32_t i = 0; i < sys.numNodes + 1; i++) {
        auto* daemonBoard = sys.daemon.board[i].get();

        // Find the matching node.
        FpBoard* board = getBoardForNodeId(sys, daemonBoard->nodeId);
        assert(board);

        // Check that the daemon's version of the board matches.
        checkBoardEquivalent(&board->boardInfo, &daemonBoard->boardInfo, board->tables,
                             board->numTables, daemonBoard->tables[0]);

        FieldIndex startFieldIndex = 0;
        for (uint32_t t = 0; t < daemonBoard->numTables; t++) {
            FieldTable* table = board->tables[t];
            for (uint32_t j = 0; j < table->numFields; j++) {
                FieldEntry* field = &table->fields[j];
                uint32_t dataSize = field->span * field->size;
                uint8_t* data = static_cast<uint8_t*>(std::malloc(dataSize));

                // Test Get.
                if (isGettable(field->flags)) {
                    sys.daemon.getFields(daemonBoard->nodeId, startFieldIndex, field->span, data, dataSize);
                    for (uint32_t z = 0; z < dataSize; z++) {
                        assert(data[z] == static_cast<uint8_t*>(field->ptr)[z]);
                    }
                }

                // Test Set.
                uint8_t* newdata = static_cast<uint8_t*>(std::malloc(dataSize));
                for (uint32_t z = 0; z < dataSize; z++) {
                    newdata[z] = fpTestRand() % kMaxNumNodes;
                }
                // TODO: add request acks and then enable waitForResponse.
                sys.daemon.setFields(daemonBoard->nodeId, startFieldIndex, field->span, newdata, dataSize);

                for (uint32_t delay = 0; delay < 1000; delay++) {
                    sys.pump();
                }

                if (isGettable(field->flags)) {
                    for (uint32_t z = 0; z < dataSize; z++) {
                        assert(static_cast<uint8_t*>(field->ptr)[z] ==
                               (isSettable(field->flags) ? newdata[z] : data[z]));
                    }
                }
                std::free(newdata);
                std::free(data);
                startFieldIndex += field->span;
            }
        }
    }
    sys.daemon.deleteFieldProtocol();
    assert(sys.daemon.numUsedRequests == 0);
}

static void testFullSystemWithNodeDisconnects(System& sys) {
    runUntilAllBoardsDiscovered(sys);

    uint32_t numExpActiveNodes = 0;
    for (uint32_t i = 1; i < sys.numNodes + 1; i++) {
        if (fpTestRand() % 2 == 0) {
            sys.ignoreNode[i] = true;
        } else {
            numExpActiveNodes++;
        }
    }

    for (uint32_t i = 0; i < 1000; i++) {
        sys.daemon.updateConnectedBoards();
    }

    uint32_t numActiveNodes = 0;
    for (uint32_t i = 1; i < sys.numNodes + 1; i++) {
        if (sys.daemon.board[i] != nullptr) {
            numActiveNodes++;
        }
    }
    assert(numExpActiveNodes == numActiveNodes);

    // Now re-enable them.
    for (uint32_t i = 1; i < sys.numNodes + 1; i++) {
        sys.ignoreNode[i] = false;
    }

    runUntilAllBoardsDiscovered(sys);

    for (uint32_t i = 0; i < sys.numNodes + 1; i++) {
        auto* daemonBoard = sys.daemon.board[i].get();

        // Find the matching node.
        FpBoard* board = getBoardForNodeId(sys, daemonBoard->nodeId);
        assert(board);

        // Check that the daemon's version of the board matches.
        checkBoardEquivalent(&board->boardInfo, &daemonBoard->boardInfo, board->tables,
                             board->numTables, daemonBoard->tables[0]);
    }
    sys.daemon.deleteFieldProtocol();
    assert(sys.daemon.numUsedRequests == 0);
}

// =================================== //
// Scenario drivers
//
// Each constructs a fresh System per iteration (no shared global state), wires
// it to the given transport, points the daemon's delay pump at it, and runs.

void masterOnlyTest(NetworkSim& sim, bool useRandomBoards, uint32_t numIterations) {
    for (uint32_t i = 0; i < numIterations; i++) {
        fpPrintf("Starting %s master only iteration: %u\n", sim.name(), i);
        System sys;
        buildSystem(sys, sim, useRandomBoards, 0);
        sys.daemon.init(sim.daemonItf(), [s = &sys] { s->pump(); });
        testMasterNodeOnly(sys);
        std::printf("%s master only iteration: %u - Num cycles: %llu\n", sim.name(), i,
                    static_cast<unsigned long long>(sys.cycles));
    }
}

void multiNodeTest(NetworkSim& sim, bool useRandomBoards, uint32_t numNodes, uint32_t numIterations) {
    for (uint32_t i = 0; i < numIterations; i++) {
        fpPrintf("Starting %s full iteration with %u nodes: %u\n", sim.name(), numNodes, i);
        System sys;
        buildSystem(sys, sim, useRandomBoards, numNodes);
        sys.daemon.init(sim.daemonItf(), [s = &sys] { s->pump(); });
        testFullSystem(sys);
        std::printf("%s full iteration with %u nodes: %u - Num cycles: %llu\n", sim.name(), numNodes, i,
                    static_cast<unsigned long long>(sys.cycles));
    }
}

void multiNodeWithDisconnectsTest(NetworkSim& sim, bool useRandomBoards, uint32_t numNodes,
                                  uint32_t numIterations) {
    for (uint32_t i = 0; i < numIterations; i++) {
        fpPrintf("Starting %s full with disconnects iteration with %u nodes: %u\n", sim.name(), numNodes, i);
        System sys;
        buildSystem(sys, sim, useRandomBoards, numNodes);
        sys.daemon.init(sim.daemonItf(), [s = &sys] { s->pump(); });
        testFullSystemWithNodeDisconnects(sys);
        std::printf("%s full with disconnects iteration with %u nodes: %u - Num cycles: %llu\n", sim.name(),
                    numNodes, i, static_cast<unsigned long long>(sys.cycles));
    }
}

#ifndef USE_MOCK_MICROBUS
namespace {
// A setter with an observable side effect detects duplicate delivery even
// when a second copy of the same payload would leave the bytes unchanged.
struct TestPixels {
    uint8_t bytes[350 * 3]{};
    unsigned writes = 0;
};

bool writePixels(FieldEntry* field, FieldIndex offset, FieldIndex count, uint8_t* data) {
    auto& pixels = *static_cast<TestPixels*>(field->ptr);
    assert(offset + count <= field->span);
    std::memcpy(pixels.bytes + offset * 3, data, count * 3);
    ++pixels.writes;
    return true;
}
}

void testLinkRecovery(uint8_t scheduledSlots) {
    RealMicrobusSim sim(scheduledSlots);
    System sys;
    buildSystem(sys, sim, false, 1);
    TestPixels pixels{};
    uint8_t samples[171]{};
    constexpr auto rw = FieldFlags::Gettable | FieldFlags::Settable;
    FieldEntry fields[] = {
        {&pixels, "pixels", 350, FieldDataType::Uint, 3, rw, writePixels},
        {samples, "samples", 171, FieldDataType::Uint, 1, rw},
    };
    FieldTable table{fields, 2};
    FieldTable* tables[] = {&table};
    sys.nodes[1]->init(sim.nodeBusItf(1), sys.boardInfo[1], tables, 1);
    sys.daemon.init(sim.daemonItf(), [&] { sys.pump(); });

    // Lose the first request and reject the first response on CRC.
    sim.downlink.drop = 1;
    sim.uplink.corrupt = 1;
    runUntilAllBoardsDiscovered(sys);
    assert(sim.downlink.drop == 0 && sim.uplink.corrupt == 0);
    assert(sys.daemon.board[1]->tables[0]->fields[0].span == 350);

    auto roundTrip = [&](unsigned iteration, FieldIndex first, FieldIndex count) {
        const auto id = sim.nodeBusItf(1).getNodeId();
        assert(id > 0 && id < kMaxNumNodes);
        std::vector<uint8_t> input(count * 3);
        for (size_t i = 0; i < input.size(); ++i) input[i] = (iteration * 17 + i * 31) & 255;
        TestPixels expected = pixels;
        std::memcpy(expected.bytes + first * 3, input.data(), input.size());
        sys.daemon.setFields(id, first, count, input.data(), input.size());
        std::vector<uint8_t> output(input.size());
        sys.daemon.getFields(id, first, count, output.data(), output.size());
        assert(output == input);
        assert(std::memcmp(pixels.bytes, expected.bytes, sizeof(pixels.bytes)) == 0);
        constexpr unsigned perPacket = kMaxFpPacketDataSize / 3;
        assert(pixels.writes == expected.writes + (count + perPacket - 1) / perPacket);
        assert(sys.daemon.numUsedRequests == 0);
    };

    // Faults in both directions while the transfer exceeds a four-packet window.
    sim.downlink.corrupt = 3;
    sim.uplink.drop = 2;
    roundTrip(1, 0, 350);
    assert(sim.downlink.corrupt == 0 && sim.uplink.drop == 0);
    for (unsigned n : {1, 55, 56, 57, 112, 113, 349}) roundTrip(n, 350 - n, n);

    // Exercise the final DMA byte, then spill one byte into the next frame.
    for (unsigned count : {169, 170, 171}) {
        std::vector<uint8_t> input(count, 0x37);
        input.back() = 0xe1;
        std::vector<uint8_t> output(count);
        const auto id = sim.nodeBusItf(1).getNodeId();
        sys.daemon.setFields(id, 350, count, input.data(), count);
        sys.daemon.getFields(id, 350, count, output.data(), count);
        assert(input == output && std::memcmp(samples, input.data(), count) == 0);
        if (count < sizeof(samples)) assert(samples[count] == 0);
    }

    // More than one sequence space in each direction, including request ID reuse.
    for (unsigned i = 0; i < 270; ++i) roundTrip(i, i, 1);

    // A short outage must preserve membership. A long outage must remove it.
    for (unsigned cycle = 0; cycle < 3; ++cycle) {
        sys.ignoreNode[1] = true;
        for (int slot = 0; slot < 8; ++slot) sys.pump();
        sys.ignoreNode[1] = false;
        roundTrip(cycle, 0, 57);
        sys.ignoreNode[1] = true;
        for (unsigned i = 0; sys.daemon.board[1] && i < 2000; ++i) {
            sys.daemon.updateConnectedBoards();
        }
        assert(!sys.daemon.board[1] && sys.daemon.board[0]);
        sys.ignoreNode[1] = false;
        runUntilAllBoardsDiscovered(sys);
        roundTrip(cycle + 10, 1, 349);
    }
    sys.daemon.deleteFieldProtocol();
    assert(sys.daemon.numUsedRequests == 0);
    std::printf("Recovery passed with %u scheduled slots in %llu cycles\n",
                scheduledSlots, static_cast<unsigned long long>(sys.cycles));
}

// Nine physical boards cross the first byte boundary of the membership bitmap.
// Their addresses can change after a rejoin. Only the unique ID is stable.
void testPartialOutages() {
    constexpr int count = 9;
    RealMicrobusSim sim(microbus::kMaxScheduledSlots);
    System sys;
    buildSystem(sys, sim, false, count);
    struct Board {
        uint8_t value{};
        FieldEntry field{&value, "value", 1, FieldDataType::Uint, 1,
                         FieldFlags::Gettable | FieldFlags::Settable};
        FieldTable table{&field, 1};
        const FieldTable* tables[1]{&table};
    };
    Board boards[count + 1]{};
    uint8_t expected[count + 1]{};
    for (int i = 1; i <= count; ++i) {
        expected[i] = boards[i].value = i;
        sys.nodes[i]->init(sim.nodeBusItf(i), sys.boardInfo[i], boards[i].tables, 1);
    }
    sys.daemon.init(sim.daemonItf(), [&] { sys.pump(); });
    runUntilAllBoardsDiscovered(sys);

    auto checkMembership = [&] {
        bool seen[count + 1]{};
        for (const auto& entry : sys.daemon.board) {
            if (!entry || entry->nodeId == kMasterNodeId) continue;
            int physical = 1;
            while (physical <= count && sys.boardInfo[physical].uniqueId != entry->boardInfo.uniqueId)
                ++physical;
            assert(physical <= count && !seen[physical]);
            seen[physical] = true;
            assert(entry->nodeId == sim.nodeBusItf(physical).getNodeId());
        }
        for (int i = 1; i <= count; ++i) assert(seen[i] == !sys.ignoreNode[i]);
    };
    auto readBack = [&](int i) {
        uint8_t value = 0;
        sys.daemon.getFields(sim.nodeBusItf(i).getNodeId(), 0, 1, &value, 1);
        assert(value == expected[i] && value == boards[i].value);
    };

    checkMembership();
    for (int group = 0; group < 3; ++group) {
        uint8_t original[count + 1]{};
        for (int i = 1; i <= count; ++i) {
            original[i] = sim.nodeBusItf(i).getNodeId();
            sys.ignoreNode[i] = i % 3 == group;
        }
        // Keep the remaining six boards busy until the missing three expire.
        for (int round = 0; round < 100; ++round) {
            for (int i = 1; i <= count; ++i) {
                if (sys.ignoreNode[i]) continue;
                assert(sim.nodeBusItf(i).getNodeId() == original[i]);
                ++expected[i];
                sys.daemon.setFields(original[i], 0, 1, &expected[i], 1);
                readBack(i);
            }
        }
        sys.daemon.updateConnectedBoards();
        checkMembership();
        for (int i = 1; i <= count; ++i) {
            assert(boards[i].value == expected[i]);
            sys.ignoreNode[i] = false;
        }
        runUntilAllBoardsDiscovered(sys);
        checkMembership();
        for (int i = 1; i <= count; ++i) readBack(i);
    }
    sys.daemon.deleteFieldProtocol();
    assert(sys.daemon.numUsedRequests == 0);
}
#endif
