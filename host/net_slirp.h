#ifndef HENGEVM_NET_SLIRP_H
#define HENGEVM_NET_SLIRP_H

#include "machine.h"
#include "virtio_net.h"

/* Before hv_net_attach: the Unix socket behind the guest's 10.0.2.4:80 (share.c). */
void hv_net_set_share_socket(const char *path);
/* User-mode NAT for the guest's virtio-net (see net_slirp.c). Returns 0 on success. */
int hv_net_attach(HvMachine *m, HvVirtioNet *n);
/* CPU thread, from the board's tick: hand frames for the guest to the device. */
void hv_net_poll(void);
/* Any thread: dynamically forward [::1]/127.0.0.1:host_port -> 10.0.2.15:guest_port (e.g. OAuth callbacks). */
void hv_net_add_hostfwd(int host_port, int guest_port);

/* iPad addition: a second guest NIC on the same NAT (the USB NCM adapter, which Windows drives with its
   inbox driver). Frames for its MAC, and broadcasts, go to rx (CPU thread); the rest go to virtio-net while
   its driver runs. Call after hv_net_attach. */
void hv_net_attach_usb(int (*rx)(void *opaque, const uint8_t *frame, uint32_t len), void *opaque, const uint8_t mac[6]);
/* CPU thread: the USB adapter sent a frame (same path as virtio-net's transmit). */
void hv_net_usb_transmit(void *opaque, const uint8_t *frame, uint32_t len);

extern uint64_t hv_net_tx_frames, hv_net_rx_frames;

#endif
