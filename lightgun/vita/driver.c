// The RS3 light guns on the Vita and Vita TV: a kernel plugin, because the system gives a program the movements of a USB mouse only. One slot for each gun, also behind a hub.
// NOT RUN YET with a gun (README.md says what is to be found out). Everything after attach() goes from one completed request to the next, so nothing here waits inside the USB system.
#include "lightgun_usb.h"
#include <psp2kern/kernel/cpu.h>
#include <psp2kern/kernel/modulemgr.h>
#include <psp2kern/kernel/sysmem.h>
#include <psp2kern/kernel/threadmgr.h>
#include <psp2kern/usbd.h>
#include <string.h>

enum { kGuns = 4, kEvents = 256, kVendor = 0x0483, kFirstProduct = 0x5750, kSent = 1, kAsked = 2 };
typedef struct Gun {
    uint8_t in[64] __attribute__((aligned(64))), out[64] __attribute__((aligned(64))), control[256] __attribute__((aligned(64))), port[64] __attribute__((aligned(64)));
    int device; uint32_t id;                                // id 0: the slot is free
    SceUID control_pipe, in_pipe, out_pipe, port_pipe;      // port: what the gun says on its serial side, read and dropped
    uint16_t product; uint8_t strings[2], cdc, in_size, configuration, location[16];
    int here, ready, broken;                                // here: its arrival was told; ready: takes commands; broken: a request never came back, its buffer is still in use
    int32_t result;
} Gun;
static Gun guns[kGuns];
static uint32_t last_id;
static LightgunEvent events[kEvents]; static unsigned first_event, event_count;
static SceUID arrived_flag, done_flag, busy;                // done_flag: two bits for each slot. busy: one command or string at a time in the whole driver
static SceKernelSpinlock lock;

static void push(const LightgunEvent* e) {
    const SceKernelIntrStatus s = ksceKernelSpinlockLowLockCpuSuspendIntr(&lock);
    if (event_count == kEvents) { first_event = (first_event + 1) % kEvents; --event_count; }   // nobody reads: the oldest goes
    events[(first_event + event_count++) % kEvents] = *e;
    ksceKernelSpinlockLowUnlockCpuResumeIntr(&lock, s);
    ksceKernelSetEventFlag(arrived_flag, 1);
}
static void tell(const Gun* g, int kind) {
    LightgunEvent e; memset(&e, 0, sizeof e); e.gun = g->id; e.kind = kind; e.product = g->product; memcpy(e.data, g->location, sizeof e.data); push(&e);
}
// A callback gets the gun's number, not its slot: it may come after the gun has gone and another one has taken the slot.
static Gun* find(uint32_t id) { if (id) for (int i = 0; i < kGuns; ++i) if (guns[i].id == id) return &guns[i]; return NULL; }
static unsigned bit(const Gun* g, unsigned which) { return which << (2 * (g - guns)); }

