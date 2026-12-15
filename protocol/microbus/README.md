# MicroBus
A simple, reliable, plug and play protocol to allow communication between multiple MCUs over SPI.

** Work In Progress **

Using the ceedling build system
## Wireless bridge

Include `microbus/src/wireless.hpp`. Each board runs one role from
`microbus::wireless`. Allocate the role in stable storage before calling
`init`. The underlying queues retain pointers into the object.

| Role | Example | Wired endpoint | Radio endpoint |
| --- | --- | --- | --- |
| Application | `Network<> root; root.init(controllerUid);` | `root.wired` master | None |
| Controller | `Controller<4> bridge; bridge.init(controllerUid);` | `bridge.wired` node | `bridge.radio` master |
| Agent | `Agent<> agent; agent.init(agentUid);` | `agent.wired` master | `agent.radio` node |

Use unique, nonzero 64-bit board IDs. Pass zero at the root to detect the controller from its join request,
or configure one controller UID explicitly. Ordinary tiles keep the existing wired firmware. Drive each wired
endpoint with the existing SPI slot interface. The default wired schedule
is full duplex. Pass the slot count as a second argument to root or agent
initialisation for single-channel wired links.

Call `bridge.service()`, `agent.service()` and the root callback frequently,
including while idle. Serialize service and route access with slot processing
on each board. The simplest integration uses a single event loop. Do not
preempt a forwarding operation with a disconnect or DMA completion handler.
The host simulation in `test/test_wireless.cpp` illustrates the call order.

```cpp
root.service([](microbus::NodeId source, const uint8_t* bytes, uint16_t size) {
    return acceptMessage(source, bytes, size);
});
auto id = root.find(tileUid);
if (id && root.send(id, data, length)) {
    // Queued on the first link. Final delivery is still pending.
}
```

Returning false from the receive callback defers the front packet. Consume
or copy its data before returning true. Resolve IDs again after membership
changes. `uniqueId(id)` returns zero for an unused logical slot. The controller
itself consumes a physical slot only. Keep the total at or below 63 application
tiles across all segments. Excess routes have no assignment and may require
a reconnect after capacity becomes available.

### Radio driver contract

Each timer tick calls `slot.begin(radio, payload)` on the controller and
`slot.begin(radio, payload, nowUs)` on the agent. A true result requests a
single transmission of the 32-byte `Payload`. Otherwise listen and call
`slot.receive(radio, &payload)` once, passing a null pointer for a missing
or CRC-failed frame. Agents take an additional argument giving the estimated
controller slot start in local microseconds. Correct the receive timestamp
for measured airtime and hardware delay. Use `slot.nextBoundaryUs()` for
the next compare. Call begin even during silence. Agent transmission stops
on timing error above 10% or schedule exhaustion until synchronisation
returns.

Use one broadcast downlink heard by all agents. Allow one scheduled uplink
or a contention slot for joining. The radio supplies the CRC. Disable radio
auto-ACK and automatic retries. Microbus controls both. The default
`Frame<32, 500, 4>` assumes a 500 microsecond slot and four schedule entries.
Use the same frame parameters at both ends. Validate timing, clock drift,
turnaround, interrupt latency and memory use on the target before deployment.
The [Wireless v0.5 firmware](../../firmware/Boards/Wireless/README.md) uses
a smaller memory profile and 1 ms slots. Its driver provides the SPI radio
commands and timer setup.

### Delivery and routing

The reserved route byte carries zero for direct traffic, a hop-local ID for
forwarded data and 255 for membership messages. The parent echoes new
bindings in order with commands, so commands already queued for the previous
owner precede activation. Each physical peer uses the existing ACK window.
Membership and fragments travel as normal Microbus data. With four schedule
entries, 18 data bytes remain per radio packet. Two bytes encode offset and
total length, leaving 16 bytes per fragment, or 11 frames for 176 bytes.

The controller reserves two downstream messages and one reassembly buffer
per configured agent by default. A stalled destination can still back up
the shared wired FIFO. ACKs confirm acceptance on each hop. Disconnection
can discard in-flight data, including events generated while the upstream
controller is unavailable. Applications needing confirmation of execution
should use a response from the tile.
