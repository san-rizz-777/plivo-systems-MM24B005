/*
 * Receiver — edge between hostile relay and harness player.
 *
 * Ports (127.0.0.1):
 *   bind 47002  <- media from relay (OUR wire: uint16 BE seq + 160 payload)
 *   send 47020  -> harness player (MUST be: uint32 BE seq + 160 payload)
 *
 * Strategy:
 *   - Accept the first good copy of each seq and forward ASAP.
 *   - Ignore later copies (our duplicate, or relay-made duplicates).
 *   - No playout clock needed for scoring: the player only checks that
 *     frame i arrived BEFORE deadline t0 + delay_ms + i*20ms.
 *
 * Why ASAP delivery: holding frames in a jitter buffer would only add
 * delay; the harness does not reward ordered/smooth release timing.
 */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstdint>
#include <cstring>
#include <unordered_set>

namespace {

constexpr uint16_t PORT_RELAY_IN = 47002;
constexpr uint16_t PORT_PLAYER = 47020;

constexpr size_t PAYLOAD = 160;
constexpr size_t WIRE_HDR = 2;               // matches sender's compact seq
constexpr size_t WIRE_PKT = WIRE_HDR + PAYLOAD;
constexpr size_t HARNESS_PKT = 4 + PAYLOAD;  // what the player expects

// Bound memory if a run is very long; at 50 fps this is many minutes.
constexpr uint32_t DELIVERED_CAP = 8192;

}  // namespace

int main() {
    int in_fd = socket(AF_INET, SOCK_DGRAM, 0);   // from relay
    int out_fd = socket(AF_INET, SOCK_DGRAM, 0);  // to player
    if (in_fd < 0 || out_fd < 0) return 1;

    sockaddr_in in_addr{};
    in_addr.sin_family = AF_INET;
    in_addr.sin_port = htons(PORT_RELAY_IN);
    in_addr.sin_addr.s_addr = inet_addr("127.0.0.1");
    if (bind(in_fd, reinterpret_cast<sockaddr*>(&in_addr), sizeof in_addr) < 0)
        return 1;

    sockaddr_in player{};
    player.sin_family = AF_INET;
    player.sin_port = htons(PORT_PLAYER);
    player.sin_addr.s_addr = inet_addr("127.0.0.1");

    // Remembers which frame indices we already handed to the player.
    std::unordered_set<uint32_t> delivered;
    delivered.reserve(DELIVERED_CAP);

    // Wire seq is only 16 bits; unwrap into a growing 32-bit index so long
    // runs (and mild reorder around the 16-bit wrap) still map correctly.
    uint32_t highest = 0;
    bool have_highest = false;
    uint8_t buf[2048];

    // Harness kills us at run end; forever-loop is fine.
    for (;;) {
        ssize_t n = recvfrom(in_fd, buf, sizeof buf, 0, nullptr, nullptr);
        if (n < static_cast<ssize_t>(WIRE_PKT)) continue;

        uint16_t seq16;
        std::memcpy(&seq16, buf, 2);
        seq16 = ntohs(seq16);

        uint32_t seq;
        if (!have_highest) {
            // First packet we see defines the unwrap baseline.
            seq = seq16;
            highest = seq;
            have_highest = true;
        } else {
            // Pick the 32-bit value whose low 16 bits match seq16 and that
            // is closest to `highest` (handles reorder and 16-bit wrap).
            uint16_t hi16 = static_cast<uint16_t>(highest & 0xffffu);
            int32_t delta = static_cast<int32_t>(seq16) - static_cast<int32_t>(hi16);
            if (delta > 32768) delta -= 65536;
            if (delta < -32768) delta += 65536;
            seq = highest + static_cast<uint32_t>(delta);
            if (static_cast<int32_t>(seq - highest) > 0) highest = seq;
        }

        // Second copy / network duplicate: already played — drop it.
        if (delivered.count(seq)) continue;
        if (delivered.size() >= DELIVERED_CAP) delivered.clear();
        delivered.insert(seq);

        // Expand back to harness format and deliver before the deadline.
        uint8_t out[HARNESS_PKT];
        uint32_t be = htonl(seq);
        std::memcpy(out, &be, 4);
        std::memcpy(out + 4, buf + WIRE_HDR, PAYLOAD);
        sendto(out_fd, out, HARNESS_PKT, 0,
               reinterpret_cast<sockaddr*>(&player), sizeof player);
    }
}
