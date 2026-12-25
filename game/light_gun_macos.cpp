#include "light_gun_transport.h"
#include "light_gun.h"
#include <IOKit/IOCFPlugIn.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/usb/IOUSBLib.h>
#include <IOKit/hid/IOHIDManager.h>
#include <IOKit/hidsystem/IOHIDLib.h>
#include <array>
#include <cstdio>
#include <fcntl.h>
#include <map>
#include <mutex>
#include <string>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
namespace uc {
namespace {
template<class T> struct CF {   // a Core Foundation object this code owns
    T ref{};
    explicit CF(T r) : ref(r) {}
    ~CF() { if(ref) CFRelease(ref); }
    CF(const CF&)=delete; CF& operator=(const CF&)=delete;
};
int number(IOHIDDeviceRef device,CFStringRef key) {
    int value=0; const auto ref=IOHIDDeviceGetProperty(device,key);
    if(ref && CFGetTypeID(ref)==CFNumberGetTypeID()) CFNumberGetValue(CFNumberRef(ref),kCFNumberIntType,&value);
    return value;
}
// The gun's USB device: the HID interface and the serial port hang below it. 0 when there is none; the caller releases it.
io_service_t usb_device(IOHIDDeviceRef device) {
    io_service_t at=IOHIDDeviceGetService(device);
    if(!at) return 0;
    IOObjectRetain(at);
    while(at && !IOObjectConformsTo(at,"IOUSBHostDevice")) {
        io_service_t parent=0;
        const auto result=IORegistryEntryGetParentEntry(at,kIOServicePlane,&parent);
        IOObjectRelease(at);
        at=result==KERN_SUCCESS ? parent : 0;
    }
    return at;
}
class MacGuns final : public GunTransport {
public:
    MacGuns() : manager_(IOHIDManagerCreate(kCFAllocatorDefault,kIOHIDOptionsTypeNone)),loop_(CFRunLoopGetCurrent()) {
        CF<CFMutableArrayRef> matches(CFArrayCreateMutable(kCFAllocatorDefault,0,&kCFTypeArrayCallBacks));
        for(unsigned i=0;i<kGunProducts;++i) {
            const int vendor=kGunVendor,product=kGunFirstProduct+int(i);
            CF<CFNumberRef> v(CFNumberCreate(kCFAllocatorDefault,kCFNumberIntType,&vendor)),p(CFNumberCreate(kCFAllocatorDefault,kCFNumberIntType,&product));
            const void* keys[]={CFSTR(kIOHIDVendorIDKey),CFSTR(kIOHIDProductIDKey)}; const void* values[]={v.ref,p.ref};
            CF<CFDictionaryRef> match(CFDictionaryCreate(kCFAllocatorDefault,keys,values,2,&kCFTypeDictionaryKeyCallBacks,&kCFTypeDictionaryValueCallBacks));
            CFArrayAppendValue(matches.ref,match.ref);
        }
        IOHIDManagerSetDeviceMatchingMultiple(manager_,matches.ref);
        IOHIDManagerRegisterDeviceMatchingCallback(manager_,[](void* self,IOReturn,void*,IOHIDDeviceRef device) { static_cast<MacGuns*>(self)->arrived(device); },this);
        IOHIDManagerRegisterDeviceRemovalCallback(manager_,[](void* self,IOReturn,void*,IOHIDDeviceRef device) { static_cast<MacGuns*>(self)->left(device); },this);
        IOHIDManagerScheduleWithRunLoop(manager_,loop_,kCFRunLoopDefaultMode);   // the manager itself is never opened: each gun is, so one that is refused does not hide the other
    }
    ~MacGuns() override {
        while(!guns_.empty()) left(guns_.begin()->second->device);
        IOHIDManagerUnscheduleFromRunLoop(manager_,loop_,kCFRunLoopDefaultMode);
        CFRelease(manager_);
    }
    void poll(std::vector<GunEvent>& out,unsigned timeout_ms) override {
        for(auto& [id,gun]:guns_) if(!gun->open && ++gun->waited%100==0 && open(*gun)) announce(*gun);   // allowed in the system settings meanwhile
        if(events_.empty()) CFRunLoopRunInMode(kCFRunLoopDefaultMode,timeout_ms/1000.0,true);
        while(CFRunLoopRunInMode(kCFRunLoopDefaultMode,0,true)==kCFRunLoopRunHandledSource) {}
        out.insert(out.end(),std::make_move_iterator(events_.begin()),std::make_move_iterator(events_.end()));
        events_.clear();
    }
    bool command(uint64_t id,std::string_view text) override {
        std::string path; int fd=-1;
        {
            std::lock_guard lock(mutex_);
            const auto at=usb_.find(id);
            if(at==usb_.end()) return false;
            if(const auto port=ports_.find(id); port!=ports_.end()) { fd=port->second; ports_.erase(port); }   // out of the map while in use: left() must not close it meanwhile
            else {
                CF<CFTypeRef> name(IORegistryEntrySearchCFProperty(at->second,kIOServicePlane,CFSTR("IOCalloutDevice"),kCFAllocatorDefault,kIORegistryIterateRecursively));
                char buffer[256];
                if(!name.ref || CFGetTypeID(name.ref)!=CFStringGetTypeID() || !CFStringGetCString(CFStringRef(name.ref),buffer,sizeof buffer,kCFStringEncodingUTF8)) return false;   // the port shows up a moment after the HID interface
                path=buffer;
            }
        }
        if(fd<0) {
            fd=::open(path.c_str(),O_RDWR|O_NOCTTY|O_NONBLOCK|O_CLOEXEC);
            if(fd<0) return false;
            termios mode{};
            bool ready=::ioctl(fd,TIOCEXCL)==0 && tcgetattr(fd,&mode)==0;   // ours while the gun is here: commands of two programs would mix
            if(ready) { cfmakeraw(&mode); cfsetspeed(&mode,B115200); mode.c_cflag|=CLOCAL|CREAD; ready=tcsetattr(fd,TCSANOW,&mode)==0; }
            if(!ready) { ::close(fd); return false; }
        }
        const bool sent=::write(fd,text.data(),text.size())==ssize_t(text.size());
        usleep(100000);   // the maker asks for 83 ms between two commands
        std::lock_guard lock(mutex_);
        if(sent && usb_.contains(id) && !ports_.contains(id)) ports_.emplace(id,fd); else ::close(fd);
        return sent;
    }
    // The gun counts requests for its two name strings (the way its maker's calibration program does it). The device is not opened for it: the system's drivers keep reading the trigger.
    bool calibrate(uint64_t id,const std::vector<GunRead>& reads) override {
        io_service_t service=0;
        { std::lock_guard lock(mutex_); if(const auto at=usb_.find(id); at!=usb_.end()) { service=at->second; IOObjectRetain(service); } }
        if(!service) return false;
        IOCFPlugInInterface** plugin=nullptr; SInt32 score=0;
        const auto created=IOCreatePlugInInterfaceForService(service,kIOUSBDeviceUserClientTypeID,kIOCFPlugInInterfaceID,&plugin,&score);
        IOObjectRelease(service);
        if(created!=KERN_SUCCESS || !plugin) return false;
        IOUSBDeviceInterface187** usb=nullptr;
        (*plugin)->QueryInterface(plugin,CFUUIDGetUUIDBytes(kIOUSBDeviceInterfaceID187),reinterpret_cast<LPVOID*>(&usb));
        IODestroyPlugInInterface(plugin);
        if(!usb) return false;
        UInt8 maker=0,product=0;
        (*usb)->USBGetManufacturerStringIndex(usb,&maker); (*usb)->USBGetProductStringIndex(usb,&product);
        bool sent=maker && product;
        for(size_t i=0;sent && i<reads.size();++i) {
            UInt8 buffer[255]; IOUSBDevRequestTO request{};
            request.bmRequestType=USBmakebmRequestType(kUSBIn,kUSBStandard,kUSBDevice); request.bRequest=kUSBRqGetDescriptor;
            request.wValue=UInt16(kUSBStringDesc<<8|(reads[i]==GunRead::set ? product : maker));
            request.wIndex=0x0407;   // macOS answers for US English (0x0409) from memory: only another language reaches the gun
            request.wLength=sizeof buffer; request.pData=buffer; request.noDataTimeout=request.completionTimeout=500;
            const auto result=(*usb)->DeviceRequestTO(usb,&request);
            if(result!=kIOReturnSuccess) { std::fprintf(stderr,"[lightgun] calibration: the gun does not answer (%08x)\n",unsigned(result)); sent=false; }   // never again: a repeat would count twice
            else usleep(10000);
        }
        (*usb)->Release(usb);
        return sent;
    }
private:
    struct Gun { MacGuns* owner=nullptr; IOHIDDeviceRef device=nullptr; uint64_t id=0; uint16_t vendor=0,product=0; bool open=false; unsigned waited=0; std::array<uint8_t,64> buffer{}; };
    void announce(const Gun& gun) { GunEvent e; e.kind=GunEvent::Kind::arrived; e.id=gun.id; e.vendor=gun.vendor; e.product=gun.product; e.readable=gun.open; events_.push_back(std::move(e)); }
    bool open(Gun& gun) {
        const auto result=IOHIDDeviceOpen(gun.device,kIOHIDOptionsTypeNone);   // shared: as a controller the gun moves and clicks nothing on the desktop
        if(result!=kIOReturnSuccess) {
            if(gun.waited==0) std::fprintf(stderr,"[lightgun] the system refuses to open the gun (%08x); allow Input Monitoring in the system settings\n",unsigned(result));
            return false;
        }
        IOHIDDeviceRegisterInputReportCallback(gun.device,gun.buffer.data(),CFIndex(gun.buffer.size()),[](void* context,IOReturn,void*,IOHIDReportType,uint32_t,uint8_t* data,CFIndex size) {
            auto& from=*static_cast<Gun*>(context);
            GunEvent e; e.id=from.id; e.report.assign(data,data+size); from.owner->events_.push_back(std::move(e));
        },&gun);
        return gun.open=true;
    }
    void arrived(IOHIDDeviceRef device) {
        if(guns_.contains(device)) return;
        auto gun=std::make_unique<Gun>();
        gun->owner=this; gun->device=device; gun->id=++last_id_; gun->vendor=uint16_t(number(device,CFSTR(kIOHIDVendorIDKey))); gun->product=uint16_t(number(device,CFSTR(kIOHIDProductIDKey)));
        CFRetain(device);
        if(const auto usb=usb_device(device)) { std::lock_guard lock(mutex_); usb_[gun->id]=usb; }
        if(!asked_ && IOHIDCheckAccess(kIOHIDRequestTypeListenEvent)==kIOHIDAccessTypeUnknown) { asked_=true; IOHIDRequestAccess(kIOHIDRequestTypeListenEvent); }   // only now that a gun is there
        open(*gun);
        std::fprintf(stderr,"[lightgun] RS3 gun found: player %u%s\n",unsigned(gun->product-kGunFirstProduct+1),gun->open ? "" : " (not readable)");
        announce(*gun);
        guns_.emplace(device,std::move(gun));
    }
    void left(IOHIDDeviceRef device) {
        const auto at=guns_.find(device);
        if(at==guns_.end()) return;
        Gun& gun=*at->second;
        if(gun.open) {
            IOHIDDeviceRegisterInputReportCallback(device,gun.buffer.data(),CFIndex(gun.buffer.size()),nullptr,nullptr);
            IOHIDDeviceClose(device,kIOHIDOptionsTypeNone);
        }
        { std::lock_guard lock(mutex_); if(const auto usb=usb_.find(gun.id); usb!=usb_.end()) { IOObjectRelease(usb->second); usb_.erase(usb); }
          if(const auto port=ports_.find(gun.id); port!=ports_.end()) { ::close(port->second); ports_.erase(port); } }
        GunEvent e; e.kind=GunEvent::Kind::left; e.id=gun.id; events_.push_back(std::move(e));
        std::fprintf(stderr,"[lightgun] the gun of player %u is gone\n",unsigned(gun.product-kGunFirstProduct+1));
        guns_.erase(at); CFRelease(device);
    }
    IOHIDManagerRef manager_; CFRunLoopRef loop_;
    std::map<IOHIDDeviceRef,std::unique_ptr<Gun>> guns_;
    std::vector<GunEvent> events_;
    uint64_t last_id_=0;
    bool asked_=false;
    std::mutex mutex_;
    std::map<uint64_t,int> ports_;          // under mutex_: the open serial ports
    std::map<uint64_t,io_service_t> usb_;   // under mutex_: command() reads it from another thread
};
}
std::unique_ptr<GunTransport> open_gun_transport() { return std::make_unique<MacGuns>(); }
}
