#ifndef HENGEVM_XHCI_H
#define HENGEVM_XHCI_H

#include <pthread.h>

#include "pcie.h"

/* xHCI 1.0 USB host controller (MSI-X + INTx) with:
   - Port 1: USB HID Boot Keyboard
   - Port 2: USB HID Absolute Tablet (0..32767 X/Y, L/R/M buttons, scroll wheel)
   - Port 3: USB HID multi-touch touch screen (10 contacts, iPad addition)
   - Port 4: USB CDC NCM Ethernet adapter (high speed, iPad addition)
   Zero guest drivers required in EDK2 UEFI or Windows 11 ARM64: Windows 11 has inbox drivers for all
   four (kbdhid, mouhid, the HID touch screen stack and UsbNcm). */
#define HV_XHCI_SLOTS 8
#define HV_XHCI_PORTS 4
#define HV_XHCI_INTRS 4
#define HV_XHCI_EPS 32 /* device context index 1..31 */
#define HV_XHCI_REPORTS 256
#define HV_XHCI_TOUCH_REPORTS 128
#define HV_XHCI_TOUCH_LEN 64
#define HV_XHCI_TOUCH_MAX 10
#define HV_XHCI_NCM_QUEUE 256
#define HV_XHCI_NCM_OUT_MAX 65536

typedef struct HvXhciRing {
    uint64_t dequeue; /* guest PA of the next TRB */
    int ccs;          /* consumer cycle state */
} HvXhciRing;

typedef struct HvXhciSlot {
    int used;
    int port;         /* 1 = keyboard, 2 = tablet, 3 = touch screen, 4 = NCM network */
    int configured;
    uint8_t protocol; /* 0 = boot, 1 = report */
    uint8_t idle;
    uint8_t alt[4];   /* alternate setting chosen for interfaces 0..3 */
    HvXhciRing ep[HV_XHCI_EPS];
    int ep_running[HV_XHCI_EPS];
} HvXhciSlot;

typedef struct HvXhci {
    HvPciDev pci;
    HvMachine *m;
    /* operational */
    uint32_t usbcmd, usbsts, dnctrl, config;
    uint64_t dcbaap;
    HvXhciRing cmd;
    int cmd_running;
    uint32_t portsc[HV_XHCI_PORTS];
    /* interrupters and their event rings */
    struct HvXhciIntr {
        uint32_t iman, imod, erstsz;
        uint64_t erstba, erdp;
        uint64_t seg_base;
        uint32_t seg_size, seg_index, index;
        int pcs;
    } intr[HV_XHCI_INTRS];

    HvXhciSlot slots[HV_XHCI_SLOTS + 1];
    int kbd_slot;
    int tab_slot;
    int touch_slot;
    int ncm_slot;

    pthread_mutex_t mu;
    /* Port 1 keyboard reports (8 bytes each) */
    uint8_t reports[HV_XHCI_REPORTS][8];
    uint32_t rhead, rtail;
    uint8_t state[8];
    /* Port 2 absolute tablet reports (6 bytes: buttons, x_lo, x_hi, y_lo, y_hi, wheel) */
    uint8_t tab_reports[HV_XHCI_REPORTS][6];
    uint32_t thead, ttail;
    uint8_t tab_state[6];
    /* Port 3 touch screen input reports (report ID 1, 64 bytes) */
    uint8_t touch_reports[HV_XHCI_TOUCH_REPORTS][HV_XHCI_TOUCH_LEN];
    uint32_t chead, ctail;
    uint8_t touch_state[HV_XHCI_TOUCH_LEN];
    /* Port 4 NCM: Ethernet frames waiting for the guest, notifications, the NTB being received */
    uint8_t *ncm_rx[HV_XHCI_NCM_QUEUE];
    uint16_t ncm_rx_len[HV_XHCI_NCM_QUEUE];
    uint32_t nhead, ntail;
    uint8_t ncm_notes[4][16];
    uint8_t ncm_note_len[4];
    uint32_t nnhead, nntail;
    uint16_t ncm_seq;
    int ncm_link;     /* the guest selected the data interface's alternate setting 1 */
    uint8_t *ncm_out;
    void (*ncm_tx)(void *opaque, const uint8_t *frame, uint32_t len);
    void *ncm_tx_opaque;
    uint64_t ncm_tx_frames, ncm_rx_frames;

    uint64_t delivered;
} HvXhci;

HvXhci *hv_xhci_create(HvMachine *m, HvPcie *bus);
/* Any thread: HID usage page 7 key down/up (e.g. 4 = A; 0xe0-0xe7 modifiers). */
void hv_xhci_key(HvXhci *x, uint8_t usage, int down);
/* Any thread: Linux input key code down/up. */
void hv_xhci_key_linux(HvXhci *x, uint16_t code, int down);
/* Any thread: USB HID Absolute Tablet event (x, y in 0..32767; buttons bit0=L, bit1=R, bit2=M; wheel -127..127). */
void hv_xhci_tablet(HvXhci *x, int abs_x, int abs_y, uint8_t buttons, int8_t wheel);
/* iPad addition: one touch screen frame. Every contact still touching has tip = 1; a contact that just
   lifted is sent once more with tip = 0, then left out. ids 0..127, x and y 0..32767. */
typedef struct HvXhciTouch {
    uint8_t id, tip;
    uint16_t x, y;
} HvXhciTouch;
void hv_xhci_touch(HvXhci *x, int count, const HvXhciTouch *c);
/* 1 once Windows has started the touch screen's interrupt endpoint. */
int hv_xhci_touch_ready(HvXhci *x);
/* iPad addition: the USB network adapter. tx gets every Ethernet frame the guest sends (CPU thread). */
void hv_xhci_ncm_set_tx(HvXhci *x, void (*tx)(void *opaque, const uint8_t *frame, uint32_t len), void *opaque);
/* Any thread: an Ethernet frame for the guest. Returns 1 if queued, 0 if dropped (link down or full). */
int hv_xhci_ncm_receive(void *xhci, const uint8_t *frame, uint32_t len);
/* 1 while Windows has the adapter's data interface open (its UsbNcm driver is running). */
int hv_xhci_ncm_active(HvXhci *x);
/* The adapter's MAC address (also its iMACAddress string). */
extern const uint8_t hv_xhci_ncm_mac[6];
/* CPU thread: hand waiting keyboard & tablet reports to the guest. */
void hv_xhci_poll(HvXhci *x);

#endif