static void reported(int32_t result, int32_t count, void* arg) {
    Gun* g = find((uint32_t)arg);
    if (!g || result != 0) return;                          // an error is not asked again: the gun is going, or it stays silent until it is plugged in anew
    if (count > 0) { LightgunEvent e; memset(&e, 0, sizeof e); e.gun = g->id; e.kind = LIGHTGUN_REPORT; e.size = count < 16 ? count : 16; memcpy(e.data, g->in, e.size); push(&e); }
    ksceUsbdInterruptTransfer(g->in_pipe, g->in, g->in_size, reported, arg);
}
static void said(int32_t result, int32_t count, void* arg) { Gun* g = find((uint32_t)arg); (void)count; if (g && result == 0) ksceUsbdBulkTransfer(g->port_pipe, g->port, 64, said, arg); }
static void request(Gun* g, uint8_t type, uint8_t what, uint16_t value, uint16_t index, uint16_t length, ksceUsbdDoneCallback then) {
    const SceUsbdDeviceRequest r = {type, what, value, index, length};
    ksceUsbdControlTransfer(g->control_pipe, &r, length ? g->control : NULL, then, (void*)g->id);
}
static void lines_set(int32_t result, int32_t count, void* arg) { Gun* g = find((uint32_t)arg); (void)result; (void)count; if (g) g->ready = 1; }   // a gun that refuses these two may still take commands
static void coding_set(int32_t result, int32_t count, void* arg) { Gun* g = find((uint32_t)arg); (void)result; (void)count; if (g) request(g, 0x21, 0x22, 3, g->cdc, 0, lines_set); }
static void configured(int32_t result, int32_t count, void* arg) {
    static const uint8_t coding[7] = {0x00, 0xC2, 0x01, 0x00, 0, 0, 8};   // 115200, 8N1
    Gun* g = find((uint32_t)arg); (void)count;
    if (!g || result != 0) return;
    g->here = 1; tell(g, LIGHTGUN_ARRIVED);
    ksceUsbdInterruptTransfer(g->in_pipe, g->in, g->in_size, reported, arg);
    ksceUsbdBulkTransfer(g->port_pipe, g->port, 64, said, arg);
    memcpy(g->control, coding, sizeof coding);
    request(g, 0x21, 0x20, 0, g->cdc, sizeof coding, coding_set);
}

static const SceUsbdDeviceDescriptor* is_gun(int device) {
    const SceUsbdDeviceDescriptor* d = ksceUsbdScanStaticDescriptor(device, NULL, SCE_USBD_DESCRIPTOR_DEVICE);
    return d && d->idVendor == kVendor && d->idProduct >= kFirstProduct && d->idProduct < kFirstProduct + 4 ? d : NULL;
}
static int probe(int device) { return is_gun(device) ? SCE_USBD_PROBE_SUCCEEDED : SCE_USBD_PROBE_FAILED; }
static void close_pipes(Gun* g) {
    SceUID* const pipes[4] = {&g->in_pipe, &g->out_pipe, &g->port_pipe, &g->control_pipe};
    for (int i = 0; i < 4; ++i) { if (*pipes[i] > 0) ksceUsbdClosePipe(*pipes[i]); *pipes[i] = 0; }
}
static int attach(int device) {
    const SceUsbdDeviceDescriptor* d = is_gun(device); Gun* g = NULL;
    const SceUsbdConfigurationDescriptor* c = ksceUsbdScanStaticDescriptor(device, NULL, SCE_USBD_DESCRIPTOR_CONFIGURATION);
    for (int i = 0; i < kGuns && !g; ++i) if (!guns[i].id) g = &guns[i];
    if (!d || !c || !g) return SCE_USBD_ATTACH_FAILED;
    memset(g, 0, sizeof *g);
    g->device = device; g->product = d->idProduct; g->strings[0] = d->iManufacturer; g->strings[1] = d->iProduct; g->configuration = c->bConfigurationValue;
    SceUsbdEndpointDescriptor *in = NULL, *out = NULL, *port = NULL;
    void* at = (void*)c;
    for (int n = 0; n < c->bNumInterfaces; ++n) {
        SceUsbdInterfaceDescriptor* i = ksceUsbdScanStaticDescriptor(device, at, SCE_USBD_DESCRIPTOR_INTERFACE);
        if (!i) break;
        at = i;
        if (i->bInterfaceClass == 2) g->cdc = i->bInterfaceNumber;
        for (int k = 0; k < i->bNumEndpoints; ++k) {
            SceUsbdEndpointDescriptor* e = ksceUsbdScanStaticDescriptor(device, at, SCE_USBD_DESCRIPTOR_ENDPOINT);
            if (!e) break;
            at = e;
            const int inward = e->bEndpointAddress & 0x80, type = e->bmAttributes & 3;
            if (i->bInterfaceClass == 3 && inward && type == 3 && !in) in = e;
            if (i->bInterfaceClass == 10 && type == 2) { if (inward) port = e; else out = e; }
        }
    }
    if (!in || !out || !port) return SCE_USBD_ATTACH_FAILED;
    g->in_size = in->wMaxPacketSize < 64 ? in->wMaxPacketSize : 64;
    uint8_t where[64]; memset(where, 0, sizeof where);      // how much the system writes is not documented
    if (ksceUsbdGetDeviceLocation(device, where) >= 0) memcpy(g->location, where, sizeof g->location);
    g->control_pipe = ksceUsbdOpenPipe(device, NULL); g->in_pipe = ksceUsbdOpenPipe(device, in); g->out_pipe = ksceUsbdOpenPipe(device, out); g->port_pipe = ksceUsbdOpenPipe(device, port);
    if (g->control_pipe <= 0 || g->in_pipe <= 0 || g->out_pipe <= 0 || g->port_pipe <= 0) { close_pipes(g); return SCE_USBD_ATTACH_FAILED; }
    if (!++last_id) ++last_id;
    g->id = last_id;
    request(g, 0x00, SCE_USBD_REQUEST_SET_CONFIGURATION, g->configuration, 0, 0, configured);
    return SCE_USBD_ATTACH_SUCCEEDED;
}
static int detach(int device) {
    for (int i = 0; i < kGuns; ++i) if (guns[i].id && guns[i].device == device) {
        Gun* g = &guns[i]; if (g->here) tell(g, LIGHTGUN_LEFT);
        g->id = 0; close_pipes(g);
        ksceKernelSetEventFlag(done_flag, bit(g, kSent | kAsked));   // whoever waits for it
        return SCE_USBD_DETACH_SUCCEEDED;
    }
    return SCE_USBD_DETACH_FAILED;
}
static const SceUsbdDriver driver = {"lightgun", probe, attach, detach};

