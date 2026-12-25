#include "light_gun_transport.h"
#include "gun_mouse_win.h"
#include "light_gun.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <initguid.h>
#include <cfgmgr32.h>
#include <hidsdi.h>
#include <hidpi.h>
#include <ntddser.h>
#include <setupapi.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cwctype>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
// Reports from the gun's controller collection, commands over the COM port of the same USB device. The mouse collection belongs to Windows: gun_mouse_win.h.
namespace lightgun {
namespace {
constexpr auto kRescanEvery=std::chrono::seconds(1);
constexpr auto kSettle=std::chrono::seconds(5),kCalibrating=std::chrono::seconds(60);   // how long a gun may still be a mouse
// The USB device that the interface or collection `at` belongs to, by its instance id. Empty when it is none of the guns.
std::wstring gun_device(DEVINST at) {
    for(unsigned depth=0;depth<6;++depth) {
        wchar_t id[MAX_DEVICE_ID_LEN];
        if(CM_Get_Device_IDW(at,id,MAX_DEVICE_ID_LEN,0)!=CR_SUCCESS) return {};
        std::wstring text=id; for(auto& c:text) c=wchar_t(std::towupper(c));
        if(text.starts_with(L"USB\\") && text.find(L"&MI_")==std::wstring::npos) return gun_product_of(text) ? text : std::wstring{};
        if(CM_Get_Parent(&at,at,0)!=CR_SUCCESS) return {};
    }
    return {};
}
struct Interface { std::wstring path; DEVINST device=0; };
std::vector<Interface> interfaces(const GUID& kind) {
    std::vector<Interface> out;
    const HDEVINFO list=SetupDiGetClassDevsW(&kind,nullptr,nullptr,DIGCF_PRESENT|DIGCF_DEVICEINTERFACE);
    if(list==INVALID_HANDLE_VALUE) return out;
    for(DWORD index=0;;++index) {
        SP_DEVICE_INTERFACE_DATA data{}; data.cbSize=sizeof data;
        if(!SetupDiEnumDeviceInterfaces(list,nullptr,&kind,index,&data)) break;
        DWORD size=0;
        SetupDiGetDeviceInterfaceDetailW(list,&data,nullptr,0,&size,nullptr);
        if(size<sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W)) continue;
        std::vector<uint8_t> storage(size);
        auto* detail=reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(storage.data()); detail->cbSize=sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        SP_DEVINFO_DATA device{}; device.cbSize=sizeof device;
        if(SetupDiGetDeviceInterfaceDetailW(list,&data,detail,size,nullptr,&device)) out.push_back({detail->DevicePath,device.DevInst});
    }
    SetupDiDestroyDeviceInfoList(list);
    return out;
}
HANDLE open_unread(const std::wstring& path) { return CreateFileW(path.c_str(),0,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr); }   // questions about a device need no access to it
size_t controller_report_size(const std::wstring& path) {   // 0: this collection is the gun's mouse or keyboard
    const HANDLE file=open_unread(path);
    if(file==INVALID_HANDLE_VALUE) return 0;
    PHIDP_PREPARSED_DATA parsed=nullptr; HIDP_CAPS caps{};
    const bool known=HidD_GetPreparsedData(file,&parsed) && HidP_GetCaps(parsed,&caps)==HIDP_STATUS_SUCCESS;
    if(parsed) HidD_FreePreparsedData(parsed);
    CloseHandle(file);
    return known && caps.UsagePage==1 && (caps.Usage==4 || caps.Usage==5) ? caps.InputReportByteLength : 0;
}
class WinGuns final : public GunTransport {
public:
    ~WinGuns() override { std::vector<GunEvent> unheard; for(auto& [path,gun]:guns_) leave(*gun,unheard); }
    void poll(std::vector<GunEvent>& out,unsigned timeout_ms) override {
        const auto now=std::chrono::steady_clock::now();
        if(now>=next_scan_) { next_scan_=now+kRescanEvery; rescan(out); }
        std::vector<HANDLE> wait;
        for(auto at=guns_.begin();at!=guns_.end();) {
            if(!read(*at->second,out)) { leave(*at->second,out); at=guns_.erase(at); next_scan_={}; continue; }
            if(at->second->pending) wait.push_back(at->second->event);
            ++at;
        }
        for(const auto& report:GunMouse::instance().take()) for(const auto& [path,gun]:guns_) if(gun->product==report.product) {
            GunEvent e; e.id=gun->id; e.report.assign(report.bytes.begin(),report.bytes.end()); out.push_back(std::move(e)); break;
        }
        if(!out.empty()) return;
        if(wait.empty()) Sleep(timeout_ms); else WaitForMultipleObjects(DWORD(wait.size()),wait.data(),FALSE,timeout_ms);   // what came is read at the next call
    }
    bool command(uint64_t id,std::string_view text) override {
        Usb usb; HANDLE port=INVALID_HANDLE_VALUE;
        {
            std::lock_guard lock(mutex_);
            const auto at=usb_.find(id);
            if(at==usb_.end()) return false;
            usb=at->second;
            if(const auto open=ports_.find(id); open!=ports_.end()) { port=open->second; ports_.erase(open); }   // out of the map while in use: leave() must not close it meanwhile
        }
        if(text=="ZM" || text=="ZJ") GunMouse::instance().listen(usb.product,text=="ZM" ? kCalibrating : kSettle);
        if(port==INVALID_HANDLE_VALUE) port=open_port(usb.device);
        if(port==INVALID_HANDLE_VALUE) return false;
        DWORD written=0;
        const bool sent=WriteFile(port,text.data(),DWORD(text.size()),&written,nullptr) && written==text.size();
        std::lock_guard lock(mutex_);
        if(sent && usb_.contains(id) && !ports_.contains(id)) ports_.emplace(id,port); else CloseHandle(port);
        return sent;
    }
    // Windows asks the gun anew at each of these calls: the maker's own calibration program for Windows counts on it.
    bool calibrate(uint64_t id,const std::vector<GunRead>& reads) override {
        Usb usb;
        { std::lock_guard lock(mutex_); const auto at=usb_.find(id); if(at==usb_.end()) return false; usb=at->second; }
        GunMouse::instance().listen(usb.product,kCalibrating);
        const HANDLE file=open_unread(usb.hid);
        if(file==INVALID_HANDLE_VALUE) return false;
        bool sent=true;
        for(size_t i=0;sent && i<reads.size();++i) {
            wchar_t name[512]{};
            sent=(reads[i]==GunRead::set ? HidD_GetProductString(file,name,sizeof name) : HidD_GetManufacturerString(file,name,sizeof name))!=FALSE;
            if(sent) Sleep(kGunReadGapMs);
            else std::fprintf(stderr,"[lightgun] calibration: the gun does not answer (Windows error %lu)\n",GetLastError());   // never again: a repeat would count twice
        }
        CloseHandle(file);
        return sent;
    }
private:
    struct Usb { std::wstring device,hid; uint16_t product=0; };
    struct Gun { uint64_t id=0; uint16_t product=0; HANDLE file=INVALID_HANDLE_VALUE,event=nullptr; OVERLAPPED read{}; bool pending=false,told=false; std::vector<uint8_t> buffer; };
    static HANDLE open_port(const std::wstring& device) {
        for(const auto& found:interfaces(GUID_DEVINTERFACE_COMPORT)) {
            if(gun_device(found.device)!=device) continue;
            const HANDLE port=CreateFileW(found.path.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,0,nullptr);   // always for one program alone: another one that has it keeps it
            if(port==INVALID_HANDLE_VALUE) return port;
            DCB mode{}; mode.DCBlength=sizeof mode;
            COMMTIMEOUTS times{}; times.ReadIntervalTimeout=MAXDWORD; times.WriteTotalTimeoutConstant=500;
            bool ready=GetCommState(port,&mode)!=FALSE;
            if(ready) {
                mode.BaudRate=CBR_115200; mode.ByteSize=8; mode.Parity=NOPARITY; mode.StopBits=ONESTOPBIT; mode.fBinary=TRUE; mode.fParity=FALSE;
                mode.fOutxCtsFlow=mode.fOutxDsrFlow=mode.fDsrSensitivity=mode.fOutX=mode.fInX=FALSE; mode.fDtrControl=DTR_CONTROL_ENABLE; mode.fRtsControl=RTS_CONTROL_ENABLE;
                ready=SetCommState(port,&mode) && SetCommTimeouts(port,&times);
            }
            if(ready) return port;
            CloseHandle(port); return INVALID_HANDLE_VALUE;
        }
        return INVALID_HANDLE_VALUE;   // the port shows up a moment after the HID interface
    }
    void rescan(std::vector<GunEvent>& out) {
        GUID kind; HidD_GetHidGuid(&kind);
        std::map<std::wstring,DEVINST> present;
        for(const auto& found:interfaces(kind)) if(gun_product_of(found.path)) present.emplace(found.path,found.device);
        for(auto at=guns_.begin();at!=guns_.end();) {
            if(present.contains(at->first)) { ++at; continue; }
            leave(*at->second,out); at=guns_.erase(at);
        }
        std::erase_if(other_,[&](const std::wstring& path) { return !present.contains(path); });
        for(const auto& [path,device]:present) {
            if(other_.contains(path)) continue;
            auto& gun=guns_[path];
            if(gun && gun->file!=INVALID_HANDLE_VALUE) continue;
            if(!gun) {
                const size_t size=controller_report_size(path); const auto usb=gun_device(device);
                if(!size || usb.empty()) { guns_.erase(path); if(size==0) other_.insert(path); continue; }
                gun=std::make_unique<Gun>(); gun->id=++last_id_; gun->product=*gun_product_of(path); gun->buffer.resize(size);
                std::lock_guard lock(mutex_); usb_[gun->id]={usb,path,gun->product};
            }
            gun->file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_FLAG_OVERLAPPED,nullptr);
            const bool open=gun->file!=INVALID_HANDLE_VALUE;
            if(!open && std::exchange(gun->told,true)) continue;
            if(open) { gun->event=CreateEventW(nullptr,TRUE,FALSE,nullptr); HidD_SetNumInputBuffers(gun->file,128); GunMouse::instance().claim(gun->product,true); GunMouse::instance().listen(gun->product,kSettle); }
            std::fprintf(stderr,"[lightgun] RS3 gun found: player %u%s\n",unsigned(gun->product-kGunFirstProduct+1),open ? "" : " (not readable)");
            GunEvent e; e.kind=GunEvent::Kind::arrived; e.id=gun->id; e.vendor=kGunVendor; e.product=gun->product; e.readable=open; out.push_back(std::move(e));
        }
    }
    static bool read(Gun& gun,std::vector<GunEvent>& out) {   // everything that has come; false: the gun is gone
        if(gun.file==INVALID_HANDLE_VALUE) return true;
        for(;;) {
            if(!gun.pending) {
                gun.read={}; gun.read.hEvent=gun.event; ResetEvent(gun.event);
                if(!ReadFile(gun.file,gun.buffer.data(),DWORD(gun.buffer.size()),nullptr,&gun.read) && GetLastError()!=ERROR_IO_PENDING) return false;
                gun.pending=true;
            }
            DWORD got=0;
            if(!GetOverlappedResult(gun.file,&gun.read,&got,FALSE)) { if(GetLastError()==ERROR_IO_INCOMPLETE) return true; gun.pending=false; return false; }
            gun.pending=false;
            GunEvent e; e.id=gun.id; e.report.assign(gun.buffer.begin(),gun.buffer.begin()+got); out.push_back(std::move(e));   // the report's id first
        }
    }
    void leave(Gun& gun,std::vector<GunEvent>& out) {
        if(gun.file!=INVALID_HANDLE_VALUE) {
            if(gun.pending) { DWORD got=0; CancelIoEx(gun.file,&gun.read); GetOverlappedResult(gun.file,&gun.read,&got,TRUE); }   // the kernel must be done with the buffer before it goes
            CloseHandle(gun.file); if(gun.event) CloseHandle(gun.event);
            GunMouse::instance().claim(gun.product,false);
        }
        { std::lock_guard lock(mutex_); usb_.erase(gun.id); if(const auto port=ports_.find(gun.id); port!=ports_.end()) { CloseHandle(port->second); ports_.erase(port); } }
        GunEvent e; e.kind=GunEvent::Kind::left; e.id=gun.id; out.push_back(std::move(e));
        std::fprintf(stderr,"[lightgun] the gun of player %u is gone\n",unsigned(gun.product-kGunFirstProduct+1));
    }
    std::map<std::wstring,std::unique_ptr<Gun>> guns_;   // by the path of the controller collection; the reader's thread only
    std::set<std::wstring> other_;                       // the guns' mice and keyboards
    std::chrono::steady_clock::time_point next_scan_{};
    uint64_t last_id_=0;
    std::mutex mutex_;
    std::map<uint64_t,Usb> usb_;                         // under mutex_: command() reads it from another thread
    std::map<uint64_t,HANDLE> ports_;                    // under mutex_: the open serial ports
};
}
std::unique_ptr<GunTransport> open_gun_transport() { return std::make_unique<WinGuns>(); }
}
