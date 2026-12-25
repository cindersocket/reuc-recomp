#include "light_gun_transport.h"
#include "light_gun.h"
#include "light_gun_sysfs.h"
#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <linux/usbdevice_fs.h>
#include <map>
#include <mutex>
#include <poll.h>
#include <string>
#include <sys/ioctl.h>
#include <termios.h>
#include <thread>
#include <unistd.h>
#include <utility>
// Reports from /dev/hidraw*, commands over the gun's /dev/ttyACM*, the calibration's reads over /dev/bus/usb. scripts/linux/70-uc-lightgun.rules lets the player use all three.
namespace lightgun {
namespace {
constexpr auto kRescanEvery=std::chrono::seconds(1);
class LinuxGuns final : public GunTransport {
public:
    ~LinuxGuns() override { for(auto& [identity,gun]:guns_) close_gun(gun); }
    void poll(std::vector<GunEvent>& out,unsigned timeout_ms) override {
        const auto now=std::chrono::steady_clock::now();
        if(now>=next_scan_) { next_scan_=now+kRescanEvery; rescan(out); }
        std::vector<pollfd> wait; std::vector<std::string> who;
        for(const auto& [identity,gun]:guns_) if(gun.fd>=0) { wait.push_back({gun.fd,POLLIN,0}); who.push_back(identity); }
        if(!out.empty()) timeout_ms=0;
        if(::poll(wait.data(),nfds_t(wait.size()),int(timeout_ms))<=0) return;
        for(size_t i=0;i<wait.size();++i) if(wait[i].revents && !read(guns_.at(who[i]),out)) { leave(guns_.at(who[i]),out); guns_.erase(who[i]); next_scan_={}; }
    }
    bool command(uint64_t id,std::string_view text) override {
        std::filesystem::path device; int fd=-1;
        {
            std::lock_guard lock(mutex_);
            const auto at=nodes_.find(id);
            if(at==nodes_.end()) return false;
            if(const auto port=ports_.find(id); port!=ports_.end()) { fd=port->second; ports_.erase(port); }   // out of the map while in use: leave() must not close it meanwhile
            else device=at->second.device;
        }
        if(fd<0) {
            const std::string name=gun_serial_port(device);   // shows up a moment after the HID interface
            if(name.empty()) return false;
            fd=::open(("/dev/"+name).c_str(),O_RDWR|O_NOCTTY|O_NONBLOCK|O_CLOEXEC);
            if(fd<0) { say(id,name); return false; }
            termios mode{};
            bool ready=::ioctl(fd,TIOCEXCL)==0 && tcgetattr(fd,&mode)==0;   // ours while the gun is here: commands of two programs would mix
            if(ready) { cfmakeraw(&mode); cfsetspeed(&mode,B115200); mode.c_cflag|=CLOCAL|CREAD; ready=tcsetattr(fd,TCSANOW,&mode)==0; }
            if(!ready) { ::close(fd); return false; }
        }
        const bool sent=::write(fd,text.data(),text.size())==ssize_t(text.size());
        std::lock_guard lock(mutex_);
        if(sent && nodes_.contains(id) && !ports_.contains(id)) ports_.emplace(id,fd); else ::close(fd);
        return sent;
    }
    // A request to the device itself takes no interface away from the system's drivers: they keep reading the trigger. The kernel answers these from no memory of its own.
    bool calibrate(uint64_t id,const std::vector<GunRead>& reads) override {
        GunNode node;
        { std::lock_guard lock(mutex_); const auto at=nodes_.find(id); if(at==nodes_.end()) return false; node=at->second; }
        if(!node.maker_string || !node.product_string) return false;
        char path[40]; std::snprintf(path,sizeof path,"/dev/bus/usb/%03u/%03u",node.bus,node.address);
        const int fd=::open(path,O_RDWR|O_CLOEXEC);   // for reading alone the kernel refuses the requests
        if(fd<0) { say(id,path+5); return false; }
        bool sent=true;
        for(size_t i=0;sent && i<reads.size();++i) {
            std::array<uint8_t,255> buffer{}; usbdevfs_ctrltransfer request{};
            request.bRequestType=0x80; request.bRequest=6;   // GET_DESCRIPTOR from the device
            request.wValue=uint16_t(0x0300|(reads[i]==GunRead::set ? node.product_string : node.maker_string));
            request.wIndex=kGunStringLanguage; request.wLength=uint16_t(buffer.size()); request.timeout=500; request.data=buffer.data();
            if(::ioctl(fd,USBDEVFS_CONTROL,&request)<0) { std::fprintf(stderr,"[lightgun] calibration: the gun does not answer (%s)\n",std::strerror(errno)); sent=false; }   // never again: a repeat would count twice
            else std::this_thread::sleep_for(std::chrono::milliseconds(kGunReadGapMs));
        }
        ::close(fd);
        return sent;
    }
private:
    struct Gun { uint64_t id=0; int fd=-1; unsigned refused=0; uint16_t vendor=0,product=0; };
    void say(uint64_t id,const std::string& name) {
        const int why=errno;
        std::lock_guard lock(mutex_);
        if(why==EACCES && std::exchange(told_[id],true)==false) std::fprintf(stderr,"[lightgun] no access to /dev/%s: install 70-uc-lightgun.rules (docs/lightguns.md)\n",name.c_str());
    }
    void rescan(std::vector<GunEvent>& out) {
        const auto nodes=scan_gun_nodes();
        for(auto at=guns_.begin();at!=guns_.end();) {
            if(std::any_of(nodes.begin(),nodes.end(),[&](const GunNode& n) { return n.identity==at->first; })) { ++at; continue; }
            leave(at->second,out); at=guns_.erase(at);
        }
        for(const auto& node:nodes) {
            if(node.hidraw.empty()) continue;
            auto& gun=guns_[node.identity];
            if(gun.fd>=0) continue;
            if(!gun.id) { gun.id=++last_id_; gun.vendor=node.vendor; gun.product=node.product; std::lock_guard lock(mutex_); nodes_[gun.id]=node; }
            gun.fd=::open(("/dev/"+node.hidraw).c_str(),O_RDONLY|O_NONBLOCK|O_CLOEXEC);   // shared: as a controller the gun moves and clicks nothing on the desktop
            if(gun.fd<0 && ++gun.refused!=2) continue;     // the access rights come a moment after the device: only a second refusal is one
            if(gun.fd<0) say(gun.id,node.hidraw);
            std::fprintf(stderr,"[lightgun] RS3 gun found: player %u%s\n",unsigned(gun.product-kGunFirstProduct+1),gun.fd>=0 ? "" : " (not readable)");
            GunEvent e; e.kind=GunEvent::Kind::arrived; e.id=gun.id; e.vendor=gun.vendor; e.product=gun.product; e.readable=gun.fd>=0; out.push_back(std::move(e));
        }
    }
    bool read(Gun& gun,std::vector<GunEvent>& out) {   // false: it is gone
        for(;;) {
            std::array<uint8_t,64> buffer;
            const ssize_t got=::read(gun.fd,buffer.data(),buffer.size());   // one report, its id first: the gun numbers its reports
            if(got<0) return errno==EAGAIN || errno==EINTR;
            if(got==0) return false;
            GunEvent e; e.id=gun.id; e.report.assign(buffer.begin(),buffer.begin()+got); out.push_back(std::move(e));
        }
    }
    void close_gun(Gun& gun) {
        if(gun.fd>=0) ::close(gun.fd);
        std::lock_guard lock(mutex_);
        nodes_.erase(gun.id); told_.erase(gun.id);
        if(const auto port=ports_.find(gun.id); port!=ports_.end()) { ::close(port->second); ports_.erase(port); }
    }
    void leave(Gun& gun,std::vector<GunEvent>& out) {
        close_gun(gun);
        GunEvent e; e.kind=GunEvent::Kind::left; e.id=gun.id; out.push_back(std::move(e));
        std::fprintf(stderr,"[lightgun] the gun of player %u is gone\n",unsigned(gun.product-kGunFirstProduct+1));
    }
    std::map<std::string,Gun> guns_;        // by GunNode::identity; the reader's thread only
    std::chrono::steady_clock::time_point next_scan_{};
    uint64_t last_id_=0;
    std::mutex mutex_;
    std::map<uint64_t,GunNode> nodes_;      // under mutex_: command() reads it from another thread
    std::map<uint64_t,int> ports_;          // under mutex_: the open serial ports
    std::map<uint64_t,bool> told_;          // under mutex_
};
}
std::unique_ptr<GunTransport> open_gun_transport() { return std::make_unique<LinuxGuns>(); }
}