static void finished(int32_t result, uint32_t id, unsigned which) { Gun* g = find(id); if (g) { g->result = result; ksceKernelSetEventFlag(done_flag, bit(g, which)); } }
static void sent(int32_t result, int32_t count, void* arg) { (void)count; finished(result, (uint32_t)arg, kSent); }
static void asked(int32_t result, int32_t count, void* arg) { (void)count; finished(result, (uint32_t)arg, kAsked); }
// Waits for the callback of `which`. A request that never comes back keeps its buffer: the gun gets no other one until it is plugged in anew.
static int outcome(Gun* g, uint32_t id, unsigned which, int started) {
    SceUInt time = 500000; unsigned got;
    if (started < 0) return started;
    if (ksceKernelWaitEventFlag(done_flag, bit(g, which), SCE_EVENT_WAITOR | SCE_EVENT_WAITCLEAR_PAT, &got, &time) < 0) { if (g->id == id) g->broken = 1; return -1; }
    return g->id == id && g->result == 0 ? 0 : -1;
}
static Gun* usable(uint32_t id) { Gun* g = find(id); return g && g->ready && !g->broken ? g : NULL; }

int lightgunUsbOpen(void) {
    uint32_t state; ENTER_SYSCALL(state);
    const SceKernelIntrStatus s = ksceKernelSpinlockLowLockCpuSuspendIntr(&lock); event_count = 0; ksceKernelSpinlockLowUnlockCpuResumeIntr(&lock, s);
    for (int i = 0; i < kGuns; ++i) if (guns[i].id && guns[i].here) tell(&guns[i], LIGHTGUN_ARRIVED);
    EXIT_SYSCALL(state); return 0;
}
int lightgunUsbRead(LightgunEvent* out, int most, unsigned timeout_us) {
    uint32_t state; ENTER_SYSCALL(state);
    int n = 0, failed = 0; SceUInt time = timeout_us < 1000000 ? timeout_us : 1000000; unsigned got;
    ksceKernelWaitEventFlag(arrived_flag, 1, SCE_EVENT_WAITOR | SCE_EVENT_WAITCLEAR_PAT, &got, &time);
    while (n < most && !failed) {
        LightgunEvent e; int any = 0;
        const SceKernelIntrStatus s = ksceKernelSpinlockLowLockCpuSuspendIntr(&lock);
        if (event_count) { e = events[first_event]; first_event = (first_event + 1) % kEvents; --event_count; any = 1; }
        ksceKernelSpinlockLowUnlockCpuResumeIntr(&lock, s);
        if (!any) break;
        failed = ksceKernelCopyToUser(out + n, &e, sizeof e) < 0; n += !failed;
    }
    if (n == most) ksceKernelSetEventFlag(arrived_flag, 1);   // there may be more
    EXIT_SYSCALL(state); return failed ? -1 : n;
}
int lightgunUsbCommand(uint32_t id, const char* text) {
    static const char known[] = "JMABSX0123456";              // see light_gun_rack.h: other letters may change a saved setting of the gun or start an update of its program
    uint32_t state; ENTER_SYSCALL(state);
    char t[3] = {0}; int r = -1, ok = 0;
    if (ksceKernelCopyFromUser(t, text, 3) >= 0 && t[0] == 'Z' && !t[2]) for (const char* k = known; *k; ++k) ok |= *k == t[1];
    if (ok && ksceKernelLockMutex(busy, 1, NULL) >= 0) {
        Gun* g = usable(id);
        if (g) { ksceKernelClearEventFlag(done_flag, ~bit(g, kSent)); memcpy(g->out, t, 2); r = outcome(g, id, kSent, ksceUsbdBulkTransfer(g->out_pipe, g->out, 2, sent, (void*)id)); }
        ksceKernelUnlockMutex(busy, 1);
    }
    EXIT_SYSCALL(state); return r;
}
int lightgunUsbString(uint32_t id, int product, int language) {
    uint32_t state; ENTER_SYSCALL(state);
    int r = -1;
    if (ksceKernelLockMutex(busy, 1, NULL) >= 0) {
        Gun* g = usable(id); const uint8_t index = g ? g->strings[product != 0] : 0;
        if (index) {
            const SceUsbdDeviceRequest q = {0x80, SCE_USBD_REQUEST_GET_DESCRIPTOR, (uint16_t)(0x0300 | index), (uint16_t)language, 255};
            ksceKernelClearEventFlag(done_flag, ~bit(g, kAsked)); r = outcome(g, id, kAsked, ksceUsbdControlTransfer(g->control_pipe, &q, g->control, asked, (void*)id));
        }
        ksceKernelUnlockMutex(busy, 1);
    }
    EXIT_SYSCALL(state); return r;
}

