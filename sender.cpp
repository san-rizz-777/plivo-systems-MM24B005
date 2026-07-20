/*
 * Sender — edge between harness source and hostile relay.
 *
 * Ports (127.0.0.1):
 *   bind 47010  <- harness hands us frame i at t0 + i*20ms
 *                  (uint32 BE seq + 160-byte payload)
 *   send 47001  -> relay uplink (OUR wire format)
 *   bind 47004  <- feedback path (bound, unused here)
 *
 * Strategy: proactive redundancy.
 *   Send each frame twice back-to-back so the relay draws two independent
 *   loss/delay outcomes. Miss rate falls from ~p to ~p^2 for duplicated
 *   frames, which is what gets us under the 1% miss cap.
 *
 * Bandwidth: scoring allows <= 2.0x raw payload (N*160).
 *   2 * (4+160)/160 = 2.05x  -> over budget
 *   2 * (2+160)/160 = 2.025x -> still slightly over if we always duplicate
 *   So: 2-byte wire seq + skip every 39th second copy -> <= 2.00x
 */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstdint>
#include <cstring>

namespace {

constexpr uint16_t PORT_HARNESS_IN = 47010;
constexpr uint16_t PORT_RELAY_OUT = 47001;
constexpr uint16_t PORT_FEEDBACK_IN = 47004;

constexpr size_t PAYLOAD = 160;
constexpr size_t HARNESS_PKT = 4 + PAYLOAD;  // harness: seq32 + payload
constexpr size_t WIRE_HDR = 2;               // our wire: seq16 (saves bytes)
constexpr size_t WIRE_PKT = WIRE_HDR + PAYLOAD;

// Skip second copy when seq % 39 == 38. Tuned so 30s (1500 frames) stays
// under the 2.0x byte cap: 1500 + (1500-38) copies * 162B <= 2*1500*160.
constexpr int DUP_SKIP_MOD = 39;

// Pack one media datagram for the relay.
void send_media(int fd, const sockaddr_in& dst, uint32_t seq,
                const uint8_t* payload) {
    uint8_t pkt[WIRE_PKT];
    uint16_t be = htons(static_cast<uint16_t>(seq & 0xffffu));
    std::memcpy(pkt, &be, 2);
    std::memcpy(pkt + 2, payload, PAYLOAD);
    sendto(fd, pkt, WIRE_PKT, 0, reinterpret_cast<const sockaddr*>(&dst),
           sizeof dst);
}

}  // namespace

int main() {
    int in_fd = socket(AF_INET, SOCK_DGRAM, 0);   // from harness
    int out_fd = socket(AF_INET, SOCK_DGRAM, 0);  // to relay
    int fb_fd = socket(AF_INET, SOCK_DGRAM, 0);   // feedback (drain only)
    if (in_fd < 0 || out_fd < 0 || fb_fd < 0) return 1;

    // Must bind 47010 before the harness starts sending frames.
    sockaddr_in in_addr{};
    in_addr.sin_family = AF_INET;
    in_addr.sin_port = htons(PORT_HARNESS_IN);
    in_addr.sin_addr.s_addr = inet_addr("127.0.0.1");
    if (bind(in_fd, reinterpret_cast<sockaddr*>(&in_addr), sizeof in_addr) < 0)
        return 1;

    // Bind feedback even though we ignore it — keeps the port claimed and
    // avoids leftover datagrams filling a kernel buffer if a future design
    // adds NACKs.
    sockaddr_in fb_addr{};
    fb_addr.sin_family = AF_INET;
    fb_addr.sin_port = htons(PORT_FEEDBACK_IN);
    fb_addr.sin_addr.s_addr = inet_addr("127.0.0.1");
    if (bind(fb_fd, reinterpret_cast<sockaddr*>(&fb_addr), sizeof fb_addr) < 0)
        return 1;

    sockaddr_in relay{};
    relay.sin_family = AF_INET;
    relay.sin_port = htons(PORT_RELAY_OUT);
    relay.sin_addr.s_addr = inet_addr("127.0.0.1");

    uint8_t buf[2048];

    // Harness kills us when the run ends; forever-loop is intentional.
    for (;;) {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(in_fd, &rfds);
        FD_SET(fb_fd, &rfds);
        int maxfd = in_fd > fb_fd ? in_fd : fb_fd;
        timeval tv{1, 0};

        if (select(maxfd + 1, &rfds, nullptr, nullptr, &tv) <= 0) continue;

        // Drop any feedback so the socket never backs up.
        if (FD_ISSET(fb_fd, &rfds))
            recvfrom(fb_fd, buf, sizeof buf, 0, nullptr, nullptr);

        if (!FD_ISSET(in_fd, &rfds)) continue;

        ssize_t n = recvfrom(in_fd, buf, sizeof buf, 0, nullptr, nullptr);
        if (n < static_cast<ssize_t>(HARNESS_PKT)) continue;

        // Harness framing: big-endian uint32 seq, then 160 secret bytes.
        uint32_t seq;
        std::memcpy(&seq, buf, 4);
        seq = ntohl(seq);
        const uint8_t* payload = buf + 4;

        // Copy #1: send as soon as the frame exists (cannot send early).
        send_media(out_fd, relay, seq, payload);

        // Copy #2: immediate second shot. Relay treats it as a new packet
        // with its own drop/delay draw. Skipping 1/39 keeps overhead legal.
        if (static_cast<int>(seq % DUP_SKIP_MOD) != (DUP_SKIP_MOD - 1))
            send_media(out_fd, relay, seq, payload);
    }
}
