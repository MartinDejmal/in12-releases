// Native Windows loopback backend. The firmware sink is wholly synthetic.
#include "arduino_channel_protocol.h"
#include <winsock2.h>
#include <windows.h>
#include <bcrypt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>
using namespace in12;
namespace {
constexpr uint32_t loopback = 0x7f000001;
constexpr char password[] = "00112233445566778899aabb";
class Md5 {
    BCRYPT_ALG_HANDLE algorithm_ = nullptr;
    BCRYPT_HASH_HANDLE hash_ = nullptr;
    std::vector<uint8_t> object_;
    void close() {
        if (hash_) BCryptDestroyHash(hash_);
        if (algorithm_) BCryptCloseAlgorithmProvider(algorithm_,0);
        hash_=nullptr; algorithm_=nullptr;
    }
public:
    ~Md5() { close(); }
    bool begin() {
        close();
        DWORD length=0, returned=0;
        if (BCryptOpenAlgorithmProvider(&algorithm_,BCRYPT_MD5_ALGORITHM,nullptr,0) < 0 ||
            BCryptGetProperty(algorithm_,BCRYPT_OBJECT_LENGTH,reinterpret_cast<PUCHAR>(&length),sizeof length,&returned,0) < 0) return false;
        object_.resize(length);
        return BCryptCreateHash(algorithm_,&hash_,object_.data(),length,nullptr,0,0) >= 0;
    }
    bool add(const uint8_t* data,size_t size) { return hash_ && BCryptHashData(hash_,const_cast<PUCHAR>(data),static_cast<ULONG>(size),0) >= 0; }
    bool end(char (&digest)[33]) {
        uint8_t bytes[16];
        if (!hash_ || BCryptFinishHash(hash_,bytes,sizeof bytes,0)<0) return false;
        for (unsigned i=0;i<16;++i) snprintf(digest+2*i,3,"%02x",unsigned(bytes[i]));
        close(); return true;
    }
};
class Platform : public ArduinoChannelPlatform {
    SOCKET udp_=INVALID_SOCKET, tcp_=INVALID_SOCKET;
    Md5 md5_;
    static sockaddr_in address(uint32_t ip,uint16_t port) {
        sockaddr_in out{}; out.sin_family=AF_INET; out.sin_addr.s_addr=htonl(ip); out.sin_port=htons(port); return out;
    }
    static bool nonblocking(SOCKET sock) { u_long enabled=1; return ioctlsocket(sock,FIONBIO,&enabled)==0; }
    bool writable(uint32_t timeout) {
        if(tcp_==INVALID_SOCKET)return false;
        fd_set set; FD_ZERO(&set); FD_SET(tcp_,&set);
        timeval tv{long(timeout/1000),long(timeout%1000*1000)};
        return select(0,nullptr,&set,nullptr,&tv)==1;
    }
public:
    ~Platform(){unlisten();closeTcp(false);}
    uint32_t nowMs() override {return GetTickCount();}
    bool networkReady() override {return true;}
    bool listen(uint16_t port) override {
        udp_=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
        if(udp_==INVALID_SOCKET)return false;
        const auto addr=address(loopback,port);
        BOOL exclusive=TRUE;
        if(setsockopt(udp_,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,reinterpret_cast<const char*>(&exclusive),sizeof exclusive)!=0 ||
            bind(udp_,reinterpret_cast<const sockaddr*>(&addr),sizeof addr)!=0 || !nonblocking(udp_)){unlisten();return false;}
        return true;
    }
    void unlisten() override {if(udp_!=INVALID_SOCKET){closesocket(udp_);udp_=INVALID_SOCKET;}}
    bool receiveUdp(char* data,size_t capacity,size_t& actual,uint32_t& ip,uint16_t& port) override {
        sockaddr_in from{}; int length=sizeof from;
        const int n=recvfrom(udp_,data,static_cast<int>(capacity),0,reinterpret_cast<sockaddr*>(&from),&length);
        if(n<0)return false;
        actual=static_cast<size_t>(n); ip=ntohl(from.sin_addr.s_addr); port=ntohs(from.sin_port); return true;
    }
    bool sendUdp(uint32_t ip,uint16_t port,const char* data,size_t size) override {
        if(ip!=loopback)return false;
        const auto addr=address(ip,port);
        return sendto(udp_,data,static_cast<int>(size),0,reinterpret_cast<const sockaddr*>(&addr),sizeof addr)==static_cast<int>(size);
    }
    bool connectTcp(uint32_t ip,uint16_t port,uint32_t timeout) override {
        if(ip!=loopback)return false;
        tcp_=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
        if(tcp_==INVALID_SOCKET || !nonblocking(tcp_))return false;
        const auto addr=address(ip,port);
        if(connect(tcp_,reinterpret_cast<const sockaddr*>(&addr),sizeof addr)==0)return true;
        if(WSAGetLastError()!=WSAEWOULDBLOCK || !writable(timeout))return false;
        int error=0,len=sizeof error;
        return getsockopt(tcp_,SOL_SOCKET,SO_ERROR,reinterpret_cast<char*>(&error),&len)==0 && !error;
    }
    int readTcp(uint8_t* data,size_t capacity) override {
        const int n=recv(tcp_,reinterpret_cast<char*>(data),static_cast<int>(capacity),0);
        if(n==0)return -1;
        if(n<0)return WSAGetLastError()==WSAEWOULDBLOCK?0:-1;
        return n;
    }
    bool canWriteTcp(size_t) override {return writable(0);}
    bool writeTcp(const char* data,size_t size) override {return send(tcp_,data,static_cast<int>(size),0)==static_cast<int>(size);}
    void closeTcp(bool graceful) override {
        if(tcp_!=INVALID_SOCKET){if(graceful)shutdown(tcp_,SD_SEND);closesocket(tcp_);tcp_=INVALID_SOCKET;}
    }
    bool randomBytes(uint8_t* data,size_t size) override {return BCryptGenRandom(nullptr,data,static_cast<ULONG>(size),BCRYPT_USE_SYSTEM_PREFERRED_RNG)>=0;}
    bool hashText(const char* text,size_t size,char (&digest)[33]) override {
        Md5 md5; return md5.begin() && md5.add(reinterpret_cast<const uint8_t*>(text),size) && md5.end(digest);
    }
    bool hashBegin() override{return md5_.begin();}
    bool hashAdd(const uint8_t* data,size_t size) override{return md5_.add(data,size);}
    bool hashEnd(char (&digest)[33]) override{return md5_.end(digest);}
};
struct Sink : ArduinoOtaSink {
    uint32_t expected, written=0;
    bool began=false, committed=false, aborted=false;
    explicit Sink(uint32_t size):expected(size){}
    bool begin(uint32_t size,const char*) override {began=size==expected; return began;}
    bool write(uint8_t* data,size_t size) override {
        if(!began || written+size>expected)return false;
        for(size_t i=0;i<size;++i)if(data[i]!=static_cast<uint8_t>((written+i)*17+3))return false;
        written+=static_cast<uint32_t>(size);return true;
    }
    bool commit() override {committed=written==expected;return committed;}
    void abort() override {aborted=true;}
};
}
int main(int argc,char** argv){
    if(argc!=2)return 2;
    const uint32_t size=strtoul(argv[1],nullptr,10);
    WSADATA wsa{};if(WSAStartup(MAKEWORD(2,2),&wsa))return 3;
    int result=1;
    {
        Platform platform;
        Sink sink(size);
        ArduinoChannelCore channel(platform,sink);
        const uint32_t start=platform.nowMs();
        if(channel.open(start,password,size,loopback)){
            puts("LISTENING");fflush(stdout);
            while(channel.active() && uint32_t(platform.nowMs()-start)<20000){channel.poll(platform.nowMs());Sleep(1);}
            if(channel.active())channel.close();
            if(channel.result()==ArduinoChannelResult::success && sink.committed && !sink.aborted){puts("MOCK_COMMITTED");result=0;}
            else fprintf(stderr,"Loopback failed, result=%u\n",unsigned(channel.result()));
        }else fputs("Could not bind isolated loopback port\n",stderr);
    }
    WSACleanup();return result;
}