void _start() __attribute__((weak, alias("module_start")));
int module_start(SceSize size, const void* args) {
    (void)size; (void)args;
    arrived_flag = ksceKernelCreateEventFlag("lightgun_events", 0, 0, NULL); done_flag = ksceKernelCreateEventFlag("lightgun_done", 0, 0, NULL); busy = ksceKernelCreateMutex("lightgun_busy", 0, 0, NULL);
    if (arrived_flag < 0 || done_flag < 0 || busy < 0) return SCE_KERNEL_START_FAILED;
    // The system's own driver of this name takes HID devices for itself. Until the next start of the console it is gone.
    static const SceUsbdDriver system_driver = {"usb_charge", NULL, NULL, NULL};
    ksceUsbdUnregisterDriver(&system_driver);
    return ksceUsbdRegisterDriver(&driver) < 0 ? SCE_KERNEL_START_FAILED : SCE_KERNEL_START_SUCCESS;
}
int module_stop(SceSize size, const void* args) {
    (void)size; (void)args; ksceUsbdUnregisterDriver(&driver);
    for (int i = 0; i < kGuns; ++i) if (guns[i].id) { guns[i].id = 0; close_pipes(&guns[i]); }
    ksceKernelDeleteEventFlag(arrived_flag); ksceKernelDeleteEventFlag(done_flag); ksceKernelDeleteMutex(busy);
    return SCE_KERNEL_STOP_SUCCESS;
}
