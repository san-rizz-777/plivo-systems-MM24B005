/* RECEIVER — matches the sender's duplication scheme.
 *
 * Each incoming relay packet carries two WireFrame slots: the newest frame
 * and a piggybacked copy of the one before it. For every slot we haven't
 * forwarded yet (tracked by seq in a hash set), we forward it to the
 * harness player immediately.
 *
 * Key point: the player only checks that frame i arrives BEFORE its
 * deadline (t0 + DELAY_MS + i*20ms) — arriving early is free. So there is
 * no need for a jitter-buffer/playout-clock thread here: forward-as-soon-
 * as-first-seen is both the simplest and the lowest-latency correct
 * strategy. Reordering is handled implicitly by the receiver-side seen-set
 * (an old, out-of-order arrival is just forwarded whenever it shows up,
 * as long as it's still before its own deadline); duplicates (from the
 * relay itself, or from our own redundant slot) are silently dropped.
 */

#include <arpa/inet.h>
#include <cstdint>
#include <cstring>
#include <sys/socket.h>
#include <unistd.h>
#include <cstdio>


#pragma pack(push, 1)
struct WireFrame {
    uint32_t seq;                 // big-endian on the wire
    unsigned char payload[160];
};
struct Packet {
    WireFrame cur;
    WireFrame prev;
};
#pragma pack(pop)
 
static_assert(sizeof(WireFrame) == 164, "WireFrame must be 164 bytes");
static_assert(sizeof(Packet) == 328, "Packet must be 328 bytes");


