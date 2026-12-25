/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: src/net/net.c
 * Description: Ethernet, ARP, IPv4 and ICMP echo
 *
 * Numbers in a frame are big-endian and can sit at any offset, so they are read
 * and written a byte at a time. Everything in a received frame can be wrong:
 * each length is checked before what it covers is read.
 * ============================================================================ */

#include <aeos/net.h>
#include <aeos/virtio_net.h>
#include <aeos/kprintf.h>
#include <aeos/process.h>
#include <aeos/scheduler.h>
#include <aeos/spinlock.h>
#include <aeos/string.h>
#include <aeos/timer.h>

static inline void wbe16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xff);
}

static inline uint16_t rbe16(const uint8_t *p)
{
    return (uint16_t)((p[0] << 8) | p[1]);
}

uint16_t inet_csum(const uint8_t *data, uint32_t len)
{
    uint32_t sum = 0;
    while (len > 1) {
        sum += (uint16_t)((data[0] << 8) | data[1]);
        data += 2;
        len -= 2;
    }
    if (len) {
        sum += (uint16_t)(data[0] << 8);   /* odd trailing byte, low half zero */
    }
    while (sum >> 16) {
        sum = (sum & 0xFFFF) + (sum >> 16);
    }
    return (uint16_t)(~sum);
}

int arp_build_reply(const uint8_t *req, uint32_t req_len,
                    const uint8_t our_mac[6], const uint8_t our_ip[4],
                    uint8_t *out)
{
    if (req_len < ARP_FRAME_LEN) {
        return 0;
    }
    if (rbe16(req + ETH_OFF_ETHERTYPE) != ETHERTYPE_ARP) {
        return 0;
    }
    const uint8_t *arp = req + ETH_HDR_LEN;
    if (rbe16(arp + ARP_OFF_OPCODE) != ARP_OP_REQUEST) {
        return 0;
    }
    if (memcmp(arp + ARP_OFF_TARGET_IP, our_ip, IP_ADDR_LEN) != 0) {
        return 0;
    }

    const uint8_t *req_sender_mac = arp + ARP_OFF_SENDER_MAC;
    const uint8_t *req_sender_ip  = arp + ARP_OFF_SENDER_IP;

    memcpy(out + ETH_OFF_DST, req_sender_mac, MAC_ADDR_LEN);
    memcpy(out + ETH_OFF_SRC, our_mac, MAC_ADDR_LEN);
    wbe16(out + ETH_OFF_ETHERTYPE, ETHERTYPE_ARP);

    uint8_t *oarp = out + ETH_HDR_LEN;
    wbe16(oarp + ARP_OFF_HTYPE, ARP_HTYPE_ETHERNET);
    wbe16(oarp + ARP_OFF_PTYPE, ETHERTYPE_IPV4);
    oarp[ARP_OFF_HLEN] = ARP_HLEN_ETHERNET;
    oarp[ARP_OFF_PLEN] = ARP_PLEN_IPV4;
    wbe16(oarp + ARP_OFF_OPCODE, ARP_OP_REPLY);
    memcpy(oarp + ARP_OFF_SENDER_MAC, our_mac, MAC_ADDR_LEN);
    memcpy(oarp + ARP_OFF_SENDER_IP, our_ip, IP_ADDR_LEN);
    memcpy(oarp + ARP_OFF_TARGET_MAC, req_sender_mac, MAC_ADDR_LEN);
    memcpy(oarp + ARP_OFF_TARGET_IP, req_sender_ip, IP_ADDR_LEN);

    return ARP_FRAME_LEN;
}

static const uint8_t our_ip[IP_ADDR_LEN] = { OUR_IP_0, OUR_IP_1, OUR_IP_2, OUR_IP_3 };

/* What the threads that called arp_resolve and net_ping are waiting for. The net
 * thread fills in the answers. Both run on core 0, so masking interrupts keeps
 * one from seeing the other's half-done update. */
