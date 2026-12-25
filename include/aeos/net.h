/* ============================================================================
 * AEOS - Abdalla's Educational Operating System
 * File: include/aeos/net.h
 * Description: Ethernet, ARP, IPv4 and ICMP echo: header layouts and interface
 * ============================================================================ */

#ifndef AEOS_NET_H
#define AEOS_NET_H

#include <aeos/types.h>

/* --------------------------------------------------------------------------
 * Ethernet header (14 bytes). off 0 dst MAC[6], off 6 src MAC[6],
 * off 12 ethertype[2 BE].
 * -------------------------------------------------------------------------- */
#define ETH_HDR_LEN        14
#define ETH_OFF_DST        0
#define ETH_OFF_SRC        6
#define ETH_OFF_ETHERTYPE  12
#define ETHERTYPE_ARP      0x0806
#define ETHERTYPE_IPV4     0x0800

/* --------------------------------------------------------------------------
 * ARP packet (28 bytes, after the 14-byte Ethernet header). Offsets are
 * relative to the start of the ARP packet (i.e. ETH_HDR_LEN + ARP_OFF_*).
 * -------------------------------------------------------------------------- */
#define ARP_LEN            28
#define ARP_OFF_HTYPE      0   /* [2 BE] = 1 (Ethernet) */
#define ARP_OFF_PTYPE      2   /* [2 BE] = 0x0800 (IPv4) */
#define ARP_OFF_HLEN       4   /* [1] = 6 */
#define ARP_OFF_PLEN       5   /* [1] = 4 */
#define ARP_OFF_OPCODE     6   /* [2 BE] 1=request 2=reply */
#define ARP_OFF_SENDER_MAC 8   /* [6] */
#define ARP_OFF_SENDER_IP  14  /* [4] */
#define ARP_OFF_TARGET_MAC 18  /* [6] (zero in a request) */
#define ARP_OFF_TARGET_IP  24  /* [4] */
#define ARP_OP_REQUEST     1
#define ARP_OP_REPLY       2
#define ARP_HTYPE_ETHERNET 1
#define ARP_HLEN_ETHERNET  6
#define ARP_PLEN_IPV4      4

#define ARP_FRAME_LEN      (ETH_HDR_LEN + ARP_LEN)

/* --------------------------------------------------------------------------
 * IPv4 header (20 bytes). Offsets relative to the IPv4 header start
 * (ETH_HDR_LEN + IP_OFF_*).
 * -------------------------------------------------------------------------- */
#define IP_HDR_MIN_LEN     20
#define IP_OFF_VER_IHL     0   /* [1] = 0x45 (v4, IHL 5 = 20 bytes) */
#define IP_OFF_DSCP_ECN    1   /* [1] = 0 */
#define IP_OFF_TOTAL_LEN   2   /* [2 BE] = 20 + payload */
#define IP_OFF_ID          4   /* [2 BE] = 0 */
#define IP_OFF_FLAGS_FRAG  6   /* [2 BE] = 0 */
#define IP_OFF_TTL         8   /* [1] = 64 */
#define IP_OFF_PROTO       9   /* [1] = 1 (ICMP) */
#define IP_OFF_CHECKSUM    10  /* [2 BE] over the 20-byte header only */
#define IP_OFF_SRC         12  /* [4] = 10.0.2.15 */
#define IP_OFF_DST         16  /* [4] = 10.0.2.2 */
#define IP_VER_IHL_DEFAULT 0x45
#define IP_TTL_DEFAULT     64
#define IP_PROTO_ICMP      1

/* --------------------------------------------------------------------------
 * ICMP echo (8-byte header + optional payload). Offsets relative to the ICMP
 * message start.
 * -------------------------------------------------------------------------- */
#define ICMP_HDR_LEN       8
#define ICMP_OFF_TYPE      0   /* [1] 8=echo request, 0=echo reply */
#define ICMP_OFF_CODE      1   /* [1] = 0 */
#define ICMP_OFF_CHECKSUM  2   /* [2 BE] over the ICMP header + payload */
#define ICMP_OFF_ID        4   /* [2 BE] identifier */
#define ICMP_OFF_SEQ       6   /* [2 BE] sequence */
#define ICMP_TYPE_ECHO_REQUEST 8
#define ICMP_TYPE_ECHO_REPLY   0

/* The addresses QEMU's user-mode network gives out: 10.0.2.15 for us, and
 * 10.0.2.2 for the gateway. */
#define OUR_IP_0 10
#define OUR_IP_1 0
#define OUR_IP_2 2
#define OUR_IP_3 15
#define GW_IP_0  10
#define GW_IP_1  0
#define GW_IP_2  2
#define GW_IP_3  2
#define IP_ADDR_LEN  4
#define MAC_ADDR_LEN 6

/**
 * The Internet checksum of data, for an IPv4 header or an ICMP message. Its own
 * field has to be zero while it is computed.
 */
uint16_t inet_csum(const uint8_t *data, uint32_t len);

/**
 * If req is an ARP request for our_ip, write the reply into out, which holds
 * ARP_FRAME_LEN bytes, and return that length. For anything else return 0 and
 * leave out alone.
 */
int arp_build_reply(const uint8_t *req, uint32_t req_len,
                    const uint8_t our_mac[6], const uint8_t our_ip[4],
                    uint8_t *out);

/**
 * Act on a received Ethernet frame: answer ARP and ping, take the replies we are
 * waiting for, and drop the rest.
 */
void net_rx_dispatch(const uint8_t *frame, uint32_t len);

/**
 * Ask who has target_ip and wait up to two seconds for the answer. Returns 0 and
 * the address, or -1.
 */
int arp_resolve(const uint8_t target_ip[4], uint8_t out_mac[6]);

/**
 * Send one ping and wait up to two seconds for the answer. Returns 0 if it came,
 * -1 if not or if there is no network device.
 */
int net_ping(const uint8_t dst_ip[4]);

/**
 * Start the thread that receives frames. Without it nothing above gets an
 * answer.
 */
void net_start(void);

#endif /* AEOS_NET_H */
