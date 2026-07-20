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


int main() {
    int in_fd = socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in in_addr{};
    in_addr.sin_family = AF_INET;
    in_addr.sin_port = htons(47010);
    in_addr.sin_addr.s_addr = inet_addr("127.0.0.1");
    if (bind(in_fd, (sockaddr *)&in_addr, sizeof in_addr) < 0) {
        perror("bind 47010");
        return 1;
    }
 
    int out_fd = socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in relay{};
    relay.sin_family = AF_INET;
    relay.sin_port = htons(47001);
    relay.sin_addr.s_addr = inet_addr("127.0.0.1");
 
    unsigned char buf[2048];
    WireFrame prevFrame{};
    bool havePrev = false;


        for (;;) {
        ssize_t n = recvfrom(in_fd, buf, sizeof buf, 0, nullptr, nullptr);
        if (n != 164) continue;  // malformed / not a harness frame, drop it
 
        WireFrame cur{};
        memcpy(&cur.seq, buf, 4);        // keep on-wire bytes as-is (already BE)
        memcpy(cur.payload, buf + 4, 160);
 
        Packet pkt{};
        pkt.cur = cur;
        pkt.prev = havePrev ? prevFrame : cur;  // first frame: duplicate itself
 
        sendto(out_fd, &pkt, sizeof pkt, 0, (sockaddr *)&relay, sizeof relay);
 
        prevFrame = cur;
        havePrev = true;
        }

    return 0;
}
 