static volatile bool    arp_pending;
static volatile bool    arp_got;
static uint8_t          arp_want_ip[IP_ADDR_LEN];
static uint8_t          arp_got_mac[MAC_ADDR_LEN];

static volatile bool    ping_pending;
static volatile bool    ping_got;
static uint16_t         ping_id;
static uint16_t         ping_seq;

#define NET_WAIT_MS     2000

/* Sleep until the net thread sets done. Returns false if that takes too long. */
static bool wait_for(volatile bool *done)
{
    uint64_t deadline = timer_get_uptime_ms() + NET_WAIT_MS;

    while (!*done) {
        if (timer_get_uptime_ms() >= deadline) {
            return false;
        }
        sleep_ms(10);
    }
    return true;
}

/* The caller has checked that the frame is long enough for ARP. */
static void net_handle_arp(const uint8_t *frame, uint32_t len)
{
    const uint8_t *arp = frame + ETH_HDR_LEN;
    uint16_t op = rbe16(arp + ARP_OFF_OPCODE);

    if (op == ARP_OP_REQUEST) {
        uint8_t our_mac[MAC_ADDR_LEN];
        virtio_net_get_mac(our_mac);
        uint8_t reply[ARP_FRAME_LEN];
        int rlen = arp_build_reply(frame, len, our_mac, our_ip, reply);
        if (rlen == ARP_FRAME_LEN) {
            net_tx(reply, (uint32_t)rlen);
        }
        return;
    }

    if (op == ARP_OP_REPLY) {
        /* Only an answer to a question we asked, or anyone could hand us a wrong
         * address. */
        const uint8_t *sender_ip  = arp + ARP_OFF_SENDER_IP;
        const uint8_t *sender_mac = arp + ARP_OFF_SENDER_MAC;
        uint64_t flags = irq_save();
        if (arp_pending && !arp_got &&
            memcmp(sender_ip, arp_want_ip, IP_ADDR_LEN) == 0) {
            memcpy(arp_got_mac, sender_mac, MAC_ADDR_LEN);
            arp_got = true;
        }
        irq_restore(flags);
    }
}

static void net_handle_ipv4(const uint8_t *frame, uint32_t len)
{
    if (len < ETH_HDR_LEN + IP_HDR_MIN_LEN) {
        return;
    }
    const uint8_t *ip = frame + ETH_HDR_LEN;

    /* The header's own length, in 32-bit words. */
    uint32_t ihl_bytes = (uint32_t)(ip[IP_OFF_VER_IHL] & 0x0f) * 4;
    if (ihl_bytes < IP_HDR_MIN_LEN) {
        return;
    }
    if (ETH_HDR_LEN + ihl_bytes > len) {
        return;
    }

    uint32_t total_length = rbe16(ip + IP_OFF_TOTAL_LEN);
    if (ETH_HDR_LEN + total_length > len) {
        return;
    }
    /* Without this, a total_length smaller than the header makes icmp_len below
     * wrap to nearly 4 GB, and the checksum runs off the end of the stack. */
    if (total_length < ihl_bytes + ICMP_HDR_LEN) {
        return;
    }

    if (ip[IP_OFF_PROTO] != IP_PROTO_ICMP) {
        return;
    }

    if (ETH_HDR_LEN + ihl_bytes + ICMP_HDR_LEN > len) {
        return;
    }
    const uint8_t *icmp = ip + ihl_bytes;
    uint8_t type = icmp[ICMP_OFF_TYPE];

    if (type == ICMP_TYPE_ECHO_REQUEST) {
        if (memcmp(ip + IP_OFF_DST, our_ip, IP_ADDR_LEN) != 0) {
            return;
        }
        /* Send it back with the addresses swapped, type 0 and new checksums. */
        uint32_t icmp_len = total_length - ihl_bytes;
        uint32_t reply_len = ETH_HDR_LEN + ihl_bytes + icmp_len;

        uint8_t reply[NET_RX_BUF_SIZE];
        if (reply_len > sizeof(reply)) {
            return;
        }
        memcpy(reply, frame, reply_len);

        memcpy(reply + ETH_OFF_DST, frame + ETH_OFF_SRC, MAC_ADDR_LEN);
        memcpy(reply + ETH_OFF_SRC, frame + ETH_OFF_DST, MAC_ADDR_LEN);
        uint8_t *rip = reply + ETH_HDR_LEN;
        memcpy(rip + IP_OFF_SRC, ip + IP_OFF_DST, IP_ADDR_LEN);
        memcpy(rip + IP_OFF_DST, ip + IP_OFF_SRC, IP_ADDR_LEN);
        uint8_t *ricmp = rip + ihl_bytes;
        ricmp[ICMP_OFF_TYPE] = ICMP_TYPE_ECHO_REPLY;
        wbe16(ricmp + ICMP_OFF_CHECKSUM, 0);
        wbe16(ricmp + ICMP_OFF_CHECKSUM, inet_csum(ricmp, icmp_len));
        wbe16(rip + IP_OFF_CHECKSUM, 0);
        wbe16(rip + IP_OFF_CHECKSUM, inet_csum(rip, ihl_bytes));

        net_tx(reply, reply_len);
        return;
    }

    if (type == ICMP_TYPE_ECHO_REPLY) {
        uint16_t id  = rbe16(icmp + ICMP_OFF_ID);
        uint16_t seq = rbe16(icmp + ICMP_OFF_SEQ);
        uint64_t flags = irq_save();
        if (ping_pending && id == ping_id && seq == ping_seq) {
            ping_got = true;
        }
        irq_restore(flags);
    }
}

void net_rx_dispatch(const uint8_t *frame, uint32_t len)
{
    if (len < ETH_HDR_LEN) {
        return;
    }

    uint16_t ethertype = rbe16(frame + ETH_OFF_ETHERTYPE);

    if (ethertype == ETHERTYPE_ARP) {
        if (len < ARP_FRAME_LEN) {
            return;
        }
        net_handle_arp(frame, len);
    } else if (ethertype == ETHERTYPE_IPV4) {
        net_handle_ipv4(frame, len);
    }
}

int arp_resolve(const uint8_t target_ip[4], uint8_t out_mac[6])
{
    if (!virtio_net_available()) {
        return -1;
    }

    uint8_t our_mac[MAC_ADDR_LEN];
    virtio_net_get_mac(our_mac);

    uint64_t flags = irq_save();
    memcpy(arp_want_ip, target_ip, IP_ADDR_LEN);
    arp_got = false;
    arp_pending = true;
    irq_restore(flags);

    uint8_t req[ARP_FRAME_LEN];
    memset(req, 0, sizeof(req));
    memset(req + ETH_OFF_DST, 0xff, MAC_ADDR_LEN);
    memcpy(req + ETH_OFF_SRC, our_mac, MAC_ADDR_LEN);
    wbe16(req + ETH_OFF_ETHERTYPE, ETHERTYPE_ARP);
    uint8_t *arp = req + ETH_HDR_LEN;
    wbe16(arp + ARP_OFF_HTYPE, ARP_HTYPE_ETHERNET);
    wbe16(arp + ARP_OFF_PTYPE, ETHERTYPE_IPV4);
    arp[ARP_OFF_HLEN] = ARP_HLEN_ETHERNET;
    arp[ARP_OFF_PLEN] = ARP_PLEN_IPV4;
    wbe16(arp + ARP_OFF_OPCODE, ARP_OP_REQUEST);
    memcpy(arp + ARP_OFF_SENDER_MAC, our_mac, MAC_ADDR_LEN);
    memcpy(arp + ARP_OFF_SENDER_IP, our_ip, IP_ADDR_LEN);
    memcpy(arp + ARP_OFF_TARGET_IP, target_ip, IP_ADDR_LEN);

    net_tx(req, ARP_FRAME_LEN);

    int result = -1;
    if (wait_for(&arp_got)) {
        memcpy(out_mac, arp_got_mac, MAC_ADDR_LEN);
        result = 0;
    }
    arp_pending = false;
    return result;
}

static int icmp_send_echo(const uint8_t dst_ip[4], const uint8_t dst_mac[6],
                   uint16_t id, uint16_t seq)
{
    if (!virtio_net_available()) {
        return -1;
    }

    uint8_t our_mac[MAC_ADDR_LEN];
    virtio_net_get_mac(our_mac);

    uint32_t frame_len = ETH_HDR_LEN + IP_HDR_MIN_LEN + ICMP_HDR_LEN;
    uint8_t frame[ETH_HDR_LEN + IP_HDR_MIN_LEN + ICMP_HDR_LEN];
    memset(frame, 0, sizeof(frame));

    memcpy(frame + ETH_OFF_DST, dst_mac, MAC_ADDR_LEN);
    memcpy(frame + ETH_OFF_SRC, our_mac, MAC_ADDR_LEN);
    wbe16(frame + ETH_OFF_ETHERTYPE, ETHERTYPE_IPV4);

    uint8_t *ip = frame + ETH_HDR_LEN;
    ip[IP_OFF_VER_IHL] = IP_VER_IHL_DEFAULT;
    wbe16(ip + IP_OFF_TOTAL_LEN, (uint16_t)(IP_HDR_MIN_LEN + ICMP_HDR_LEN));
    ip[IP_OFF_TTL]   = IP_TTL_DEFAULT;
    ip[IP_OFF_PROTO] = IP_PROTO_ICMP;
    memcpy(ip + IP_OFF_SRC, our_ip, IP_ADDR_LEN);
    memcpy(ip + IP_OFF_DST, dst_ip, IP_ADDR_LEN);
    wbe16(ip + IP_OFF_CHECKSUM, 0);
    wbe16(ip + IP_OFF_CHECKSUM, inet_csum(ip, IP_HDR_MIN_LEN));

    uint8_t *icmp = ip + IP_HDR_MIN_LEN;
    icmp[ICMP_OFF_TYPE] = ICMP_TYPE_ECHO_REQUEST;
    icmp[ICMP_OFF_CODE] = 0;
    wbe16(icmp + ICMP_OFF_ID, id);
    wbe16(icmp + ICMP_OFF_SEQ, seq);
    wbe16(icmp + ICMP_OFF_CHECKSUM, 0);
    wbe16(icmp + ICMP_OFF_CHECKSUM, inet_csum(icmp, ICMP_HDR_LEN));

    return net_tx(frame, frame_len);
}

int net_ping(const uint8_t dst_ip[4])
{
    if (!virtio_net_available()) {
        return -1;
    }

    /* Everything goes through the gateway. */
    uint8_t gw_ip[IP_ADDR_LEN] = { GW_IP_0, GW_IP_1, GW_IP_2, GW_IP_3 };
    uint8_t next_hop_mac[MAC_ADDR_LEN];
    if (arp_resolve(gw_ip, next_hop_mac) != 0) {
        return -1;
    }

    static uint16_t next_seq;
    uint16_t id = 0x1234;
    uint16_t seq = ++next_seq;

    uint64_t flags = irq_save();
    ping_id = id;
    ping_seq = seq;
    ping_got = false;
    ping_pending = true;
    irq_restore(flags);

    int result = -1;
    if (icmp_send_echo(dst_ip, next_hop_mac, id, seq) == 0 && wait_for(&ping_got)) {
        result = 0;
    }
    ping_pending = false;
    return result;
}

/* The driver has no receive interrupt, so this looks for frames on every tick. */
static void net_thread(void)
{
    static uint8_t frame[NET_RX_BUF_SIZE];
    uint32_t len = 0;

    while (1) {
        while (net_rx_poll(frame, &len) == 1) {
            net_rx_dispatch(frame, len);
        }
        sleep_ms(10);
    }
}

void net_start(void)
{
    process_create(net_thread, "net", false);
}

/* ============================================================================
 * End of net.c
 * ============================================================================ */
